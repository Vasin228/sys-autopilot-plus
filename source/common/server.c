#include "server.h"
#include "http.h"
#include "input.h"
#include "json.h"
#include "mdns.h"
#include "netif.h"
#include "oauth.h"
#include "power.h"
#include "routes.h"
#include "screen.h"
#include "log.h"

#include <stdio.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <poll.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <switch.h>

static bool set_nonblocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0)
        return false;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

static int g_stream_fd = -1;
static u64 g_stream_interval_ns = 100000000ULL;
static u64 g_stream_last_frame_tick = 0;
static ViLayerStack g_stream_stack = ViLayerStack_Screenshot;
static ServerIdleCb g_user_idle = NULL;
static bool g_sleep_requested = false;

#define NET_EVENT_CAP 16

typedef struct {
    u64 uptime_s;
    const char *reason;
    uint32_t rc;
    int err;
    uint32_t revents;
    uint32_t old_ip;
    uint32_t new_ip;
} NetEvent;

static struct {
    uint32_t listener_rebuilds;
    const char *last_reason;
    u64 last_rebuild_uptime_s;
    uint32_t poll_errors;
    uint32_t poll_transient_errors;
    int last_poll_errno;
    uint32_t accept_errors;
    uint32_t accept_transient_errors;
    int last_accept_errno;
    uint32_t accepted_total;
    uint32_t read_req_fail;
    uint32_t req_completed;
    uint32_t shutdown_errors;
    int last_shutdown_errno;
    uint32_t listener_revents_errors;
    uint32_t last_listener_revents;
    NetEvent events[NET_EVENT_CAP];
    uint32_t event_head;
    uint32_t event_count;
} g_srv_diag;

static void srv_record_event(const char *reason, uint32_t rc, int err,
                             uint32_t revents, uint32_t old_ip, uint32_t new_ip,
                             bool is_rebuild) {
    u64 up = routes_uptime_seconds();
    if (is_rebuild) {
        g_srv_diag.listener_rebuilds++;
        g_srv_diag.last_reason = reason;
        g_srv_diag.last_rebuild_uptime_s = up;
    }
    NetEvent *e = &g_srv_diag.events[g_srv_diag.event_head];
    e->uptime_s = up;
    e->reason = reason;
    e->rc = rc;
    e->err = err;
    e->revents = revents;
    e->old_ip = old_ip;
    e->new_ip = new_ip;
    g_srv_diag.event_head = (g_srv_diag.event_head + 1) % NET_EVENT_CAP;
    if (g_srv_diag.event_count < NET_EVENT_CAP)
        g_srv_diag.event_count++;
}

static void fmt_ipv4(uint32_t s_addr, char out[16]) {
    if (s_addr == 0) {
        snprintf(out, 16, "0.0.0.0");
        return;
    }
    const uint8_t *o = (const uint8_t *)&s_addr;
    snprintf(out, 16, "%u.%u.%u.%u", o[0], o[1], o[2], o[3]);
}

int server_format_net_diag(char *buf, size_t bufsz) {
    if (!buf || bufsz == 0)
        return -1;
    NetifDiag nd;
    HttpNetDiag hd;
    netif_get_diag(&nd);
    http_get_net_diag(&hd);

    char cur_ip[16], valid_ip[16], prev_ip[16];
    fmt_ipv4(nd.cur_addr, cur_ip);
    fmt_ipv4(nd.last_valid_addr, valid_ip);
    fmt_ipv4(nd.last_prev_addr, prev_ip);

    size_t pos = 0;
    int n = snprintf(buf + pos, bufsz - pos,
        "{\"uptimeSeconds\":%llu,"
        "\"nifm\":{\"ready\":%s,\"lastRc\":\"0x%x\",\"lastFailRc\":\"0x%x\","
        "\"invalidReads\":%u,\"zeroDrops\":%u,\"zeroStreak\":%u,"
        "\"curIp\":\"%s\",\"lastValidIp\":\"%s\",\"lastPrevIp\":\"%s\","
        "\"lastSameIp\":%s,\"sameIpRecoveries\":%u,\"realIpChanges\":%u},"
        "\"http\":{\"recvErrors\":%u,\"lastRecvErrno\":%d,"
        "\"sendErrors\":%u,\"lastSendErrno\":%d,\"ioTimeouts\":%u},"
        "\"server\":{\"listenerRebuilds\":%u,\"lastReason\":\"%s\","
        "\"lastRebuildUptimeS\":%llu,\"pollErrors\":%u,\"pollTransientErrors\":%u,"
        "\"lastPollErrno\":%d,\"acceptErrors\":%u,\"acceptTransientErrors\":%u,"
        "\"lastAcceptErrno\":%d,\"accepted\":%u,\"readReqFail\":%u,"
        "\"reqCompleted\":%u,\"shutdownErrors\":%u,\"lastShutdownErrno\":%d,"
        "\"listenerReventsErrors\":%u,"
        "\"lastListenerRevents\":\"0x%x\"},\"events\":[",
        (unsigned long long)routes_uptime_seconds(),
        nd.nifm_ready ? "true" : "false", nd.last_rc, nd.last_fail_rc,
        nd.invalid_reads, nd.zero_drops, (unsigned)nd.zero_streak,
        cur_ip, valid_ip, prev_ip,
        nd.last_same_ip ? "true" : "false", nd.same_ip_recoveries, nd.real_ip_changes,
        hd.recv_errors, hd.last_recv_errno,
        hd.send_errors, hd.last_send_errno, hd.io_timeouts,
        g_srv_diag.listener_rebuilds,
        g_srv_diag.last_reason ? g_srv_diag.last_reason : "none",
        (unsigned long long)g_srv_diag.last_rebuild_uptime_s,
        g_srv_diag.poll_errors, g_srv_diag.poll_transient_errors,
        g_srv_diag.last_poll_errno,
        g_srv_diag.accept_errors, g_srv_diag.accept_transient_errors,
        g_srv_diag.last_accept_errno,
        g_srv_diag.accepted_total, g_srv_diag.read_req_fail,
        g_srv_diag.req_completed, g_srv_diag.shutdown_errors,
        g_srv_diag.last_shutdown_errno,
        g_srv_diag.listener_revents_errors, g_srv_diag.last_listener_revents);
    if (n < 0 || (size_t)n >= bufsz - pos)
        return -1;
    pos += (size_t)n;

    uint32_t start = (g_srv_diag.event_count < NET_EVENT_CAP)
                   ? 0
                   : g_srv_diag.event_head;
    for (uint32_t i = 0; i < g_srv_diag.event_count; i++) {
        const NetEvent *e = &g_srv_diag.events[(start + i) % NET_EVENT_CAP];
        char oip[16], nip[16];
        fmt_ipv4(e->old_ip, oip);
        fmt_ipv4(e->new_ip, nip);
        n = snprintf(buf + pos, bufsz - pos,
            "%s{\"t\":%llu,\"reason\":\"%s\",\"rc\":\"0x%x\",\"errno\":%d,"
            "\"revents\":\"0x%x\",\"oldIp\":\"%s\",\"newIp\":\"%s\"}",
            i == 0 ? "" : ",",
            (unsigned long long)e->uptime_s,
            e->reason ? e->reason : "unknown",
            e->rc, e->err, e->revents, oip, nip);
        if (n < 0 || (size_t)n >= bufsz - pos)
            break;
        pos += (size_t)n;
    }
    if (bufsz - pos < 3)
        return -1;
    buf[pos++] = ']';
    buf[pos++] = '}';
    buf[pos] = '\0';
    return (int)pos;
}

static bool server_io_idle(void) {
    if (g_user_idle && !g_user_idle())
        return false;
    PowerEvent pe = power_poll();
    if (pe == PowerEvent_Sleep) {
        g_sleep_requested = true;
        return false; // abort in-flight HTTP I/O immediately so main loop can sleep
    } else if (pe == PowerEvent_Wake) {
        power_ack();
    }
    return true;
}

void server_start_stream(int fd, int fps, ViLayerStack stack) {
    if (g_stream_fd >= 0 && g_stream_fd != fd) {
        close(g_stream_fd);
        g_stream_fd = -1;
    }
    if (fps <= 0) fps = 10;
    if (fps > 30) fps = 30;
    g_stream_interval_ns = (u64)(1000000000ULL / (u64)fps);
    g_stream_stack = stack;
    g_stream_last_frame_tick = 0;
    g_stream_fd = fd;
    set_nonblocking(fd);
    LOGF("server: stream started fd=%d fps=%d\n", fd, fps);
}

void server_stop_stream(void) {
    if (g_stream_fd >= 0) {
        LOGF("server: stream closed fd=%d\n", g_stream_fd);
        close(g_stream_fd);
        g_stream_fd = -1;
    }
}

#define DISCOVERY_UDP_PORT 4151

static int create_discovery_udp(void) {
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0)
        return -1;

    int opt = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    setsockopt(fd, SOL_SOCKET, SO_BROADCAST, &opt, sizeof(opt));
    set_nonblocking(fd);

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(DISCOVERY_UDP_PORT);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void handle_discovery_udp(int fd, int http_port, const MdnsConfig *mdns_cfg, bool mdns_ready) {
    char inbuf[128];
    struct sockaddr_in from = {0};
    socklen_t fromlen = sizeof(from);
    ssize_t n = recvfrom(fd, inbuf, sizeof(inbuf) - 1, 0,
                         (struct sockaddr *)&from, &fromlen);
    if (n <= 0)
        return;
    inbuf[n] = '\0';
    if (strstr(inbuf, "SYS_AUTOPILOT_DISCOVER") == NULL)
        return;

    uint32_t s_addr = 0;
    char ipstr[32] = "";
    if (netif_current_ipv4(&s_addr)) {
        const uint8_t *o = (const uint8_t *)&s_addr;
        snprintf(ipstr, sizeof(ipstr), "%u.%u.%u.%u", o[0], o[1], o[2], o[3]);
    }
    char esc_host[160];
    const char *raw_host = mdns_ready ? mdns_cfg->host : "";
    if (json_escape(raw_host, strlen(raw_host), esc_host, sizeof(esc_host)) == (size_t)-1)
        esc_host[0] = '\0';
    char reply[320];
    int rlen = snprintf(reply, sizeof(reply),
                        "{\"service\":\"sys-autopilot\",\"host\":\"%s\",\"ip\":\"%s\",\"port\":%d,\"version\":\"%s\"}",
                        esc_host, ipstr, http_port, routes_app_version());
    if (rlen > 0 && (size_t)rlen < sizeof(reply)) {
        sendto(fd, reply, (size_t)rlen, 0, (struct sockaddr *)&from, fromlen);
    }
}

static int create_listener(int port) {
    int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0)
        return -1;

    int opt = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
    set_nonblocking(fd);

    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((u16)port);

    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    if (listen(fd, 16) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

// OAuth discovery, login, and token endpoints must be reachable without
// credentials (they ARE the way to obtain credentials). CORS preflights
// carry no Authorization header either.
static bool path_is_public(const HttpRequest *req) {
    return strncmp(req->path, "/.well-known/", 13) == 0 ||
           strncmp(req->path, "/oauth/", 7) == 0 ||
           strcmp(req->method, "OPTIONS") == 0;
}

// Drains any request body the handler didn't consume, so the next request on a
// kept-alive connection starts on a clean boundary. Returns false if the body
// is unexpectedly large/stalled (treat as non-reusable).
static bool drain_body(HttpRequest *req) {
    if (!req->has_content_length)
        return true;
    char scratch[1024];
    int guard = 0;
    while (req->body_consumed < req->content_length) {
        if (++guard > 4096) // ~4MB cap; runaway -> just close
            return false;
        if (http_read_body(req, scratch, sizeof(scratch)) <= 0)
            return false;
    }
    return true;
}

typedef enum { CONN_CLOSE, CONN_KEEP } ConnDisp;

// Handles one request. Returns CONN_KEEP if the connection may be reused
// (keep-alive, body drained) or CONN_CLOSE to close.
static ConnDisp handle_one(int fd, const Config *cfg) {
    static HttpRequest req; // single-threaded server; keep off the stack
    if (!http_read_request(fd, &req)) {
        g_srv_diag.read_req_fail++;
        return CONN_CLOSE;
    }

    // Single-threaded server closes each connection right after handling it
    // (or after immediate pipelined bytes). Always advertise Connection: close
    // so pooled HTTP clients (Python requests/httpx, MCP SDK) do not reuse a
    // socket after close and hit WinError 10054 (ConnectionResetError).
    req.keep_alive = false;
    http_set_keep_alive(false);

    if (config_auth_enabled(cfg) && !path_is_public(&req)) {
        bool basic_cfg = cfg->username[0] != '\0' && cfg->password[0] != '\0';
        bool ok = basic_cfg &&
                  http_check_basic_auth(&req, cfg->username, cfg->password);

        char bearer[160];
        if (!ok && http_get_bearer(&req, bearer, sizeof(bearer))) {
            // Static config token, or any OAuth-issued token from tokens.txt.
            if (cfg->token[0] != '\0' && http_secure_streq(bearer, cfg->token))
                ok = true;
            else if (oauth_token_valid(bearer))
                ok = true;
        }

        if (!ok) {
            // Bearer is always offered: OAuth-capable clients use the
            // resource_metadata hint to run the browser flow.
            http_send_unauthorized(&req, basic_cfg, true);
            drain_body(&req);
            return CONN_CLOSE;
        }
    }

    routes_handle(&req);
    // Always drain unread request body before shutdown/close so Horizon bsd:s
    // sends a clean TCP FIN instead of TCP RST (WinError 10054). Skip when the
    // socket was handed off to the MJPEG streamer (req.fd < 0).
    if (req.fd >= 0)
        drain_body(&req);
    g_srv_diag.req_completed++;
    return CONN_CLOSE;
}

// Serves one accepted connection. The server is single-threaded and always
// advertises Connection: close so pooled HTTP clients never hit WinError 10054
// from reusing a closed socket.
static void handle_connection(int fd, const Config *cfg) {
    // Non-blocking I/O: the http layer waits via poll() with an inactivity
    // timeout, so a stalled client can't wedge the server, and the idle
    // callback keeps running during slow transfers.
    set_nonblocking(fd);
#ifdef TCP_NODELAY
    int nodelay = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &nodelay, sizeof(nodelay));
#endif
    if (fd != g_stream_fd)
        handle_one(fd, cfg);
}

// Sleeps ~1s in 100ms slices, invoking the idle callback each slice so the
// dev app stays responsive (input is sampled per idle call; a long sleep
// would make button presses easy to miss). Returns false on idle shutdown.
static bool retry_wait(ServerIdleCb idle) {
    for (int i = 0; i < 10; i++) {
        if (idle && !idle())
            return false;
        svcSleepThread(100000000LL); // 100ms
    }
    return true;
}

void server_run(const Config *cfg, ServerIdleCb idle) {
    int listen_fd = -1;
    int mdns_fd = -1;
    int disc_fd = -1;
    bool suspended = false;

    // Build the mDNS / DNS-SD advertising parameters once. If the local IP
    // isn't available yet (interface down), discovery is retried lazily each
    // time the listener is (re)opened below.
    static MdnsConfig mdns_cfg; // off the stack; lives for the loop
    bool mdns_ready = mdns_config_init(&mdns_cfg, cfg);
    if (!mdns_ready)
        LOGF("server: mDNS: local IP not yet known; will retry\n");

    // Pending unsolicited announcements. Set when the mDNS socket (re)opens
    // and decremented only when a send actually succeeds, so we keep retrying
    // across the seconds it can take for routing to come up after the network
    // changes (sends fail with EHOSTUNREACH until then) instead of giving up.
    int mdns_announce_left = 0;

    // Throttle for the periodic nifm IP-change check (~2s based on system ticks),
    // periodic mDNS keepalive re-announce (~60s), and failed announce retry (~2s).
    u64 last_netcheck_tick = armGetSystemTick();
    u64 last_mdns_tick = last_netcheck_tick;
    u64 last_mdns_retry_tick = 0;

    // Let the http I/O layer drive the idle callback and abort transfers on sleep.
    g_user_idle = idle;
    g_sleep_requested = false;
    http_set_idle_callback(server_io_idle);

    for (;;) {
        // Participate in sleep/wake transitions: all sockets must be closed
        // and no bsd IPC may be issued between the sleep acknowledgement and
        // the wake notification, or bsdsockets aborts and the whole console
        // crashes on the next wake. Since this loop is the only thread doing
        // socket I/O, nothing is in flight when we acknowledge here.
        PowerEvent pe = g_sleep_requested ? PowerEvent_Sleep : power_poll();
        g_sleep_requested = false;
        if (pe == PowerEvent_Sleep) {
            if (!suspended) {
                // Log BEFORE suspending the sink, then block all further file I/O:
                // no fsp-srv (or bsd) IPC may occur between this point and the wake
                // notification, or the console hangs on wake. The log sink writes
                // to the SD card, so it must stay silent across the whole window.
                LOGF("server: power: sleeping, releasing sockets + HDLS\n");
                log_set_suspended(true);
                server_stop_stream();
                if (listen_fd >= 0) {
                    close(listen_fd);
                    listen_fd = -1;
                }
                if (mdns_fd >= 0) {
                    mdns_close(mdns_fd);
                    mdns_fd = -1;
                }
                if (disc_fd >= 0) {
                    close(disc_fd);
                    disc_fd = -1;
                }
                // Release the HDLS work buffer: holding hid transfer memory
                // across the transition crashes the sleep sequence.
                input_suspend();
                suspended = true;
            }
            power_ack();
        } else if (pe == PowerEvent_Wake) {
            power_ack();
            if (suspended) {
                suspended = false;
                // Reset IP baseline so when Wi-Fi finishes DHCP (2-4s after wake),
                // sockets are rebuilt even if the router assigns the same IP.
                netif_reset_baseline();
                mdns_ready = false;
                // Allow network hardware and nifm to begin settling before opening sockets.
                svcSleepThread(300000000LL); // 300ms
                // Safe to touch the SD card again now that we are awake.
                log_set_suspended(false);
                LOGF("server: power: awake\n");
            }
        }
        if (suspended) {
            if (idle && !idle())
                break;
            svcSleepThread(100000000LL); // 100ms between power_poll checks
            continue;
        }

        // React to network connectivity changes (wifi connect/disconnect,
        // airplane mode, DHCP renewal) by polling nifm for our current IP every
        // ~2s and acting when it changes.
        u64 now_tick = armGetSystemTick();
        if (armTicksToNs(now_tick - last_netcheck_tick) >= 2000000000ULL) {
            last_netcheck_tick = now_tick;
            if (netif_ipv4_changed()) {
                NetifDiag nd;
                netif_get_diag(&nd);
                bool have_ip = (nd.cur_addr != 0);
                // Do not tear down the INADDR_ANY listener or active stream when
                // nifm simply recovered the exact same IP after transient failures.
                bool rebuild_listener = have_ip && !nd.last_same_ip;
                const char *ev_reason = !have_ip ? "nifm_zero_drop"
                                      : nd.last_same_ip ? "ip_same_recovery"
                                      : (nd.last_prev_addr == 0 ? "ip_acquired" : "ip_changed");
                srv_record_event(ev_reason, nd.last_rc, 0, 0, nd.last_prev_addr, nd.cur_addr, rebuild_listener);
                LOGF("server: %s (rc=0x%x, prev=0x%x, cur=0x%x, invalid=%u, drops=%u); rebuilding %s sockets\n",
                     ev_reason, nd.last_rc, nd.last_prev_addr, nd.cur_addr,
                     nd.invalid_reads, nd.zero_drops, rebuild_listener ? "all" : "discovery");
                if (mdns_fd >= 0) {
                    mdns_close(mdns_fd);
                    mdns_fd = -1;
                }
                if (disc_fd >= 0) {
                    close(disc_fd);
                    disc_fd = -1;
                }
                mdns_ready = false; // re-query the IP on the next iteration
                last_mdns_retry_tick = 0;
                if (rebuild_listener) {
                    server_stop_stream();
                    if (listen_fd >= 0) {
                        close(listen_fd);
                        listen_fd = -1;
                    }
                }
            }
        }

        if (listen_fd < 0) {
            listen_fd = create_listener(cfg->port);
            if (listen_fd < 0) {
                LOGF("server: bind/listen on port %d failed (errno=%d), retrying\n",
                     cfg->port, errno);
                if (!retry_wait(idle))
                    return;
                continue;
            }
            LOGF("server: listening on port %d\n", cfg->port);
        }

        // (Re)establish mDNS advertising. The listener binds to INADDR_ANY and
        // succeeds even before DHCP finishes, so we can't gate this on the
        // listener: instead keep retrying here until the local IP is known and
        // the socket is open. Cheap no-op once mdns_fd is up.
        if (mdns_fd < 0) {
            if (!mdns_ready)
                mdns_ready = mdns_config_init(&mdns_cfg, cfg);
            if (mdns_ready) {
                mdns_fd = mdns_open(&mdns_cfg);
                if (mdns_fd >= 0) {
                    LOGF("server: mDNS up as %s\n", mdns_cfg.host);
                    mdns_announce_left = 3; // sent once routing is up (below)
                }
            }
        }

        if (disc_fd < 0)
            disc_fd = create_discovery_udp();

        // Periodic mDNS keepalive announcement every 60s so routers and Windows
        // do not evict the .local cache after long idle periods.
        if (mdns_fd >= 0 && mdns_announce_left == 0 &&
            armTicksToNs(now_tick - last_mdns_tick) >= 60000000000ULL) {
            last_mdns_tick = now_tick;
            mdns_announce_left = 1;
        }

        // Send pending announcements, one per loop iteration, but only count
        // an announcement as sent when sendto() actually succeeds. Right after
        // a network change, routing isn't up yet and sends fail with
        // EHOSTUNREACH; retrying each iteration means we keep trying for as
        // long as it takes rather than burning the burst on dead sends.
        if (mdns_fd >= 0 && mdns_announce_left > 0) {
            bool retry_ready = (last_mdns_retry_tick == 0) ||
                               (armTicksToNs(now_tick - last_mdns_retry_tick) >= 2000000000ULL);
            if (retry_ready) {
                if (mdns_announce(mdns_fd, &mdns_cfg)) {
                    mdns_announce_left--;
                    last_mdns_retry_tick = 0;
                } else {
                    last_mdns_retry_tick = now_tick;
                }
            }
        }

        struct pollfd pfds[3];
        pfds[0].fd = listen_fd;
        pfds[0].events = POLLIN;
        pfds[0].revents = 0;
        nfds_t nfds = 1;
        int mdns_idx = -1;
        if (mdns_fd >= 0) {
            mdns_idx = (int)nfds;
            pfds[nfds].fd = mdns_fd;
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }
        int disc_idx = -1;
        if (disc_fd >= 0) {
            disc_idx = (int)nfds;
            pfds[nfds].fd = disc_fd;
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            nfds++;
        }
        int poll_timeout = (g_stream_fd >= 0) ? 30 : 100;
        int pr = poll(pfds, nfds, poll_timeout);

        if (idle && !idle())
            break;

        if (g_stream_fd >= 0) {
            struct pollfd spfd = { .fd = g_stream_fd, .events = POLLERR | POLLHUP };
            if (poll(&spfd, 1, 0) > 0 && (spfd.revents & (POLLERR | POLLHUP))) {
                server_stop_stream();
            } else {
                u64 now = armGetSystemTick();
                u64 elapsed_ns = armTicksToNs(now - g_stream_last_frame_tick);
                if (elapsed_ns >= g_stream_interval_ns) {
                    const u8 *jpeg = NULL;
                    u64 size = 0;
                    Result rc = screen_capture_jpeg(g_stream_stack, &jpeg, &size);
                    if (R_SUCCEEDED(rc) && size > 0) {
                        char part_hdr[128];
                        int plen = snprintf(part_hdr, sizeof(part_hdr),
                            "--frame\r\nContent-Type: image/jpeg\r\nContent-Length: %llu\r\n\r\n",
                            (unsigned long long)size);
                        if (plen <= 0 || (size_t)plen >= sizeof(part_hdr) ||
                            !http_write_all(g_stream_fd, part_hdr, (size_t)plen) ||
                            !http_write_all(g_stream_fd, jpeg, (size_t)size) ||
                            !http_write_all(g_stream_fd, "\r\n", 2)) {
                            server_stop_stream();
                        }
                    }
                    g_stream_last_frame_tick = armGetSystemTick();
                }
            }
        }

        if (pr < 0) {
            int pe_err = errno;
            g_srv_diag.last_poll_errno = pe_err;
            if (pe_err == EINTR || pe_err == EAGAIN || pe_err == EWOULDBLOCK) {
                g_srv_diag.poll_transient_errors++;
                svcSleepThread(5000000LL); // 5ms transient hiccup backoff
                continue;
            }
            // bsd service hiccup; rebuild sockets.
            g_srv_diag.poll_errors++;
            srv_record_event("poll_error", 0, pe_err, 0, 0, 0, true);
            LOGF("server: poll failed (errno=%d), rebuilding listener\n", pe_err);
            server_stop_stream();
            close(listen_fd);
            listen_fd = -1;
            if (mdns_fd >= 0) {
                mdns_close(mdns_fd);
                mdns_fd = -1;
            }
            if (disc_fd >= 0) {
                close(disc_fd);
                disc_fd = -1;
            }
            if (!retry_wait(idle))
                break;
            continue;
        }
        if (pr == 0)
            continue;

        // Service UDP discovery queries.
        if (disc_idx >= 0) {
            if (pfds[disc_idx].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                close(disc_fd);
                disc_fd = -1;
            } else if (pfds[disc_idx].revents & POLLIN) {
                handle_discovery_udp(disc_fd, cfg->port, &mdns_cfg, mdns_ready);
            }
        }

        // Service mDNS queries before HTTP accepts.
        if (mdns_idx >= 0) {
            if (pfds[mdns_idx].revents & (POLLERR | POLLHUP | POLLNVAL)) {
                LOGF("server: mdns socket error revents=0x%x, rebuilding mdns\n",
                     pfds[mdns_idx].revents);
                mdns_close(mdns_fd);
                mdns_fd = -1;
                mdns_ready = false;
            } else if (pfds[mdns_idx].revents & POLLIN) {
                mdns_handle_readable(mdns_fd, &mdns_cfg);
            }
        }

        // Check listener socket health.
        if (pfds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            g_srv_diag.listener_revents_errors++;
            g_srv_diag.last_listener_revents = (uint32_t)pfds[0].revents;
            srv_record_event("listener_revents", 0, 0, (uint32_t)pfds[0].revents, 0, 0, true);
            LOGF("server: listener error revents=0x%x, rebuilding listener\n",
                 pfds[0].revents);
            server_stop_stream();
            close(listen_fd);
            listen_fd = -1;
            svcSleepThread(50000000LL); // 50ms yield
            continue;
        }

        if (!(pfds[0].revents & POLLIN)) {
            // No incoming connection; yield briefly to prevent busy spinning on Core 3.
            svcSleepThread(2000000LL); // 2ms
            continue;
        }

        int client = accept(listen_fd, NULL, NULL);
        if (client < 0) {
            int ac_err = errno;
            g_srv_diag.last_accept_errno = ac_err;
            // Transient or peer-aborted accept errors must not tear down the
            // listener socket during heavy game/loading spikes.
            if (ac_err == EINTR || ac_err == EAGAIN || ac_err == EWOULDBLOCK ||
                ac_err == ECONNABORTED || ac_err == EPROTO ||
                ac_err == ENOBUFS || ac_err == ENOMEM ||
                ac_err == EMFILE || ac_err == ENFILE) {
                g_srv_diag.accept_transient_errors++;
                svcSleepThread(5000000LL); // 5ms yield
                continue;
            }
            g_srv_diag.accept_errors++;
            srv_record_event("accept_error", 0, ac_err, 0, 0, 0, true);
            LOGF("server: accept failed (errno=%d), rebuilding listener\n", ac_err);
            svcSleepThread(50000000LL); // 50ms yield
            close(listen_fd);
            listen_fd = -1;
            continue;
        }

        g_srv_diag.accepted_total++;
        handle_connection(client, cfg);
        // Graceful half-close: send FIN via shutdown(SHUT_WR), briefly wait for
        // and drain any trailing bytes / peer FIN so Horizon bsd:s emits a clean
        // FIN rather than TCP RST (WinError 10054) on back-to-back requests.
        if (client != g_stream_fd) {
            if (shutdown(client, SHUT_WR) < 0) {
                g_srv_diag.shutdown_errors++;
                g_srv_diag.last_shutdown_errno = errno;
            }
            char sink[256];
            int drained = 0;
            struct pollfd cp = { .fd = client, .events = POLLIN };
            for (int tries = 0; tries < 3 && drained < 2048; tries++) {
                int r = poll(&cp, 1, 10);
                if (r <= 0)
                    break;
                ssize_t n = recv(client, sink, sizeof(sink), 0);
                if (n <= 0)
                    break;
                drained += (int)n;
            }
            close(client);
        }

        // Cooperative yield after request processing: ensure Horizon OS Core 3
        // scheduler gives timeslices to system services and other sysmodules.
        svcSleepThread(2000000LL); // 2ms

        // Agent-requested power action: executed only after the response has
        // been sent and the connection closed, so the client gets its
        // confirmation before the console goes away.
        PowerAction act = power_take_scheduled();
        if (act != PowerAction_None) {
            LOGF("server: executing power action %d\n", act);
            svcSleepThread(200000000LL); // 200ms: let the response flush
            if (!power_perform(act))
                LOGF("server: power action failed\n");
            // For sleep, the PSC ReadySleep event arrives on a subsequent
            // iteration and quiesces sockets/HDLS as usual.
        }
    }

    server_stop_stream();
    http_set_idle_callback(NULL);
    if (listen_fd >= 0)
        close(listen_fd);
    if (mdns_fd >= 0)
        mdns_close(mdns_fd);
    if (disc_fd >= 0)
        close(disc_fd);
}

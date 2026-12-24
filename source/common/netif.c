#include "netif.h"

#ifdef __SWITCH__
#include <switch.h>
#include <netinet/in.h>

#include "log.h"

#include <string.h>

static bool g_nifm_ready;
static bool g_have_last_addr;
static uint32_t g_last_addr; // last sampled s_addr (0 = none/loopback)
static uint8_t g_zero_streak; // consecutive empty/failed reads before dropping baseline
static NetifDiag g_diag;

#define NETIF_ZERO_DEBOUNCE_COUNT 3

bool netif_init(void) {
    if (g_nifm_ready)
        return true;
    // Open nifm as Admin (a superset of User). libnx's nifmInitialize is
    // refcounted and ignores the service type on subsequent calls, so the FIRST
    // init in the process decides the session type. Using Admin here means
    // later admin-only calls (e.g. nifmSetNetworkProfile for DNS config) work;
    // the read-only calls this module makes are fine over an admin session.
    Result rc = nifmInitialize(NifmServiceType_Admin);
    if (R_FAILED(rc)) {
        // Fall back to User if Admin is somehow unavailable (read-only still ok).
        LOGF("netif: nifm:a init failed rc=0x%x, trying nifm:u\n", rc);
        rc = nifmInitialize(NifmServiceType_User);
        if (R_FAILED(rc)) {
            LOGF("netif: nifmInitialize failed rc=0x%x\n", rc);
            return false;
        }
    }
    g_nifm_ready = true;
    return true;
}

void netif_exit(void) {
    if (g_nifm_ready) {
        nifmExit();
        g_nifm_ready = false;
    }
}

bool netif_current_ipv4(uint32_t *out_s_addr) {
    if (!g_nifm_ready)
        return false;
    u32 addr = 0; // struct in_addr.s_addr (network byte order)
    Result rc = nifmGetCurrentIpAddress(&addr);
    g_diag.last_rc = rc;
    if (R_FAILED(rc)) {
        g_diag.last_fail_rc = rc;
        return false;
    }
    if (addr == 0)
        return false;
    // Reject loopback (127.x.x.x; addr is network byte order so o[0] is first octet).
    const uint8_t *o = (const uint8_t *)&addr;
    if (o[0] == 127)
        return false;
    if (out_s_addr)
        *out_s_addr = addr;
    return true;
}

bool netif_ipv4_changed(void) {
    if (!g_nifm_ready)
        return false;
    uint32_t cur = 0; // 0 means no usable address right now
    bool ok = netif_current_ipv4(&cur);
    if (!g_have_last_addr) {
        g_have_last_addr = true;
        g_last_addr = ok ? cur : 0;
        g_zero_streak = 0;
        if (ok && cur != 0)
            g_diag.last_valid_addr = cur;
        g_diag.cur_addr = g_last_addr;
        g_diag.zero_streak = g_zero_streak;
        return false; // baseline
    }
    if (!ok || cur == 0) {
        g_diag.invalid_reads++;
        // Ignore transient nifm glitches under heavy game/SD load so we don't
        // tear down listening sockets on a single failed IPC call.
        if (g_last_addr == 0) {
            g_diag.zero_streak = g_zero_streak;
            return false;
        }
        if (++g_zero_streak < NETIF_ZERO_DEBOUNCE_COUNT) {
            g_diag.zero_streak = g_zero_streak;
            return false;
        }
        g_diag.last_prev_addr = g_last_addr;
        g_diag.last_same_ip = false;
        g_diag.zero_drops++;
        g_zero_streak = 0;
        g_last_addr = 0;
        g_diag.cur_addr = 0;
        g_diag.zero_streak = 0;
        return true;
    }
    g_zero_streak = 0;
    g_diag.zero_streak = 0;
    if (cur != g_last_addr) {
        bool same_as_valid = (g_diag.last_valid_addr != 0 && cur == g_diag.last_valid_addr);
        g_diag.last_prev_addr = g_last_addr;
        g_diag.last_same_ip = same_as_valid;
        if (same_as_valid && g_last_addr == 0)
            g_diag.same_ip_recoveries++;
        else if (g_last_addr != 0)
            g_diag.real_ip_changes++;
        g_last_addr = cur;
        g_diag.last_valid_addr = cur;
        g_diag.cur_addr = cur;
        return true;
    }
    g_diag.last_valid_addr = cur;
    g_diag.cur_addr = cur;
    return false;
}

void netif_reset_baseline(void) {
    g_have_last_addr = true;
    g_last_addr = 0;
    g_zero_streak = 0;
    g_diag.cur_addr = 0;
    g_diag.zero_streak = 0;
}

void netif_get_diag(NetifDiag *out) {
    if (!out)
        return;
    *out = g_diag;
    out->nifm_ready = g_nifm_ready;
    out->cur_addr = g_last_addr;
    out->zero_streak = g_zero_streak;
}

#else // host / test build

#include <string.h>

bool netif_init(void) { return false; }
void netif_exit(void) {}
bool netif_ipv4_changed(void) { return false; }
void netif_reset_baseline(void) {}
void netif_get_diag(NetifDiag *out) { if (out) memset(out, 0, sizeof(*out)); }

bool netif_current_ipv4(uint32_t *out_s_addr) {
    // 127.0.0.1 in network byte order, for deterministic host tests.
    *out_s_addr = 0x0100007f;
    return true;
}

#endif

# sys-autopilot

## 1.7.7

### Patch Changes

- **Fixed severe `v1.7.6` TCP RST regression on Horizon `bsd:s` (`server.c`)**:
  - Removed the post-`shutdown(SHUT_WR)` `poll(&cp, 1, 10)` + `recv()` drain loop introduced in `v1.7.6`, which caused widespread `WinError 10054` / `ECONNRESET` resets on subsequent connections (proven via hardware A/B testing on Switch FW `23.6.0`: `v1.7.6` `1/36` OK vs `v1.7.5` `238/238` OK vs `v1.7.6` without that loop `178/178` OK).
  - Kept the verified `ip_same_recovery` fix (do not rebuild `listen_fd` when `nifm` recovers the same IP) and the RAM-only `GET /diagnostics/net` endpoint with `accepted`, `readReqFail`, `reqCompleted`, and `shutdownErrors` counters.
  - Huge thanks to [@vault-boy-13](https://github.com/vault-boy-13) for catching the `v1.7.6` regression immediately and providing exact `curl` / `python` / `/diagnostics/net` captures!

## 1.7.6

### Patch Changes

- **Keep `listen_fd` Alive on `ip_same_recovery`, Graceful Half-Close & Extended `/diagnostics/net`**:
  - **Do not rebuild `listen_fd` or active stream when `nifm` recovers the same IP (`server.c`)**: Only rebuild discovery/mDNS sockets on `ip_same_recovery`; tear down `listen_fd` only on a genuinely different IP or initial acquisition.
  - **Graceful TCP close (`server.c`)**: After `shutdown(SHUT_WR)`, briefly drain trailing bytes / wait for peer FIN (bounded to 3 × 10ms / 2 KB) before `close()` so Horizon `bsd:s` completes with FIN instead of TCP RST on back-to-back sequential HTTP requests.
  - **Extended RAM-only `GET /diagnostics/net` (`netif.c`, `http.c`, `server.c`, `routes.c`)**: Retained the zero-SD-I/O diagnostics endpoint and added `accepted`, `readReqFail`, `reqCompleted`, `shutdownErrors`, and `lastShutdownErrno` counters.
  - Special thanks to [@vault-boy-13](https://github.com/vault-boy-13) for the thorough diagnostic capture and report that ruled out `nifm` rebuilds as the direct cause of the sequential `WinError 10054` resets!

## 1.7.5

### Patch Changes

- **Load-Spike Disconnect Fixes, Full Code Audit & Docs/Skill Sync**:
  - **Prevent false socket teardowns under heavy game/SD load (`netif.c`, `server.c`)**: Added `NETIF_ZERO_DEBOUNCE_COUNT = 3` debounce so a single transient `nifmGetCurrentIpAddress()` failure no longer wipes all sockets. `listen_fd` and active MJPEG streams are only rebuilt when a new valid IP is acquired; transient `poll()`/`accept()` errors (`EINTR`, `EAGAIN`, `EWOULDBLOCK`, `ECONNABORTED`, `EPROTO`, `ENOBUFS`, `ENOMEM`, `EMFILE`, `ENFILE`) no longer tear down `listen_fd`. Added 2s retry backoff for failed `mdns_announce()`, `TCP_NODELAY`, `disc_fd` cleanup on hard `poll()` failure, `req.fd >= 0` guard before `drain_body()`, JSON-escaped discovery hostname, and removed dead keep-alive loop in `handle_connection()`.
  - **Fixed `titles_foreach()` missing `ncm`/`ns` initialization (`titles.c`)**: Properly initializes and exits `ncm` and `ns` inside `titles_foreach()`, fixing `/titles`, `list_installed_titles`, and 4IFIR `launch_nro` auto-selection outside `install_stream()`. Added `namesz == 0` and `sizeof(le->name)` bounds guards in `resolve_name()`.
  - **Fixed dev `.nro` `APP_VERSION` (`app/Makefile`, `Makefile`, `app/source/main.c`)**: Exported `APP_VERSION` from `$(TOPDIR)/../package.json` (previously embedded `0.0.0-dev`), added `make -C app clean` to root `clean`, displayed version in banner, and added missing exit calls.
  - **Hardened IPC, JSON escaping, uploads & bounds checks (`telemetry.c`, `process.c`, `memory.c`, `install.c`, `oauth.c`, `mcp.c`, `routes.c`, `http.c`, `files.c`, `diagnostics.c`, `input.c`, `config.c`)**: Single `smInitialize()`/`smExit()` around telemetry service reads before SD `statvfs`; single `pmdmnt` session during `process_terminate()` wait loop; checked `smInitialize()` before `smExit()` across modules; fixed `install_init()` partial-init leak, XCI meta-NCA `verify` flag, and overlapping entry check; fixed `mcp.c` `head[96]` truncation (now `128`), `send_rpc_error()` escaping/clamping, `controller_handshake` `delayMs`/`screenshotDelayMs`, `tool_upload_file()` / `oauth_revoke_token()` `fflush`/`ferror`/`fclose` + rename-before-remove; fixed `routes.c` OAuth discovery `strncmp` `38->37`, `handle_install()`/`handle_diagnostics_crash()` escaping, `handle_stream()` initial write failure check, negative JSON `address` wrap, and `data_str` headroom sizing; fixed `http.c` `POLLNVAL` 10s spin, `202`/`403` status reasons, `%00` URL decode, `\` in `host_safe`, and `http_send_error()` escaping; fixed `diagnostics.c` `out_log_sz == 0` bounds; stopped `input_release()` from attaching a detached controller; sanitized explicit `hostname` in `config.c`; fixed `oauth.c` `g_tokens_mtime` reset when `tokens.txt` is missing.
  - **Tooling & docs parity**: Fixed `scripts/discover.sh` cleanup trap, updated `scripts/gen_tools.py` + regenerated `mcp_tools.h` (`200ms` default tap, 4IFIR `launch_nro`, `screenshotDelayMs`, `rtldSize`), and updated `README.md` and `SKILL.md` (all copies) to match v1.7.5 behavior and all 51 MCP tools.

## 1.7.4

### Patch Changes

- **TCP Connection Reset, `launch_nro` 4IFIR, Screenshot 503 & Controller Applet Fixes**:
  - **Fixed `WinError 10054` / `ConnectionResetError` (`server.c`)**: Always drain unread request body bytes via `drain_body()` before `shutdown(SHUT_WR)` / `close()`, preventing Horizon OS `bsd:s` from sending `TCP RST` on rapid `POST /input/tap` or `POST /input/hold` after `POST /process/terminate`.
  - **Fixed `POST /process/launch_nro` on 4IFIR / `override_any_app` (`process.c`, `routes.c`)**: When `host_title_id` and `override_config.ini` `title_id` are absent, automatically selects the first installed base Application via `titles_foreach()` and holds `BTN_R` across `pmshellLaunchProgram()` so Title Override triggers instead of failing `pm:shell` on Album applet (`010000000000100D`). Returns clear `400`/`404`/`409` JSON errors instead of bare `500`.
  - **Friendly `GET /screenshot` 503 (`routes.c`, `http.c`)**: Returns `503 Service Unavailable` with a descriptive JSON error during scene transitions or console-only homebrew instead of `500`.
  - **Controller Applet Compatibility & MCP Tools (`input.c`, `mcp.c`)**: `input_detach()` now calls `input_suspend()` to fully release the HDLS work buffer (avoiding `controller` applet `0100000000001003` crash `2162-0002`), and exposed `controller_attach` / `controller_detach` as MCP tools.

## 1.7.3

### Patch Changes

- **Wake-from-Sleep Wi-Fi Reconnect Fix & Zero-Config Auto-Discovery**:
  - **Sleep/Wake Network Recovery (`netif.c`, `server.c`)**: Reset IPv4 baseline on `PowerEvent_Wake` so when Wi-Fi finishes DHCP (2–4s after waking), sockets are reliably rebuilt even if the router re-assigns the exact same IP address.
  - **Periodic mDNS Keepalive (`server.c`)**: Re-broadcast mDNS announcement every 60s so routers and Windows clients do not evict `.local` cache entries during idle periods.
  - **UDP Discovery Responder (Port `4151`)**: Added lightweight UDP broadcast responder (`SYS_AUTOPILOT_DISCOVER`) returning console hostname, IP, HTTP port, and version in <10ms.
  - **Cross-Platform `scripts/discover.py` & `SKILL.md` Update**: Added zero-dependency Python 3 discovery script (UDP `4151` + fast `/24` TCP `4150` + `/status` fallback) and updated `SKILL.md` so AI agents locate the Switch automatically on Windows/macOS/Linux without asking for an IP.

## 1.7.2

### Patch Changes

- **HTTP Connection Reset (`WinError 10054`) & Controllers Menu Crash Fix**:
  - **Honest `Connection: close`**: Single-threaded `server.c` now advertises `Connection: close` on responses instead of `Keep-Alive: timeout=10` (which previously closed sockets after 50ms, causing `WinError 10054` / `ConnectionResetError` in pooled clients like Python `requests`/`httpx` and rapid screenshot loops).
  - **Resilient Listener Recovery**: `accept()` errors (other than `EAGAIN`/`EWOULDBLOCK`/`EINTR`) now rebuild `listen_fd` with a 50ms yield so the listener cannot stay wedged on `bsd:s` errors.
  - **Controllers Menu (`qlaunch`) Crash Fix**: Changed virtual Pro Controller `npadInterfaceType` from `HidNpadInterfaceType_Bluetooth` to `HidNpadInterfaceType_USB` (`input.c`) so opening the system Controllers tab while the virtual controller is Player 1 (and physical Joy-Cons are Player 2) no longer crashes Horizon OS / Atmosphère querying nonexistent Bluetooth pairing data.

## 1.7.1

### Patch Changes

- **System Pool RAM & Session Footprint Optimization (~940 KB saved with zero feature cuts)**:
  - Unified mutually exclusive static buffers (`screen.c`, `files.c`, `install.c`, `memory.c`, `mcp.c`) into a single shared 512 KB `g_scratch_buf` (`scratch.c`/`scratch.h`).
  - Reduced `INNER_HEAP_SIZE` from 1 MB (`0x100000`) to 512 KB (`0x80000`).
  - Made `hiddbgInitialize()` lazy on first button/touch request (`input.c`) instead of holding a persistent `hid:dbg` session at boot.
  - Tuned `num_bsd_sessions` from 8 to 5 to reduce `bsd:s` transfer memory and session pressure alongside other sysmodules.

## 1.7.0

### Minor Changes

- **Pointer Chains & Memory Search (`POST /memory/pointer`, `POST /memory/search`, MCP `pointer_peek`, `pointer_poke`, `search_memory`)**:
  - Multi-level pointer chain dereferencing (`[base + off0] -> + off1 -> ...`) with optional read or write in a single debug attach.
  - Pattern and typed-value RAM search across `heap`, `main`, or `alias` (up to 64 matches, 64 MB scan cap with Core 3 cooperative yields every 256 KB).
  - Fixed `main` NSO resolution (`mods[1]` instead of `mods[0]`/`rtld` on multi-module titles) and added `rtldBase`, `rtldSize`, and `moduleCount` to `/memory/layout`.
  - Fixed silent hex truncation in `peek_memory` (REST up to 4096B, MCP up to 1024B) and added `type` (`u8`/`u16`/`u32`/`u64`) support to MCP `poke_memory`, plus strict address/hex validation and HTTP 409 when no foreground app is running.
- **Telemetry v2 (`GET /telemetry`, MCP `get_telemetry`)**:
  - Fixed SoC and PCB temperatures on Horizon OS 10.0.0–22.5.0+ using session-based `tsOpenSession`/`tsSessionGetTemperature`.
  - Added live cooling fan speed percentage (`fan.percent`) via `fan` service and SD card capacity (`sdCard.freeBytes`, `sdCard.totalBytes`) via `statvfs`.
  - Consolidated `psm` battery info into a single lazy session and removed hardcoded `timeshift.log` polling.
- **Controller Handshake MCP Tool**: Exposed `controller_handshake` (L+R 300ms pairing) as a native MCP tool with optional screenshot.
- **Expanded Crash Diagnostics**: Increased crash report read cap from 4 KB to 12 KB (streaming full JSON without 1 KB truncation) and switched latest-report selection to `st_mtime`.
- **Stability & Security Hardening**:
  - Sleep/wake hardening: added `PscPmModuleId_Nifm`/`Hid` dependencies, acknowledged all PSC state transitions (including `default`), guarded duplicate sleep/wake events, and added sleep-abort polling inside HTTP I/O transfers.
  - Fixed `netif.c` loopback check that rejected valid `.127` LAN IPs.
  - Hardened `http.c` (`Content-Length` validation, comma-separated `Connection: close`, bounded `snprintf`) and `files.c` (checked `fflush`/`fclose` before atomic rename, directory rejection, JSON path escaping, 256 KB listing cap).
  - Fixed `process_terminate()` blind double-tap `A` and verified `hbmenu_nextload.cfg` writes.
  - Fixed `install.c` NSP entry offset sorting, raised `cnmt_nca` buffer to 64 KB, deduplicated reinstall records, and released `ncm`/`ns`/`es` sessions immediately after install.
  - Fixed MCP `upload_file` to support empty files (`content: ""`).

## 1.6.1

### Patch Changes

- **Hard Freeze & Core 3 CPU Starvation Prevention**:
  - Fixed infinite 0ms spin loop in `server.c`: added explicit health checks for `POLLERR`, `POLLHUP`, and `POLLNVAL` on listener and mDNS descriptors with automatic socket teardown and cooperative delay.
  - Added 50ms yield and listener rebuild on fatal `accept()` socket errors (`EMFILE`, `ENFILE`, `EBADF`, `EINVAL`) to prevent CPU starvation when connections fail.
  - Added mandatory 2ms cooperative yield in main server loop to guarantee Horizon OS Core 3 scheduler fair timesharing across all system services.
  - Fixed premature sleep/wake resumption: `ReadyAwakenCritical` is now treated as internal pre-wake phase; network stack only resumes on `ReadyAwaken` and `Awake` with 300ms settling grace period.
  - Increased `num_bsd_sessions` from 4 to 8 to prevent socket table exhaustion under concurrent network traffic.
  - Added safe on-demand `psm` session wrapping for battery charge fields query.

## 1.6.0

### Minor Changes

- **Direct Memory Access (Layout, Query, Peek & Poke)**: Full virtual RAM reading and writing interface for active games and homebrew applications (sys-botbase feature parity with modern REST and MCP):
  - `GET /memory/layout` (MCP: `get_memory_layout`): Retrieves active application PID, Title ID, 32-byte Build ID, and virtual base addresses & sizes for Main NSO (`main`), dynamic heap (`heap`), and alias region (`alias`) via `pm:dmnt`, `ldr:dmnt`, and `svcGetInfo`.
  - `GET /memory/query` / `POST /memory/query` (MCP: `query_memory`): Inspects page memory mapping, size, memory type, and access permissions (`readable`, `writable`, `executable`) at any virtual address via `svcQueryDebugProcessMemory`.
  - `POST /memory/peek` (MCP: `peek_memory`): Directly reads raw memory bytes (up to 4096 bytes via REST, 1024 bytes via MCP) from target process virtual memory via `svcReadDebugProcessMemory`. Decodes hex dump, `u32`, and `u64` values.
  - `POST /memory/poke` (MCP: `poke_memory`): Directly writes raw bytes (hex string or typed integers `u8`, `u16`, `u32`, `u64`) into writable virtual memory of the active game via `svcWriteDebugProcessMemory`.
  - **Zero-Stall Lazy Debug Lifecycle**: Connects to the target process lazily on each request and immediately detaches via `svcCloseHandle` without leaving open debug handles, stalling game frames, or causing session exhaustion.

## 1.5.0

### Minor Changes

- [#21](https://github.com/TooTallNate/sys-autopilot/pull/21) [`a7c9a45`](https://github.com/TooTallNate/sys-autopilot/commit/a7c9a450c325da9667df6c4466ad2b4e211c65c3) Thanks [@TooTallNate](https://github.com/TooTallNate)! - Add a tool to list installed titles. `GET /titles` (and the
  `list_installed_titles` MCP tool) enumerates the base applications installed on
  the console across SD, internal storage, and an inserted gamecard, returning
  each title's id, content-meta version, storage, and display name (resolved from
  its control data / NACP). Read-only — uses the `ncm`/`ns` access the installer
  already declares, no new NPDM services.

- [#16](https://github.com/TooTallNate/sys-autopilot/pull/16) [`c2a15c3`](https://github.com/TooTallNate/sys-autopilot/commit/c2a15c30fddbd33d402c9e149211a731ab64cb00) Thanks [@TooTallNate](https://github.com/TooTallNate)! - Add system-settings tools (REST + MCP):

  - `get_theme` / `set_theme` — read/set the UI theme (light or dark).
  - `get_nickname` / `set_nickname` — read/set the console's device nickname.
  - `get_brightness` / `set_brightness` — read/set screen brightness (0.0–1.0).
  - `get_volume` / `set_volume` — read/set master volume (0.0–1.0).
  - `airplane_mode` — enable airplane mode (disable wireless). One-way: it cuts
    the server's own connectivity and cannot be undone remotely, so there is no
    remote re-enable.
  - `get_auto_time` / `set_auto_time` — read/set internet clock synchronization.
  - `get_datetime` / `set_datetime` — read the local date/time/timezone, or set
    the date/time (written via the network system clock, which the displayed time
    follows). The timezone can't be changed remotely. If internet time sync is
    on, the OS may re-sync later; disable it first to make a manual time stick.
  - `status` now also reports `batteryPercent` and `charging`.

  Exposed both as MCP tools and `/settings/*` REST endpoints. Adds the `lbl`,
  `audctl`, and `psm` services to the NPDM (theme/nickname/auto-time use the
  existing `set:sys`, date/time uses `time:s`, airplane mode uses `nifm`).

  Note: `set_theme` updates the stored setting immediately but the HOME menu
  only reflects it after it reloads (sleep/wake or reboot); brightness and volume
  take effect live.

- [#18](https://github.com/TooTallNate/sys-autopilot/pull/18) [`af94253`](https://github.com/TooTallNate/sys-autopilot/commit/af94253e704fba9bd515881d12f27c8b6051b9e6) Thanks [@TooTallNate](https://github.com/TooTallNate)! - Add network title installation. Stream an NSP straight to the console with a
  single `curl -T` and it is installed into NCM content storage and registered
  so it appears on the HOME menu — no SD-card staging, nothing to clean up.

  ```sh
  curl -g -T "Game [0100...000][v0].nsp" http://<ip>:4150/install
  ```

  - New `POST`/`PUT /install[?storage=sd|nand]` endpoint. The NSP is streamed
    (sized from `Content-Length`), so multi-GB titles install without buffering
    to disk.
  - Parses the PFS0/NSP, writes each NCA via the NCM placeholder/register flow,
    verifies each NCA's SHA-256 against its content id, parses the CNMT, sets the
    content-meta database entry, imports the ticket (`es`), and pushes the
    application record (`ns`). Rolls back written content on failure.
  - No external keys required: NCAs are copied byte-for-byte, and the CNMT is read
    from the registered meta NCA via the firmware's own decryption.
  - Adds the `ncm`, `ns:am2`, and `es` services to the NPDM and vendors small
    ns/es IPC wrappers that libnx does not expose.

  NSP only for now; compressed NSZ is planned as a follow-up.

- [#20](https://github.com/TooTallNate/sys-autopilot/pull/20) [`b6c7144`](https://github.com/TooTallNate/sys-autopilot/commit/b6c7144504fc6cbe3d934faf8d81267e017239af) Thanks [@TooTallNate](https://github.com/TooTallNate)! - Install **XCI** (gamecard image) titles via the existing `/install` endpoint.
  The container format is auto-detected from the stream — `PFS0`/NSP installs as
  before, and an XCI is recognized by its `HEAD` card-header magic (both trimmed
  and full layouts). For XCI, the installer skips to the root HFS0, locates the
  `secure` partition, and streams its NCAs into NCM using the same
  placeholder/register → CNMT → application-record flow as NSP. Fully streaming
  (sized from `Content-Length`); no extra sysmodule memory is reserved.

  Verified on hardware: a retail XCI installs and launches.

  Note: gamecard NCAs are not guaranteed to hash to their filename content id, so
  the per-NCA SHA-256 check (kept for NSP) is skipped for XCI; the meta NCA is
  still verified and the CNMT drives registration.

## 1.4.1

### Patch Changes

- [#13](https://github.com/TooTallNate/sys-autopilot/pull/13) [`3a2abd0`](https://github.com/TooTallNate/sys-autopilot/commit/3a2abd0e319953fddd192c9f99f77db9d22bcea3) Thanks [@TooTallNate](https://github.com/TooTallNate)! - Fix the console hanging on wake-from-sleep when file logging is enabled
  (`log = true`). The log sink writes to the SD card, and a write triggered
  during the PSC sleep transition (e.g. the "power: sleeping" line) issued
  fsp-srv I/O inside the window between the sleep notification and
  acknowledgement, which hangs the wake sequence. File writes are now suspended
  for the duration of the sleep/wake transition.

- [#15](https://github.com/TooTallNate/sys-autopilot/pull/15) [`1aeb7da`](https://github.com/TooTallNate/sys-autopilot/commit/1aeb7da23d96b540eeaee876d77d4b4644036ae7) Thanks [@TooTallNate](https://github.com/TooTallNate)! - Re-advertise mDNS when the network changes (wifi reconnect, airplane-mode
  toggle, DHCP renewal) so the console's `<hostname>.local` name keeps resolving
  without a reboot. Previously the advertisement only happened at startup, so it
  went stale after connectivity changes.

  - Detects connectivity changes by polling nifm for the current IP every ~2s
    and acting when it changes. (We tested nifm's connectivity-change event on
    hardware; on an unsubmitted request it never fires, so polling is the
    reliable trigger.)
  - On a detected IP change, the HTTP listener and mDNS socket are both rebuilt
    (a network teardown can otherwise leave the listener silently not accepting).
  - Unsolicited announcements now retry until a send actually succeeds, instead
    of giving up while routing is still coming up after the network returns.

  Sleep-safety: the IP poll runs only while awake, so no nifm IPC hits the PSC
  sleep window. (The one confirmed sleep/wake hazard is filesystem I/O during
  the transition, fixed separately by suspending the log sink.)

## 1.4.0

### Minor Changes

- [#11](https://github.com/TooTallNate/sys-autopilot/pull/11) [`9392d7e`](https://github.com/TooTallNate/sys-autopilot/commit/9392d7e8e8b66da6955ce2c00a234fc35ec69fbb) Thanks [@TooTallNate](https://github.com/TooTallNate)! - Add optional file logging for the sysmodule. Since a sysmodule has no console
  output, diagnostics can now be captured by setting `log = true` in
  `config.ini`; output is appended to `sdmc:/config/sys-autopilot/log.txt`.
  Logging is off by default and gated at runtime, so it has no cost when unused.

- [#10](https://github.com/TooTallNate/sys-autopilot/pull/10) [`4851df6`](https://github.com/TooTallNate/sys-autopilot/commit/4851df624f862991392fd5f3fb8473da323b8bd9) Thanks [@TooTallNate](https://github.com/TooTallNate)! - Add mDNS / DNS-SD network discovery. The console now advertises itself on the
  local network as `<hostname>.local` and publishes the `_sys-autopilot._tcp`
  service with a TXT record describing the version/path/auth/model/firmware/
  Atmosphère version, so MCP clients and `curl` can target a stable name instead
  of a hard-coded IP.

  - New `hostname` key in `config.ini`. When blank it auto-generates
    `switch-<last 4 of serial>`, which is unique per console so two devices on
    the same network don't collide.
  - The LAN address is obtained from `nifm` (a sysmodule's `gethostid()` only
    ever returns loopback), with the server retrying until the interface is up.
  - New `scripts/discover.sh` helper browses for consoles on the LAN.

## 1.3.0

### Minor Changes

- [#8](https://github.com/TooTallNate/sys-autopilot/pull/8) [`4a246b9`](https://github.com/TooTallNate/sys-autopilot/commit/4a246b9cb581cc64744d2a19e6f0d7ea2dda076d) Thanks [@TooTallNate](https://github.com/TooTallNate)! - Add file hashing for upload verification. A new `hash_file` MCP tool computes a
  file's SHA-256 (hardware-accelerated and streamed in 32 KB chunks, so memory use
  is constant for any file size) and returns just the 64-char hex digest. Passing
  an `expected` digest also reports a `matched` boolean, so an agent can confirm an
  upload landed intact in a single round-trip. The same digest is available over
  the raw HTTP API via `GET /files/hash?path=...`.

## 1.2.0

### Minor Changes

- [#7](https://github.com/TooTallNate/sys-autopilot/pull/7) [`8552135`](https://github.com/TooTallNate/sys-autopilot/commit/8552135cb90a8a102b2857e0d73b64a9cd8916a2) Thanks [@TooTallNate](https://github.com/TooTallNate)! - Add `create_token` and `revoke_token` MCP tools. `create_token` mints a
  bearer token over the already-authenticated MCP channel; `revoke_token`
  removes a previously issued token again (agents can clean up after
  themselves). This lets agents use the raw HTTP
  API (e.g. `curl -T` for large file uploads, where base64 tool-call
  content would be impractical) without being handed credentials out of
  band. Tokens share the `tokens.txt` store and revocation model with the
  OAuth flow.

- [#6](https://github.com/TooTallNate/sys-autopilot/pull/6) [`f5f4be8`](https://github.com/TooTallNate/sys-autopilot/commit/f5f4be8855d892c438540863a6fedb8fa9fd287c) Thanks [@TooTallNate](https://github.com/TooTallNate)! - Input MCP tools (`tap_buttons`, `tap_sequence`, `hold_buttons`,
  `release_buttons`, `set_stick`, `clear_input`) accept an optional
  `"screenshot": true` argument that appends a screenshot (taken after an
  optional `screenshotDelayMs`, default 250ms) to the tool result as an
  image content block — saving the agent a separate screenshot round trip
  after every input.

- [#2](https://github.com/TooTallNate/sys-autopilot/pull/2) [`7930a11`](https://github.com/TooTallNate/sys-autopilot/commit/7930a11f81097124c3411eaaa56f8706344a28ea) Thanks [@TooTallNate](https://github.com/TooTallNate)! - Add an OAuth 2.1 browser login flow for MCP clients. When username/password
  are configured, clients like Claude Code now authenticate with zero manual
  header configuration: the first 401 triggers metadata discovery (RFC 9728 /
  RFC 8414), dynamic client registration (RFC 7591), and a browser login page
  served by the Switch; after signing in, the client receives a non-expiring
  bearer token via the authorization-code + PKCE S256 grant. Tokens are
  persisted to `config/sys-autopilot/tokens.txt` (revoke by deleting a line).
  Also adds CORS support for browser-based MCP clients.

- [#5](https://github.com/TooTallNate/sys-autopilot/pull/5) [`0a3b148`](https://github.com/TooTallNate/sys-autopilot/commit/0a3b14837ec838816bcc1281f7489cf2d398faf8) Thanks [@TooTallNate](https://github.com/TooTallNate)! - Add `sleep`, `restart`, and `power_off` MCP tools (and matching
  `POST /power/sleep|restart|off` REST endpoints) so agents can manage
  console power state. Actions execute only after the confirmation
  response has been delivered; tool descriptions carry explicit warnings
  about server availability (sleep and power-off require physical human
  interaction to recover; restart may too, depending on bootloader
  autoboot configuration).

### Patch Changes

- [#4](https://github.com/TooTallNate/sys-autopilot/pull/4) [`984167d`](https://github.com/TooTallNate/sys-autopilot/commit/984167df764f4ab3cb1f041e32070b5252faa56e) Thanks [@TooTallNate](https://github.com/TooTallNate)! - Fix console crash on sleep (hard restart on wake). Two changes were
  required: the HDLS work buffer (transfer memory mapped into the hid
  sysmodule) is now attached lazily and released when the console
  prepares to sleep, and the sysmodule registers as a PSC power
  management module so it can close its listener socket and quiesce all
  bsd IPC before acknowledging the sleep transition. Previously the held
  HDLS state and live socket activity made the sleep sequence fail (omm
  abort with psc error 2165-1001, occasional bsdsockets aborts), forcing
  a full reboot on wake. The virtual controller re-attaches automatically
  on the first input request after wake.

## 1.1.0

Initial public release.

- Persistent HTTP server sysmodule (auto-starts at boot via boot2)
- Native MCP endpoint at `POST /mcp` (stateless Streamable HTTP, JSON-RPC 2.0)
  with 12 tools: screenshots returned as image content, controller input
  (taps, sequences, holds, sticks), and SD card file access
- REST API with JSON request bodies for input endpoints
- JPEG screenshots via `caps:sc` (firmware 10.0.0+)
- Virtual Pro Controller input injection via `hiddbg` HDLS
- File upload/download/listing/deletion rooted at `sdmc:/`; MCP
  `upload_file` content is streamed to disk so size is bounded by the SD
  card, not RAM
- INI configuration (`/config/sys-autopilot/config.ini`): port, bearer
  token and/or HTTP Basic credentials
- Dev `.nro` flavor of the same server for fast iteration via nxlink

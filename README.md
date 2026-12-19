# sys-autopilot-plus

An enhanced Nintendo Switch (Atmosphère) sysmodule that runs a persistent HTTP server on
the console. It exposes a REST API **and a native MCP (Model Context Protocol)
endpoint** for live video streaming, telemetry, taking screenshots, injecting controller input,
managing processes, and reading/writing files on the SD card — everything an AI agent needs to drive
the Switch while testing homebrew applications and commercial titles.

## What's New in sys-autopilot-plus

- 🧠 **Direct Process Memory Access (`/memory/*`, tools `get_memory_layout`, `query_memory`, `peek_memory`, `poke_memory`, `pointer_peek`, `pointer_poke`, `search_memory`)**: Real-time virtual RAM inspection, pointer-chain resolution, pattern/value search, and modification for active games and homebrew applications (sys-botbase feature parity with modern REST and native MCP). Safely reads and writes memory via Horizon OS kernel syscalls (`svcReadDebugProcessMemory`, `svcWriteDebugProcessMemory`, `svcQueryDebugProcessMemory`) and `ldr:dmnt` with single-attach lazy lifecycle and zero handle leakage. Supports relative offsets (`main` NSO, `heap`, `alias`) and absolute addresses.
- 🎥 **Live MJPEG Video Stream (`GET /stream`)**: Real-time video streaming directly to any browser, media player, or vision pipeline via `multipart/x-mixed-replace` with configurable FPS (default 10 FPS, range 1–30).
- 📊 **Hardware & System Telemetry (`GET /telemetry`, tool `get_telemetry`)**: Live CPU, GPU, and EMC clock frequencies, SoC/PCB/battery temperatures (FW 10.0.0–22.5.0+ session API), cooling fan speed (%), battery metrics, SD card free/total bytes, and active foreground Process ID / Title ID.
- 🎮 **Self-Healing Virtual Controller**: Transparent recovery from Horizon OS HDLS device handle invalidation (`0x1c24ca`) when launching or switching titles, plus native `controller_handshake` (L+R pairing) in both REST and MCP.
- 🚀 **Process Lifecycle Management (`/process/*`, tools `get_running_process`, `launch_title`, `launch_nro`, `terminate_process`)**: Remotely launch installed titles, execute homebrew NROs, or terminate running games.
- 🩺 **Crash Diagnostics (`GET /diagnostics/crash`, tool `get_last_crash_report`)**: Automatically read, parse, and analyze the latest Atmosphère crash reports (up to 12 KB, sorted by modification time) from `sdmc:/atmosphere/crash_reports/`.
- 🛡️ **Atmosphère 1.11+ & Horizon OS 22.x+ Stability**: Fixed upstream boot crashes (`OutOfSessions` 2021-0003), memory exhaustion (`ResultLimitReached` 2001-0132), Core 3 busy-loop freezes, and sleep/wake race conditions.

Typical agent loop:

1. `curl -T myapp.nro` — deploy a fresh build
2. `screenshot` + `tap_buttons` MCP tools — navigate to hbmenu and launch it
3. `screenshot` / `read_file` — observe the app and its log files, iterate

## Requirements

- Switch running [Atmosphère](https://github.com/Atmosphere-NX/Atmosphere) CFW
- Firmware **10.0.0+** (uses the native `caps:sc` JPEG screenshot command)
- Building: [devkitPro](https://devkitpro.org/) with `switch-dev` (devkitA64 + libnx)

## Building

```sh
make            # builds sys-autopilot.nsp (the sysmodule exefs)
make dist       # assembles an SD-card-ready tree under dist/
make -C app     # builds the dev .nro flavor (see below)
./tests/run.sh  # host-side test suite (no devkitPro required)
```

## Installing

Download the latest `sys-autopilot-plus-<version>.zip` from
[Releases](https://github.com/Vasin228/sys-autopilot-plus/releases) and extract
it to the root of your SD card. Or build from source and copy the contents of
`dist/` to the root of your SD card:

```
atmosphere/contents/4200000000004150/exefs.nsp
atmosphere/contents/4200000000004150/toolbox.json
atmosphere/contents/4200000000004150/flags/boot2.flag
config/sys-autopilot/config.ini
switch/sys-autopilot/sys-autopilot.nro   # optional standalone dev app (hbmenu)
```

Reboot. The server starts automatically at boot (boot2) and listens on port
4150 by default.

> Tip: disable auto-sleep in System Settings while driving the console
> remotely — sleep mode drops the network connection.

## Configuration

`sdmc:/config/sys-autopilot/config.ini` (created automatically on first boot
if missing):

```ini
[server]
; TCP port the HTTP server listens on.
port = 4150

; Name advertised on the local network via mDNS / DNS-SD (Bonjour).
; The console becomes reachable at '<hostname>.local' and advertises the
; '_sys-autopilot._tcp' service so clients can discover it without an IP.
; Leave blank to auto-generate 'switch-<last 4 of serial>' (unique per console).
hostname =

; Optional authentication. Auth is enforced when EITHER a bearer token
; is set, or both username and password are set (HTTP Basic).
; Clients may then use 'Authorization: Bearer <token>' or Basic auth.
; Setting username+password also enables the OAuth browser login flow
; for MCP clients (see below).
token =
username =
password =

; Write diagnostics to log.txt next to this file (the sysmodule has no
; console output). Off by default; set to true when troubleshooting.
log = false
```

Changes take effect after a reboot. Note this is plain HTTP — auth protects
against casual LAN access only. OAuth-issued tokens live in
`config/sys-autopilot/tokens.txt` next to this file.

> The sysmodule has no console output. To capture diagnostics, set `log = true`
> in `config.ini` and reboot — it appends to
> `sdmc:/config/sys-autopilot/log.txt`.

## Network discovery (mDNS / Bonjour)

So you don't have to chase the console's DHCP-assigned IP, the sysmodule
advertises itself on the local network via multicast DNS (the same Bonjour /
zeroconf mechanism used by printers and Chromecasts). Two things are exposed:

- **A hostname** — the console answers to `<hostname>.local`. When `hostname`
  is blank it defaults to `switch-<last 4 of serial>` (e.g. `switch-5322`),
  unique per console. Use it anywhere you'd use the IP:

  ```sh
  curl http://switch-5322.local:4150/status
  ```

- **A discoverable service** — `_sys-autopilot._tcp`. Clients can find every
  console on the subnet without knowing any name or IP, then read its details
  from the advertised TXT record:

  | TXT key | Example | Meaning |
  |---|---|---|
  | `version` | `1.7.5` | sys-autopilot version |
  | `path` | `/mcp` | MCP endpoint path |
  | `auth` | `oauth` / `token` / `none` | Configured auth scheme |
  | `model` | `oled` | Console model (`v1`/`v2`/`lite`/`oled`) |
  | `firmware` | `19.0.1` | Horizon OS version |
  | `atmosphere` | `1.7.1` | Atmosphère/Exosphère version (when available) |

Browse from any machine on the same network:

```sh
# Recommended cross-platform discovery (UDP broadcast port 4151 + /24 TCP 4150 fallback):
python scripts/discover.py --json

# Convenience mDNS wrapper (auto-detects dns-sd or avahi):
scripts/discover.sh

# …or use the platform tools directly:
dns-sd -B _sys-autopilot._tcp           # macOS / Windows (Bonjour)
avahi-browse -r _sys-autopilot._tcp     # Linux (avahi-utils)
```

In addition to mDNS, the sysmodule responds to UDP broadcast probes containing
`SYS_AUTOPILOT_DISCOVER` on port `4151` with a JSON packet carrying `host`,
`ip`, `port`, and `version` (used by `scripts/discover.py`).

The serial-based default keeps multiple consoles from colliding; set an
explicit `hostname` in `config.ini` if you'd prefer a friendly name.

> mDNS is **link-local**: it works within a single subnet but does not cross
> routers/VLANs/VPNs. For cross-subnet access, give the console a DHCP
> reservation and a name on your router/DNS instead.

## MCP (Model Context Protocol)

The sysmodule speaks MCP natively at `POST /mcp` (stateless Streamable HTTP
transport, JSON-RPC 2.0). Point any MCP client directly at the console:

```jsonc
// .mcp.json (Claude Code), or equivalent in Cursor/VS Code/etc.
{
  "mcpServers": {
    "switch": {
      "type": "http",
      "url": "http://switch-5322.local:4150/mcp",
      "headers": {
        "Authorization": "Bearer <token from config.ini>"
      }
    }
  }
}
```

Omit `headers` when auth is not configured. Replace
`switch-5322.local` with your console's `<hostname>.local` (or its IP
if mDNS isn't available on your network).

### OAuth browser login (no manual headers)

When `username` and `password` are set in `config.ini`, sys-autopilot also
acts as a minimal OAuth 2.1 authorization server. MCP clients that support
the spec's auth flow (Claude Code, etc.) need **zero manual configuration**:
add the server URL, and on the first 401 the client discovers the OAuth
metadata, opens your browser at a login page served by the Switch, and after
you sign in with the config.ini credentials it receives a bearer token
automatically.

```sh
claude mcp add --transport http switch http://switch-5322.local:4150/mcp
# first use triggers the browser login
```

Details:

- Issued tokens are **non-expiring** and stored one-per-line in
  `sdmc:/config/sys-autopilot/tokens.txt` (with an `# issued <date>` comment).
  Revoke a token by deleting its line — the file is re-read when it changes.
- Implements RFC 9728 protected-resource metadata, RFC 8414 AS metadata,
  RFC 7591 dynamic client registration, and the authorization-code grant
  with PKCE S256 (required).
- The static `token =` and HTTP Basic options still work for clients without
  OAuth support.
- Note: it's OAuth over plain HTTP on your LAN — the flow is for
  *convenience*, not transport security. A few clients hard-require HTTPS
  for OAuth; for those, fall back to a static token header.

### Tools

| Tool | Description |
|---|---|
| `screenshot` | Returns the current screen as an **image content block** — the agent sees it directly |
| `tap_buttons` | Press + release buttons (`buttons: ["A"]`, optional `durationMs`) |
| `tap_sequence` | Up to 32 taps in one call (menu navigation without round-trips) |
| `hold_buttons` / `release_buttons` | Persistent button state |
| `set_stick` | Analog stick (`side`, `x`/`y` in -1..1, optional `durationMs`) |
| `touch_screen` | Tap or swipe touchscreen in 1280x720 (`x`, `y`, optional `x2`/`y2`, `durationMs`) |
| `clear_input` | Release everything, recenter sticks |
| `controller_handshake` | Press L+R for 300ms to pair the virtual Pro Controller as Player 1 (optional `screenshot`, `screenshotDelayMs`) |
| `controller_attach` | Explicitly attach the virtual HDLS Pro Controller |
| `controller_detach` | Detach the virtual HDLS Pro Controller and release its work buffer (use before opening the system Controllers applet) |
| `status` | Server version, firmware, controller state, uptime, battery % / charging |
| `list_directory` | JSON listing of an SD card directory |
| `read_file` | Read text files (32 KB pages, negative `offset` = tail) — ideal for logs |
| `upload_file` | Write a file (base64 `content`, **streamed to SD — no size cap**) |
| `delete_file` | Delete a file / empty directory |
| `hash_file` | SHA-256 a file (streamed, any size); optional `expected` returns `matched` — verify an upload in one call |
| `create_token` / `revoke_token` | Issue or revoke Bearer API tokens |
| `sleep` / `restart` / `power_off` | Put console to sleep, reboot into CFW, or power off |
| `list_installed_titles` | List installed titles on SD/NAND/gamecard with pagination |
| `get_dns` / `set_dns` | Read or configure custom DNS servers (e.g., 90DNS) |
| `get_theme` / `set_theme` | Read / set the system UI theme (`light` or `dark`; the visible change applies after the HOME menu reloads — sleep/wake or reboot) |
| `get_nickname` / `set_nickname` | Read / set the console's device nickname |
| `get_brightness` / `set_brightness` | Read / set screen brightness (`0.0`–`1.0`) |
| `get_volume` / `set_volume` | Read / set master volume (`0.0`–`1.0`) |
| `get_auto_time` / `set_auto_time` | Read / toggle internet clock sync |
| `get_datetime` / `set_datetime` | Read local date/time/timezone or set the system clock |
| `airplane_mode` | Enable airplane mode (disable wireless). **One-way: cuts the server off; cannot be undone remotely** |
| `get_running_process` | Status of foreground title: running state, PID, Title ID |
| `launch_title` | Launch installed application or title (`title_id: "0100..."`) via `pm:shell` |
| `launch_nro` | Launch homebrew NRO executable (`path: "/switch/app.nro"`) |
| `terminate_process` | Gracefully terminate foreground title and wait for memory pool release |
| `get_telemetry` | Real-time hardware telemetry: CPU/GPU/EMC clocks, SoC/PCB/battery temps, fan %, battery %, SD card free/total bytes, foreground process |
| `get_last_crash_report` | Fetch and inspect the latest fatal crash report from Atmosphère (up to 12 KB) |
| `get_memory_layout` | Active process memory map: PID, Title ID, 32-byte Build ID, module count, RTLD, Main NSO, Heap, and Alias bases & sizes |
| `query_memory` | Query virtual memory mapping, size, and permissions (`readable`, `writable`, `executable`) at any virtual address |
| `peek_memory` | Read raw memory bytes from active application (full hex string and u32/u64 decoded, up to 1024 bytes) |
| `poke_memory` | Write raw bytes (hex string or typed `u8`/`u16`/`u32`/`u64` integer) to writable active application RAM |
| `pointer_peek` | Resolve a multi-level pointer chain (`base` + `offsets[]`) and read bytes at the final address |
| `pointer_poke` | Resolve a multi-level pointer chain (`base` + `offsets[]`) and write hex bytes or typed integer at the final address |
| `search_memory` | Search `heap`, `main`, or `alias` for a hex pattern or typed integer value (up to 64 matches) |

Button names: `A B X Y L R ZL ZR PLUS MINUS UP DOWN LEFT RIGHT LSTICK RSTICK
HOME CAPTURE` (aliases: `START`, `SELECT`, `DUP/DDOWN/DLEFT/DRIGHT`).

`upload_file` note: content is streamed through a JSON scanner and
base64-decoded straight to disk, so the file size is bounded by the SD card,
not RAM. But MCP tool arguments are generated token-by-token by the model, so
multi-megabyte uploads are context-expensive — deploy `.nro` builds with
`curl -T` against the raw HTTP API instead.

## REST API

All endpoints return JSON unless noted. POST endpoints take JSON request
bodies. When auth is configured, send `Authorization: Bearer <token>` (or
Basic) with every request.

The `<ip>` in the examples below can be replaced with the console's
mDNS name (e.g. `switch-5322.local`) — see
[Network discovery](#network-discovery-mdns--bonjour).

### Screenshots & Video Streaming

```
GET /screenshot[?stack=screenshot|default|lcd|recording|lastframe]
GET /stream[?fps=1..30]
```

`GET /screenshot` returns the current screen as `image/jpeg` (1280x720).

`GET /stream` provides a continuous multipart/x-mixed-replace MJPEG video stream suitable for embedding in web browsers (`<img src="http://<ip>:4150/stream">`) or reading from video tools (e.g. OpenCV `VideoCapture`, ffmpeg, VLC).

```sh
# Fetch a single snapshot
curl -o screen.jpg http://<switch-ip>:4150/screenshot

# Stream live at 10 FPS (default: 10 FPS, range 1-30)
curl http://<switch-ip>:4150/stream?fps=10
```

### Controller input

A virtual Pro Controller is attached automatically on the first input request
(it becomes player 1 when no physical controllers are connected).

**Self-Healing Resilience**: When Horizon OS switches focus between the HOME menu and launched applications, virtual HDLS device handles are invalidated (`0x1c24ca`). `sys-autopilot-plus` automatically detects invalid handles, re-acquires a valid virtual controller within milliseconds, and transparently retries the requested action without dropping input.

```
POST /input/tap      {"buttons":["A","B"],"durationMs":200}
POST /input/hold     {"buttons":["ZL"]}
POST /input/release  {"buttons":["ZL"]}
POST /input/stick    {"side":"left","x":1.0,"y":0.0,"durationMs":500}
POST /input/touch    {"x":640,"y":360,"durationMs":200}  (add x2/y2 for swipe)
POST /input/clear    (empty body)
POST /controller/attach | /controller/detach
POST /controller/handshake (or /controller/pair - pulses L+R for 300ms to pair Player 1 in games)
```

`x`/`y` are floats in `[-1.0, 1.0]`. With `durationMs`, `/input/stick`
recenters afterwards. Durations are capped at 10s.

```sh
curl -X POST http://<ip>:4150/input/tap \
     -H 'Content-Type: application/json' \
     -d '{"buttons":["RIGHT"]}'
```

### Files

All paths are rooted at the SD card (`sdmc:`); `..` traversal is rejected.

```
GET    /files?path=/switch/myapp/log.txt          download / read a file
GET    /files?path=/switch/myapp/log.txt&offset=-4096   tail: last 4 KB
GET    /files?path=/switch/myapp/log.txt&offset=0&length=4096   read a byte slice
GET    /files/hash?path=/switch/myapp.nro          SHA-256 digest (JSON)
GET    /files?path=/switch/                       directory listing (JSON)
PUT    /files?path=/switch/myapp.nro              upload (raw body, atomic via .tmp, returns 201)
DELETE /files?path=/switch/myapp.nro              delete file / empty dir
```

```sh
# Deploy a build
curl -T myapp.nro "http://<ip>:4150/files?path=/switch/myapp.nro"
# Verify it landed intact (compare against `shasum -a 256 myapp.nro`)
curl "http://<ip>:4150/files/hash?path=/switch/myapp.nro"
# Tail a log
curl "http://<ip>:4150/files?path=/switch/myapp/debug.log&offset=-2048"
```

### Install a title

Stream an **NSP** or **XCI** straight to the console and install it (NCM content
storage + application record) — no SD-card staging, nothing to clean up
afterwards. The title appears on the HOME menu when done. The container format
is auto-detected from the stream, so the same endpoint handles both.

```
POST|PUT /install[?storage=sd|nand]    install a streamed NSP or XCI (default: sd)
```

```sh
# -g disables curl globbing so the [titleId] brackets in the name are literal.
curl -g -T "Game [0100...000][v0].nsp" "http://<ip>:4150/install"
# -> {"ok":true,"titleId":"0100...000","version":0,"message":"installed ..."}

# XCI works the same way (the NCAs in its "secure" partition are installed):
curl -g -T "Game [0100...000][v0].xci" "http://<ip>:4150/install"

# install to internal storage instead of the SD card:
curl -g -T game.nsp "http://<ip>:4150/install?storage=nand"
```

The file is streamed (its size comes from `Content-Length`, which `curl -T`
sends), so multi-GB titles install without buffering to disk. For NSP, each
NCA's SHA-256 is verified against its content id as it is written; a failed
install rolls back the content it wrote. (XCI gamecard NCAs are not guaranteed
to hash to their filename id, so that per-NCA check is skipped for XCI; the
meta NCA is still verified.) Both trimmed and full XCI layouts are supported.

> Uncompressed containers only — decompress **NSZ** on the host first (see
> Compressed NSZ below). Installing commercial titles still requires a valid
> ticket and, for some games, a linked account — that is the title's own DRM,
> independent of the installer.

#### Compressed NSZ

The console only understands plain NSP (uncompressed NCAs); decompressing an
**NSZ** on-device would force a multi-MB zstd window to live permanently in the
sysmodule, so the decompression is done on the host instead. The included
`install-nsz` script reads an `.nsz`, decompresses + re-encrypts each `.ncz`
into a plain NCA on the fly, and streams a reconstructed NSP straight to
`/install` (nothing is buffered to disk; the console still verifies every NCA
hash as it lands):

```sh
# one-time: install the host dependencies
pnpm install

node scripts/install-nsz.mjs "Game [0100...000][v0].nsz" http://<ip>:4150 --netrc
# -> HTTP 200: {"ok":true,"titleId":"0100...000","version":0,"message":"installed ..."}

# options: --storage nand   --user <u> --pass <p>   --dry-run (verify locally, no upload)
```

`--netrc` reads HTTP Basic credentials from `~/.netrc` for the console's host.
Use `--dry-run` to decompress and validate the reconstructed NSP size locally
without touching a console.

### List installed titles

List the applications installed on the console (base titles only — not updates
or DLC), across the SD card, internal storage, and an inserted gamecard.

```
GET /titles                       every installed title
GET /titles?offset=100&limit=50   a window: 50 titles from index 100
```

```json
{"titles":[
  {"titleId":"0100000000010000","version":0,"storage":"sd","name":"Some Game"},
  {"titleId":"0100000000020000","version":0,"storage":"nand","name":"Another Game"}
],"total":2,"offset":0}
```

With no parameters the response contains every installed title (there is no
fixed cap). `offset` (default 0) and `limit` (default: no limit) are optional,
non-negative integers for fetching a window; `total` is always the full number
of installed titles, so a client can page until `offset + titles.length >=
total`. An `offset` past the end returns an empty `titles` array; a malformed
value returns 400. Order is stable between calls (SD card, then internal
storage, then gamecard) as long as nothing is installed or removed meanwhile.

`name` is the title's display name (from its control data, cut to 79 bytes on a
character boundary so it is always valid UTF-8); it may be empty if the control
data isn't available. `storage` is `sd`, `nand`, or `gamecard`.

Also exposed as the `list_installed_titles` MCP tool, which is paged to keep
model context small: it returns up to `limit` titles (default 256, max 1000)
starting at `offset`, and when more remain it ends with a line such as
`(showing 1-256 of 812 installed titles; call again with offset=256 for more)`.

### Network DNS

Read or change the DNS servers for the active network connection. Useful for
pointing the console at a custom/black-hole DNS (e.g. 90DNS) while keeping it on
the LAN.

```
GET  /network/dns                                  read current DNS config
POST /network/dns                                  set DNS
```

```sh
curl --netrc "http://<ip>:4150/network/dns"
# -> {"automatic":true,"primary":"192.168.1.1","secondary":"0.0.0.0"}

# set manual DNS:
curl --netrc -X POST "http://<ip>:4150/network/dns" \
  -d '{"primary":"207.246.121.77","secondary":"163.172.141.219"}'

# revert to DHCP-provided DNS:
curl --netrc -X POST "http://<ip>:4150/network/dns" -d '{"automatic":true}'
```

Setting DNS rewrites the active connection profile, so the connection may blip
briefly while it re-applies. Also exposed as the `get_dns` / `set_dns` MCP
tools. (Requires the `nifm:a` admin service, which the sysmodule opens at boot.)

### Status

```
GET /status
```

```json
{"version":"1.7.5","firmware":"23.6.0","controllerAttached":false,"uptimeSeconds":4242,"batteryPercent":87,"charging":true}
```

`batteryPercent`/`charging` are included when the battery service is available.

### System settings

```
GET  /settings/theme                      -> {"theme":"light"|"dark"}
POST /settings/theme       {"theme":"dark"}
GET  /settings/nickname                    -> {"nickname":"..."}
POST /settings/nickname    {"nickname":"Living Room"}
GET  /settings/brightness                  -> {"brightness":0.5}   (0.0-1.0)
POST /settings/brightness  {"brightness":0.8}
GET  /settings/volume                      -> {"volume":0.5}       (0.0-1.0)
POST /settings/volume      {"volume":0.3}
POST /settings/airplane    (empty body)    disable wireless (one-way)
GET  /settings/auto-time                   -> {"autoTime":true}
POST /settings/auto-time   {"autoTime":false}
GET  /settings/datetime                    -> {"year":2026,...,"timezone":"America/New_York"}
POST /settings/datetime    {"year":2026,"month":6,"day":19,"hour":14,"minute":30}
```

`POST /settings/datetime` accepts any subset of fields (omitted ones keep their
current value) in local time. To make a manual clock stick, call
`POST /settings/auto-time` with `{"autoTime":false}` separately. `theme` updates
the stored setting immediately but the HOME menu only shows it after it reloads
(sleep/wake or reboot).

### Power control

```
POST /power/sleep     enter sleep mode (response flushes first)
POST /power/restart   reboot console
POST /power/off       power off console
```

```sh
curl -X POST "http://<ip>:4150/settings/theme" \
     -H 'Content-Type: application/json' -d '{"theme":"dark"}'
curl "http://<ip>:4150/settings/brightness"
```

> `POST /settings/airplane` disables all wireless and is **one-way**: the
> server becomes unreachable and wireless must be re-enabled physically on the
> console. There is intentionally no remote re-enable.

### Telemetry

Retrieve live hardware clocks, temperatures, fan speed, battery stats, SD card space, and active foreground process info:

```
GET /telemetry
```

```json
{
  "clocks": {
    "cpuHz": 1020000000,
    "gpuHz": 768000000,
    "emcHz": 1600000000
  },
  "temperatures": {
    "soc": 39,
    "pcb": 34,
    "battery": 32
  },
  "fan": {
    "percent": 35
  },
  "battery": {
    "percent": 100,
    "charging": true,
    "voltageMv": 4208
  },
  "sdCard": {
    "freeBytes": 68719476736,
    "totalBytes": 274877906944
  },
  "process": {
    "running": true,
    "pid": 85,
    "titleId": "0100000000001000"
  }
}
```

### Process Management

Remotely query, launch installed software, launch homebrew NROs, or terminate running titles:

```
GET  /process                 {"running":true,"pid":85,"titleId":"0100000000010000"}
POST /process/launch_title    {"titleId":"0100000000010000"}  (alias: /process/launch)
POST /process/launch_nro      {"path":"/switch/app.nro"[,"args":"..."][,"host_title_id":"0100..."]}  (alias: /process/launch-nro)
POST /process/terminate       (terminates the active foreground process)
```

If `host_title_id` is omitted for `/process/launch_nro`, the module checks
`sdmc:/atmosphere/config/override_config.ini`; if unset (e.g. 4IFIR /
`override_any_app=true`), it selects the first installed base app and holds `R`
across launch to enter `hbmenu` with `hbmenu_nextload.cfg`. Returns clear
`400`/`404`/`409`/`500` JSON errors on failure.

```sh
# Launch an installed title
curl -X POST http://<ip>:4150/process/launch_title \
     -H 'Content-Type: application/json' -d '{"titleId":"0100000000010000"}'

# Launch homebrew NRO via hbmenu forwarder
curl -X POST http://<ip>:4150/process/launch_nro \
     -H 'Content-Type: application/json' -d '{"path":"/switch/mygame/game.nro"}'

# Close foreground title cleanly
curl -X POST http://<ip>:4150/process/terminate
```

### Crash Diagnostics

Inspect the latest fatal crash dump recorded by Atmosphère:

```
GET /diagnostics/crash[?title_id=0100...][&clear=true]
```

```json
{
  "found": true,
  "filename": "report-00000000-0000-0000-0000-000000000000.log",
  "content": "Panic Info:\n  Title ID: 0100000000000023\n  Process: am\n  Result: 0x21640e (2001-0132)\n..."
}
```

If no crash dump is present:
```json
{
  "found": false
}
```

### Direct Memory Access (Layout, Query, Peek & Poke)

Directly inspect and modify active application virtual RAM memory (feature parity with `sys-botbase`). Ideal for automation bots, real-time memory viewing, game state observation, and trainers:

```
GET      /memory/layout                      Active process PID, Title ID, Build ID, module count, RTLD, Main, Heap, Alias bases & sizes
GET|POST /memory/query?address=...[&base=...] Query region mapping, size, and permissions (R/W/X)
POST     /memory/peek                        Read raw memory bytes (up to 4096B; alias: /memory/read)
POST     /memory/poke                        Write raw memory bytes (hex or u8..u64; alias: /memory/write)
POST     /memory/pointer                     Resolve pointer chain (base + offsets[]) with optional read or write
POST     /memory/search                      Search heap/main/alias for hex pattern or typed integer (up to 64 matches)
```

`offset` is accepted as an alias for `address`, and `max_results` as an alias
for `maxResults`. Returns HTTP `409` when no foreground application is running.

Supported `base` references:
- `main`: Relative to Main NSO base address (code/data).
- `heap`: Relative to process Heap base address.
- `alias`: Relative to process Alias region base address.
- `absolute` (default): Absolute 64-bit virtual address.

```sh
# 1. Fetch memory layout of active game
curl http://<ip>:4150/memory/layout
# -> {"ok":true,"running":true,"pid":139,"titleId":"0100152000022000","mainBase":"0x5A99200000",
#     "mainSize":16384,"heapBase":"0x5F9000000","heapSize":8589934592,"aliasBase":"0x4981400000",
#     "aliasSize":68719476736,"buildId":"D33817C0C763D8FAF97D9A6534C19DB231FF7271000000000000000000000000"}

# 2. Query permissions for an address
curl "http://<ip>:4150/memory/query?address=0x3000&base=main"
# -> {"ok":true,"address":"0x3000","regionAddress":"0x5A99203000","regionSize":4096,"type":4,"perm":3,
#     "readable":true,"writable":true,"executable":false}

# 3. Read (peek) memory
curl -X POST http://<ip>:4150/memory/peek \
     -H 'Content-Type: application/json' \
     -d '{"address":"0x0","base":"main","size":16}'
# -> {"ok":true,"address":"0x0","realAddress":"0x5A99200000","size":16,
#     "hex":"20000014f0000000484f4d4542524557","u32":335544352,"u64":"0xF014000020"}

# 4. Write (poke) memory
curl -X POST http://<ip>:4150/memory/poke \
     -H 'Content-Type: application/json' \
     -d '{"address":"0x3000","base":"main","data":"DEADBEEF"}'
# -> {"ok":true,"address":"0x3000","realAddress":"0x5A99203000","written":4}
```

## Dev flavor (.nro)

Reloading a sysmodule requires a reboot, so for fast iteration the same server
core also builds as a regular homebrew application:

```sh
make -C app
nxlink -s app/sys-autopilot-app.nro
```

It reads the same `config.ini`, logs requests to the console, and exits with
the `+` button.

## Project layout

```
source/main.c          sysmodule entry (heap, __appInit service setup)
source/common/         shared server core
  config.c             INI config loader (writes default on first boot)
  http.c               minimal HTTP/1.1 parser + responses + Bearer/Basic auth
  server.c             non-blocking listen/accept loop (HTTP + mDNS + UDP 4151)
  mdns.c               mDNS / DNS-SD responder (<hostname>.local + service)
  netif.c              nifm IPv4 lookup + debounced change detection
  device_info.c        device facts for the DNS-SD TXT record (model/fw/ams)
  routes.c             REST endpoint dispatch, /status
  mcp.c                MCP endpoint: JSON-RPC 2.0 dispatch + tools
  mcp_tools.h          generated tools/list payload (scripts/gen_tools.py)
  oauth.c              OAuth 2.1 metadata, PKCE auth-code flow, tokens.txt
  power.c              PSC sleep/wake hooks + SPSM power actions
  jstream.c            streaming JSON pre-pass (diverts upload content to disk)
  json.c               jsmn wrapper helpers (parse/get/escape)
  base64.c             streaming base64 encoder/decoder
  sha256.c             streaming SHA-256 helper
  buttons.c            button name table (host-testable)
  apiargs.c            shared JSON argument parsing (REST + MCP)
  scratch.c            shared 512 KB scratch buffer (zero redundant BSS)
  log.c                optional SD-card file logger (gated by config.ini)
  screen.c             caps:sc JPEG capture
  input.c              HDLS virtual Pro Controller + touchscreen autopilot
  files.c              SD card file/directory endpoints + helpers
  process.c            pm:dmnt / pm:shell process control & launch_nro
  memory.c             ldr:dmnt + debug SVC memory layout/query/peek/poke/search
  telemetry.c          clkrst/ts/fan/psm/statvfs hardware telemetry
  diagnostics.c        Atmosphère crash report reader
  titles.c             installed title enumeration (NCM + NS)
  network.c            DNS profile read/write (nifm:a)
  settings.c           system settings (theme/nickname/brightness/volume/battery)
  install.c            streamed NSP/XCI installer (PFS0/HFS0 + NCM + meta)
  nx_ext.c             ns/es IPC wrappers libnx doesn't expose (record/ticket)
lib/jsmn/              vendored JSON tokenizer (MIT)
app/                   dev .nro flavor
tests/                 host-side test suite (./tests/run.sh)
scripts/discover.py    cross-platform discovery (UDP 4151 + /24 TCP fallback)
scripts/discover.sh    find consoles on the LAN via DNS-SD (dns-sd/avahi)
sys-autopilot.json     NPDM descriptor (title ID 4200000000004150, services:
                       bsd:u caps:sc hid:dbg set:sys fsp-srv spl: nifm:u
                       lbl audctl psm ncm ns:am2 es ...)
```

## Releases & contributing

CI (GitHub Actions) runs the host test suite on every push/PR and builds the
sysmodule inside the `devkitpro/devkita64` container, uploading the SD card
layout as an artifact.

Releases are managed with [changesets](https://github.com/changesets/changesets):

```sh
pnpm install
pnpm changeset        # record a change + semver intent
```

When changesets land on `main`, the release workflow opens a "Version
Packages" PR; merging it bumps `package.json` (which the Makefiles inject
into the build as `APP_VERSION`), updates `CHANGELOG.md`, and publishes a
GitHub Release with the SD-card zip and dev `.nro` attached.

## Notes & limitations

- Screenshots return `HTTP 503` (JSON with Horizon result code) during scene
  transitions or contexts where `caps:sc` blocks capture.
- The server is single-threaded by design and sends `Connection: close` on each
  response (draining unread request bodies first) so pooled HTTP clients never
  hit `WinError 10054` / `ConnectionResetError`. Input taps with a duration
  block until released, which naturally serializes agent actions. Socket I/O
  is non-blocking under the hood (`poll()`-based with a 10s inactivity timeout),
  so a stalled client cannot wedge the server.
- MCP transport details: stateless (no session IDs), plain JSON responses (no
  SSE), `GET /mcp` returns 405, JSON-RPC batching unsupported (removed in MCP
  2025-06-18 anyway).
- No TLS; treat the API as LAN-trusted.

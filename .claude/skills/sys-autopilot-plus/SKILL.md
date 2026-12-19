---
name: sys-autopilot-plus
description: Remote control, automated testing, telemetry, live memory inspection/patching, crash analysis, and file deployment on a Nintendo Switch running Atmosphère via sys-autopilot-plus (MCP & REST API). Use whenever interacting with a Switch console, testing homebrew (.nro), automating gameplay, reading console logs/crash reports, or inspecting process RAM.
---

# Nintendo Switch Remote Control (`sys-autopilot-plus`)

`sys-autopilot-plus` is a persistent Atmosphère sysmodule (`Title ID: 4200000000004150`) running an HTTP + native MCP server on the Nintendo Switch (default port `4150`). It provides comprehensive remote control: screen capture, MJPEG streaming, self-healing controller and touchscreen input, SD card file I/O, process lifecycle management, direct RAM inspection/modification, hardware telemetry, and crash report analysis.

---

## 1. Discovery & Connection Setup

### Automatic Network Discovery (Never ask the user for the IP first)
If the console IP is unknown or a previously used IP stops responding (e.g. DHCP change), discover it automatically on the LAN:
1. **Cross-platform Python auto-discovery (Recommended — Windows / macOS / Linux, <0.5s)**:
   Uses UDP broadcast (`4151`) with automatic `/24` LAN port `4150` + `/status` fallback:
   ```bash
   python scripts/discover.py --json
   ```
2. **mDNS / Bonjour**:
   - **Default hostname**: `switch-<last 4 of serial>.local` (e.g., `switch-5322.local`) or custom `<hostname>.local` from `sdmc:/config/sys-autopilot/config.ini`.
   - **Service discovery**:
     ```bash
     ./scripts/discover.sh                    # Bash (macOS / Linux)
     dns-sd -B _sys-autopilot._tcp            # macOS / Windows (Bonjour)
     avahi-browse -r _sys-autopilot._tcp      # Linux (avahi)
     ```

### MCP Server Connection
`sys-autopilot-plus` exposes a native stateless Streamable HTTP MCP endpoint at `POST /mcp` (JSON-RPC 2.0):
```bash
claude mcp add --transport http switch http://<switch-host-or-ip>:4150/mcp
```

Or in `.mcp.json` (Claude Code, Cursor, Windsurf, Cline):
```json
{
  "mcpServers": {
    "switch": {
      "type": "http",
      "url": "http://<switch-host-or-ip>:4150/mcp",
      "headers": {
        "Authorization": "Bearer <token>"
      }
    }
  }
}
```
*(Omit `headers` if authentication is disabled in `sdmc:/config/sys-autopilot/config.ini`.)*

---

## 2. Capabilities: MCP Tools & REST Endpoints

> [!IMPORTANT]
> - Prefer **MCP tools** for interactive observation, controller input, process control, telemetry, and memory access.
> - Prefer **`curl` against the REST API** when uploading or downloading binary files (`.nro`, `.nsp`, `.zip`, assets) so binary payloads do not exhaust the LLM context window.

### Vision & Streaming
- **MCP `screenshot`** / **`GET /screenshot[?stack=screenshot|default|lcd|recording|lastframe]`**: Captures the current screen as a 1280×720 JPEG via `caps:sc`. Over MCP, the image is returned directly into your visual context. Returns HTTP `503` (JSON with Horizon `rc`) during scene transitions or when no capturable layer is active.
- **`GET /stream[?fps=1..30&stack=...]`**: Live MJPEG video stream (`multipart/x-mixed-replace`) for browser viewing (`<img src="http://<ip>:4150/stream">`) or external vision pipelines (OpenCV, ffmpeg).

### Controller & Touchscreen Input
- **MCP `tap_buttons`** (and `tap_sequence`, `hold_buttons`, `release_buttons`) / **`POST /input/tap`** (`/input/hold`, `/input/release`):
  ```bash
  curl -X POST http://<host>:4150/input/tap \
       -H 'Content-Type: application/json' \
       -d '{"buttons":["A"]}'
  ```
- **MCP `set_stick`** / **`POST /input/stick`**: Analog stick manipulation (`side: "left"|"right"`, `x`/`y` in `[-1.0, 1.0]`, optional `durationMs`).
- **MCP `touch_screen`** / **`POST /input/touch`**: Touchscreen simulation in 1280×720 coordinates. Supports single taps (`x`, `y`) and interpolated drag/swipe gestures (`x2`, `y2`, `durationMs`).
- **MCP `clear_input`** / **`POST /input/clear`**: Release all held buttons and center sticks.
- **MCP `controller_handshake`** / **`POST /controller/handshake`** (alias `/controller/pair`): Press L+R for 300ms to pair the virtual Pro Controller as Player 1 on controller-connect prompts (supports optional `screenshot` and `screenshotDelayMs`).
- **MCP `controller_attach` / `controller_detach`** / **`POST /controller/attach` | `/controller/detach`**: Explicitly attach or detach the virtual HDLS Pro Controller and release its work buffer (call `controller_detach` before opening the system Controllers applet to avoid `2162-0002`).
- **Self-Healing Virtual Controller**: The virtual HDLS controller automatically recovers from Horizon OS handle invalidation (`0x1c24ca`) when launching or switching titles. You do not need to re-initialize input after changing apps.

### Process Lifecycle Management (`/process/*`)
- **MCP `get_running_process`** / **`GET /process`**: Status of foreground title: running state, PID, Title ID.
- **MCP `launch_title`** / **`POST /process/launch_title`** (alias `/process/launch`): Launch an installed Switch game or application by 16-hex Title ID (via `pm:shell`).
- **MCP `launch_nro`** / **`POST /process/launch_nro`** (alias `/process/launch-nro`): Directly launch a homebrew `.nro` binary on the SD card (`{"path": "/switch/myapp/app.nro"}`, optional `args` and `host_title_id`). Checks `sdmc:/atmosphere/config/override_config.ini`; if unset (e.g. 4IFIR / `override_any_app=true`), automatically selects the first installed base app and holds `R` across launch to enter `hbmenu` with `hbmenu_nextload.cfg`. Returns `400`/`404`/`409`/`500` JSON errors on failure.
- **MCP `terminate_process`** / **`POST /process/terminate`**: Gracefully terminate the running game or application and wait for memory pool release.

### Direct Process Memory Access (`/memory/*`)
Real-time virtual RAM inspection, pointer-chain resolution, pattern search, and modification via `ldr:dmnt` and kernel debug syscalls (`svcReadDebugProcessMemory`, `svcWriteDebugProcessMemory`, `svcQueryDebugProcessMemory`) with single-attach lazy lifecycle and zero handle leakage. Returns HTTP `409` when no foreground app is running.
- **MCP `get_memory_layout`** / **`GET /memory/layout`**: Retrieve active process PID, Title ID, 32-byte Build ID, module count, `rtld`, `main` (NSO executable), `heap`, and `alias` bases & sizes. **Always call this first** before relative memory operations.
- **MCP `query_memory`** / **`GET|POST /memory/query?address=...&base=...`**: Query page mapping, size, memory type, and real permissions (`readable`, `writable`, `executable`) at any virtual address via `svcQueryDebugProcessMemory`. **Use before `poke_memory`** to confirm write permissions.
- **MCP `peek_memory`** / **`POST /memory/peek`** (alias `/memory/read`): Read bytes from process memory (up to 4096 bytes via REST, 1024 bytes via MCP). Returns full hex dump, `u32`, and `u64` values. Supports relative offsets (`main`, `heap`, `alias`) and absolute addresses.
- **MCP `poke_memory`** / **`POST /memory/poke`** (alias `/memory/write`): Write bytes to process memory. Accepts even-length hex data string or typed integer values (`u8`, `u16`, `u32`, `u64`). Supports relative offsets (`main`, `heap`, `alias`) and absolute addresses.
- **MCP `pointer_peek` / `pointer_poke`** / **`POST /memory/pointer`**: Resolve multi-level pointer chains (`[base + off0] -> + off1 -> ...`, up to 16 hops) and read or write at the resolved address.
- **MCP `search_memory`** / **`POST /memory/search`**: Scan readable pages of `heap`, `main`, or `alias` for a hex pattern (1..64 bytes) or typed integer value (returns up to 64 matching addresses).

### Telemetry, Status & Crash Diagnostics
- **MCP `get_telemetry`** / **`GET /telemetry`**: Live CPU, GPU, and EMC clock speeds, SoC/PCB/battery temperatures (C), cooling fan speed (%), battery percentage/charging/voltage, SD card free/total bytes, and active foreground PID / Title ID.
- **MCP `get_last_crash_report`** / **`GET /diagnostics/crash[?title_id=...&clear=true]`**: Automatically locates (by mtime) and reads the latest Atmosphère crash report (up to 12 KB) from `sdmc:/atmosphere/crash_reports/`.
- **MCP `status`** / **`GET /status`**: Basic server health, version, Horizon firmware version, controller attach state, battery %, and uptime.

### SD Card File System (`sdmc:/`) & Title Install
- **Deploy / Upload Binary (Use `curl -T`)**: Stream files directly to the SD card (atomic via `.tmp` staging; returns HTTP `201` with written byte count and path):
  ```bash
  curl -T myapp.nro "http://<host>:4150/files?path=/switch/myapp/myapp.nro"
  ```
- **Verify File Hash (MCP `hash_file` / `GET /files/hash`)**: Compare against local SHA-256 digest:
  ```bash
  curl "http://<host>:4150/files/hash?path=/switch/myapp/myapp.nro"
  ```
- **Read / Tail Logs (MCP `read_file` / `GET /files`)**: Use negative `offset` (and optional `length`) to tail logs without loading megabytes into context:
  ```bash
  curl "http://<host>:4150/files?path=/switch/myapp/debug.log&offset=-4096"
  ```
- **Directory & File Management**: MCP `list_directory` / `upload_file` (small text only) / `delete_file` (`DELETE /files?path=...`).
- **Streamed Title Install**: `POST|PUT /install[?storage=sd|nand]` (stream NSP/XCI via `curl -g -T`; host NSZ via `node scripts/install-nsz.mjs`).

### System, Network, Titles, Power & Auth
- **Installed Titles**: MCP `list_installed_titles` / `GET /titles[?offset=...&limit=...]`.
- **DNS**: MCP `get_dns`, `set_dns` / `GET|POST /network/dns` (e.g. 90DNS or DHCP automatic).
- **Settings**: MCP `get_theme`/`set_theme`, `get_nickname`/`set_nickname`, `get_brightness`/`set_brightness`, `get_volume`/`set_volume`, `get_auto_time`/`set_auto_time`, `get_datetime`/`set_datetime`, `airplane_mode` (**one-way!**) / `GET|POST /settings/*`. (For manual clocks, call `set_auto_time` with `false` separately.)
- **Power**: MCP `sleep`, `restart`, `power_off` / `POST /power/sleep|restart|off` (response flushes before execution).
- **Tokens / OAuth**: MCP `create_token`, `revoke_token`; REST OAuth endpoints `/.well-known/*` and `/oauth/*`.

---

## 3. Standard Agent Workflows

### Workflow A: Homebrew Build → Deploy → Test → Debug Loop
1. **Build**: Compile the `.nro` binary on the development host (`make`).
2. **Terminate Old Instance**: If the application is running, call `terminate_process` so the executable file on the SD card is not locked by the OS.
3. **Deploy via REST**: Upload the binary using `curl -T <file>.nro "http://<host>:4150/files?path=/switch/<app>/<file>.nro"`. Verify the returned written byte count.
4. **Launch**: Call `launch_nro` with the SD path (`{"path": "/switch/<app>/<file>.nro"}`).
5. **Observe & Verify**:
   - Call `get_telemetry` or `get_running_process` to confirm the active PID is running.
   - Call `screenshot` to visually inspect the rendered UI (handle `503` during loading/transitions by retrying after a short pause).
   - Tail application logs via `read_file` or `curl ".../files?path=...&offset=-4096"`.
6. **Crash Analysis**: If the application disappears or an Atmosphère error screen appears, immediately call `get_last_crash_report` to inspect the call stack, faulting instruction offset, and registers.

### Workflow B: Live Memory Inspection & Game State Modding
1. Confirm the target game/application is active in the foreground via `get_telemetry` or `get_running_process`.
2. Call `get_memory_layout` to retrieve the `main` NSO base address, `heap` base address, and Build ID.
3. Call `query_memory` on the target address (e.g. `{"address": "0x3000", "base": "main"}`) to confirm `readable: true` (for peek) or `writable: true` (for poke).
4. Use `peek_memory` and `poke_memory` using relative offsets (`main` or `heap`) so address references remain stable across ASLR boots.

### Workflow C: Autonomous UI & Gameplay Automation
1. **Observe First**: Call `screenshot` before sending inputs to inspect the current state.
2. **Act**: Send precise button taps (`tap_buttons`), timed stick inputs (`set_stick`), or screen swipes (`touch_screen`).
3. **Verify**: Wait for animations to settle, then take a follow-up `screenshot` to verify the state transition succeeded before issuing the next action.

---

## 4. Best Practices & Troubleshooting

- **Never upload binaries via MCP JSON**: Large base64 strings in MCP JSON-RPC waste tokens and cause context compaction. Always deploy `.nro`, `.nsp`, or large assets via `curl -T http://<host>:4150/files?path=...`.
- **Avoid reading full logs**: When reading application or system logs, always pass a negative offset (e.g., `offset=-4096`) to inspect recent lines.
- **Sleep Mode Connection Drops**: In Horizon OS, Sleep Mode shuts down Wi-Fi. If connection times out, ask the user to wake the console and disable Auto-Sleep in System Settings.
- **Lazy Service Architecture**: `sys-autopilot-plus` holds zero background sessions to Horizon OS system services (`time`, `lbl`, `audctl`, `psm`, `setsys`), preventing session exhaustion when running alongside Sphaira, uLaunch, or Tesla overlays.
- **HTTP `Connection: close`**: The single-threaded server intentionally sends `Connection: close` on every response (after draining unread request bodies) so pooled clients do not hit `WinError 10054` / `ConnectionResetError`.
- **Sysmodule Diagnostics**: If troubleshooting the sysmodule itself, set `log = true` in `sdmc:/config/sys-autopilot/config.ini`, reboot, and inspect `sdmc:/config/sys-autopilot/log.txt`.

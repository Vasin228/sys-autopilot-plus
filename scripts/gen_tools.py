#!/usr/bin/env python3
"""Generates source/common/mcp_tools.h (the MCP tools/list payload)."""
import json
import os

BTN_DESC = ("Button names: A, B, X, Y, L, R, ZL, ZR, PLUS, MINUS, UP, DOWN, LEFT, "
            "RIGHT, LSTICK, RSTICK, HOME, CAPTURE.")

def buttons_prop():
    return {"type": "array", "items": {"type": "string"},
            "description": "Buttons to act on. " + BTN_DESC}

path_prop = {"type": "string",
             "description": "Absolute path on the SD card, e.g. /switch/myapp/log.txt"}

def screenshot_props():
    return {
        "screenshot": {"type": "boolean",
                       "description": ("If true, the result also includes a screenshot taken "
                                       "after the input, saving a separate screenshot call.")},
        "screenshotDelayMs": {"type": "integer",
                              "description": "Delay before that screenshot in ms (lets the UI settle). Default 250."},
    }

tools = [
    {
        "name": "screenshot",
        "description": ("Capture the current Switch screen as a JPEG image (1280x720). "
                        "Returns the image directly so you can see what is on screen."),
        "inputSchema": {"type": "object", "properties": {
            "stack": {"type": "string",
                      "enum": ["screenshot", "default", "lcd", "recording", "lastframe"],
                      "description": "Layer stack to capture. Default: screenshot (what the Capture button sees)."}
        }},
    },
    {
        "name": "tap_buttons",
        "description": ("Press and release controller buttons (synchronous). "
                        "A virtual Pro Controller is attached automatically. " + BTN_DESC),
        "inputSchema": {"type": "object", "properties": {
            "buttons": buttons_prop(),
            "durationMs": {"type": "integer",
                           "description": "How long to hold before releasing, in ms. Default 200, max 10000."},
            **screenshot_props(),
        }, "required": ["buttons"]},
    },
    {
        "name": "tap_sequence",
        "description": ("Perform a sequence of button taps in one call, e.g. to navigate menus. "
                        "Each step presses its buttons, holds, releases, then waits before the next step. "
                        + BTN_DESC),
        "inputSchema": {"type": "object", "properties": {
            "taps": {"type": "array", "maxItems": 32,
                     "description": "Sequence of taps (max 32).",
                     "items": {"type": "object", "properties": {
                         "buttons": buttons_prop(),
                         "durationMs": {"type": "integer", "description": "Hold time in ms. Default 200."},
                         "delayAfterMs": {"type": "integer", "description": "Pause after release in ms. Default 150."},
                     }, "required": ["buttons"]}},
            **screenshot_props(),
        }, "required": ["taps"]},
    },
    {
        "name": "hold_buttons",
        "description": "Press buttons and keep them held until release_buttons or clear_input. " + BTN_DESC,
        "inputSchema": {"type": "object",
                        "properties": {"buttons": buttons_prop(), **screenshot_props()},
                        "required": ["buttons"]},
    },
    {
        "name": "release_buttons",
        "description": "Release previously held buttons.",
        "inputSchema": {"type": "object",
                        "properties": {"buttons": buttons_prop(), **screenshot_props()},
                        "required": ["buttons"]},
    },
    {
        "name": "set_stick",
        "description": ("Set an analog stick position. x/y range -1.0..1.0 (y=1.0 is up). "
                        "With durationMs the stick recenters afterwards; without it the "
                        "position persists until changed or clear_input."),
        "inputSchema": {"type": "object", "properties": {
            "side": {"type": "string", "enum": ["left", "right"]},
            "x": {"type": "number"},
            "y": {"type": "number"},
            "durationMs": {"type": "integer", "description": "Hold time before recentering. Max 10000."},
            **screenshot_props(),
        }, "required": ["side"]},
    },
    {
        "name": "touch_screen",
        "description": ("Tap or swipe the Switch touchscreen in 1280x720 coordinates. "
                        "Provide x (0..1279) and y (0..719) for a tap; optionally add x2, y2 "
                        "to perform a smooth swipe between (x,y) and (x2,y2)."),
        "inputSchema": {"type": "object", "properties": {
            "x": {"type": "integer", "description": "Start X coordinate (0..1279)."},
            "y": {"type": "integer", "description": "Start Y coordinate (0..719)."},
            "x2": {"type": "integer", "description": "Optional end X coordinate for swipe (0..1279)."},
            "y2": {"type": "integer", "description": "Optional end Y coordinate for swipe (0..719)."},
            "durationMs": {"type": "integer", "description": "Touch/swipe duration in ms. Default 200, max 10000."},
            **screenshot_props(),
        }, "required": ["x", "y"]},
    },
    {
        "name": "clear_input",
        "description": "Release all held buttons and recenter both sticks.",
        "inputSchema": {"type": "object", "properties": {**screenshot_props()}},
    },
    {
        "name": "status",
        "description": ("Get server status: version, console firmware, virtual controller state, "
                        "uptime, and battery percentage / charging state."),
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "list_directory",
        "description": "List a directory on the SD card. Returns JSON with name/type/size/mtime per entry.",
        "inputSchema": {"type": "object", "properties": {"path": path_prop},
                        "required": ["path"]},
    },
    {
        "name": "read_file",
        "description": ("Read a text file from the SD card (logs, configs). Returns up to 32 KB per call; "
                        "use offset/length to page through larger files. A negative offset reads from "
                        "the end of the file (tail)."),
        "inputSchema": {"type": "object", "properties": {
            "path": path_prop,
            "offset": {"type": "integer", "description": "Byte offset; negative = from end of file."},
            "length": {"type": "integer", "description": "Max bytes to read (capped at 32768)."},
        }, "required": ["path"]},
    },
    {
        "name": "upload_file",
        "description": ("Write a file to the SD card. content is base64-encoded and is streamed to disk, "
                        "so size is limited only by SD space - but large binaries are cheaper to deploy "
                        "via the raw HTTP API (curl -T file 'http://<ip>:<port>/files?path=...')."),
        "inputSchema": {"type": "object", "properties": {
            "path": path_prop,
            "content": {"type": "string", "description": "Base64-encoded file content."},
        }, "required": ["path", "content"]},
    },
    {
        "name": "delete_file",
        "description": "Delete a file or empty directory on the SD card.",
        "inputSchema": {"type": "object", "properties": {"path": path_prop},
                        "required": ["path"]},
    },
    {
        "name": "hash_file",
        "description": ("Compute the SHA-256 of a file on the SD card. The file is hashed in "
                        "a streaming fashion (constant memory, any size), and only the 64-char "
                        "hex digest is returned - not the file contents. Use this to verify an "
                        "upload landed intact: pass the SHA-256 you expected as 'expected' and "
                        "the result reports matched:true/false. Returns JSON: "
                        "{algorithm, hash, size[, matched]}."),
        "inputSchema": {"type": "object", "properties": {
            "path": path_prop,
            "expected": {"type": "string",
                         "description": ("Optional expected SHA-256 hex digest. When provided, the "
                                         "result includes a 'matched' boolean (case-insensitive "
                                         "comparison).")},
        }, "required": ["path"]},
    },
    {
        "name": "create_token",
        "description": ("Create a new bearer token for the raw HTTP API (returned as text). "
                        "Useful when a tool call is impractical, e.g. uploading large files "
                        "with curl: pass it as an 'Authorization: Bearer <token>' header. "
                        "The token is a long-lived credential for this console - do not "
                        "store it outside the current task. Revoke by deleting its line "
                        "from config/sys-autopilot/tokens.txt."),
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "revoke_token",
        "description": ("Revoke a bearer token previously issued via create_token or the "
                        "OAuth login flow (removes it from tokens.txt). Use this to clean "
                        "up tokens you created once they are no longer needed. Careful: "
                        "revoking the token your own MCP connection uses will lock you out."),
        "inputSchema": {"type": "object", "properties": {
            "token": {"type": "string", "description": "The token to revoke."},
        }, "required": ["token"]},
    },
    {
        "name": "sleep",
        "description": ("Put the console into sleep mode. WARNING: the server becomes "
                        "unreachable immediately and CANNOT be woken remotely - a human must "
                        "physically press a button on the console or a paired controller to "
                        "wake it. Only use when explicitly asked to."),
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "restart",
        "description": ("Reboot the console. WARNING: the server goes down immediately, and "
                        "whether it returns without human help depends on the bootloader: "
                        "setups that boot into a menu (e.g. Hekate without autoboot) require "
                        "someone to manually re-launch the firmware. In-memory state (held "
                        "buttons, virtual controller) is lost. Only use when explicitly "
                        "asked to."),
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "power_off",
        "description": ("Fully power off the console. WARNING: the server becomes permanently "
                        "unreachable - a human must physically press the power button to turn "
                        "the console back on. Only use when explicitly asked to."),
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "get_theme",
        "description": "Get the system UI theme. Returns \"light\" or \"dark\".",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "set_theme",
        "description": ("Set the system UI theme (light or dark mode). NOTE: this updates the "
                        "stored setting immediately, but the HOME menu only re-reads it when it "
                        "reloads - so the visible change takes effect after sleep/wake or a "
                        "reboot, not instantly."),
        "inputSchema": {"type": "object", "properties": {
            "theme": {"type": "string", "enum": ["light", "dark"]},
        }, "required": ["theme"]},
    },
    {
        "name": "get_nickname",
        "description": "Get the console's device nickname (the name shown on the network and in settings).",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "set_nickname",
        "description": "Set the console's device nickname.",
        "inputSchema": {"type": "object", "properties": {
            "nickname": {"type": "string", "description": "New device nickname (max ~127 bytes)."},
        }, "required": ["nickname"]},
    },
    {
        "name": "get_brightness",
        "description": "Get the current screen brightness as a value from 0.0 (dimmest) to 1.0 (brightest).",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "set_brightness",
        "description": ("Set the screen brightness and apply it immediately. Note: if the console "
                        "has auto-brightness enabled it may adjust again on its own."),
        "inputSchema": {"type": "object", "properties": {
            "brightness": {"type": "number", "description": "0.0 (dimmest) to 1.0 (brightest)."},
        }, "required": ["brightness"]},
    },
    {
        "name": "get_volume",
        "description": "Get the current master volume as a value from 0.0 (muted) to 1.0 (max).",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "set_volume",
        "description": "Set the master volume.",
        "inputSchema": {"type": "object", "properties": {
            "volume": {"type": "number", "description": "0.0 (muted) to 1.0 (max)."},
        }, "required": ["volume"]},
    },
    {
        "name": "airplane_mode",
        "description": ("Enable airplane mode (disable all wireless). WARNING: this disconnects "
                        "the console from the network, so the server becomes unreachable "
                        "immediately and CANNOT be re-enabled remotely - a human must turn "
                        "wireless back on from the console. There is no remote 'disable airplane "
                        "mode' for that reason. Only use when explicitly asked to."),
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "list_installed_titles",
        "description": ("List installed applications (titles) on the console. Returns one line "
                        "per title: 16-hex title id, content-meta version, storage "
                        "(sd/nand/gamecard), and display name. Useful for confirming an install "
                        "or finding a title id. Lists base applications only (not updates or DLC). "
                        "Paged: returns up to 'limit' titles (default 256) starting at 'offset'; "
                        "when more remain, a final line says how many are installed and which "
                        "offset to pass next."),
        "inputSchema": {"type": "object", "properties": {
            "offset": {"type": "integer", "description": "Index of the first title to return. Default 0."},
            "limit": {"type": "integer", "description": "Maximum titles to return (1-1000). Default 256."},
        }},
    },
    {
        "name": "get_dns",
        "description": ("Get the console's current DNS configuration for the active network "
                        "connection: whether it's automatic (DHCP) or manual, and the primary/"
                        "secondary DNS server addresses."),
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "set_dns",
        "description": ("Set the active connection's DNS servers. Pass 'primary' (and optional "
                        "'secondary') as IPv4 strings to set manual DNS, or 'automatic':true to "
                        "revert to DHCP. Useful for pointing the console at a custom/black-hole "
                        "DNS (e.g. 90DNS) to block Nintendo servers while staying on the LAN."),
        "inputSchema": {"type": "object", "properties": {
            "automatic": {"type": "boolean", "description": "true = revert to DHCP DNS (ignores primary/secondary)."},
            "primary": {"type": "string", "description": "Primary DNS IPv4, e.g. \"207.246.121.77\"."},
            "secondary": {"type": "string", "description": "Optional secondary DNS IPv4."},
        }},
    },
    {
        "name": "get_auto_time",
        "description": ("Get whether the clock is automatically synchronized over the internet. "
                        "Returns \"enabled\" or \"disabled\"."),
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "set_auto_time",
        "description": ("Enable or disable automatic internet clock synchronization. Disable it "
                        "before setting the clock manually with set_datetime, or the manual time "
                        "is overwritten."),
        "inputSchema": {"type": "object", "properties": {
            "enabled": {"type": "boolean"},
        }, "required": ["enabled"]},
    },
    {
        "name": "get_datetime",
        "description": ("Get the console's current local date, time, and timezone. Returns "
                        "\"YYYY-MM-DD HH:MM:SS <timezone>\"."),
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "set_datetime",
        "description": ("Set the console's clock. Provide any subset of date/time fields; "
                        "omitted ones keep their current value. The time is interpreted in the "
                        "console's current timezone. (The timezone itself can't be changed "
                        "remotely; set the date/time only.) If internet time sync is on, the OS "
                        "may later re-sync - call set_auto_time(false) first to make a manual "
                        "time stick."),
        "inputSchema": {"type": "object", "properties": {
            "year":   {"type": "integer", "description": "e.g. 2026"},
            "month":  {"type": "integer", "description": "1-12"},
            "day":    {"type": "integer", "description": "1-31"},
            "hour":   {"type": "integer", "description": "0-23"},
            "minute": {"type": "integer", "description": "0-59"},
            "second": {"type": "integer", "description": "0-59"},
        }},
    },
    {
        "name": "get_running_process",
        "description": "Get status of the currently active game/application: whether running, PID, and Title ID.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "launch_title",
        "description": "Launch an installed title by its 16-hex Title ID (e.g. '010000000000100D'). If an app is running, it will be terminated first to release the memory pool.",
        "inputSchema": {"type": "object", "properties": {
            "title_id": {"type": "string", "description": "16-hex Title ID of the application to launch."}
        }, "required": ["title_id"]},
    },
    {
        "name": "launch_nro",
        "description": "Quick-launch a homebrew .nro executable via hbmenu_nextload. Path on SD card (e.g. '/switch/myapp.nro'), optional arguments and optional host title ID.",
        "inputSchema": {"type": "object", "properties": {
            "path": {"type": "string", "description": "Absolute path to .nro on SD card (e.g. /switch/myapp/app.nro)."},
            "args": {"type": "string", "description": "Optional space-separated command-line arguments."},
            "host_title_id": {"type": "string", "description": "Optional host title ID. If omitted, uses override_config.ini or the first installed base app with R held (4IFIR / override_any_app compatible)."}
        }, "required": ["path"]},
    },
    {
        "name": "terminate_process",
        "description": "Gracefully terminate the currently active game/application and wait for the memory pool to be released.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "controller_handshake",
        "description": "Press L+R simultaneously for 300ms to pair the virtual Pro Controller as Player 1 on controller-connect prompts.",
        "inputSchema": {"type": "object", "properties": {
            "screenshot": {"type": "boolean", "description": "If true, also return a screenshot after the handshake."},
            "screenshotDelayMs": {"type": "integer", "description": "Milliseconds to wait before capturing the screenshot (default 250)."}
        }},
    },
    {
        "name": "controller_attach",
        "description": "Explicitly attach the virtual HDLS Pro Controller.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "controller_detach",
        "description": "Detach the virtual HDLS Pro Controller and release the HDLS work buffer (call before opening the system Controllers applet to avoid 2162-0002).",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "get_telemetry",
        "description": "Read hardware and runtime telemetry: CPU/GPU/EMC clocks (Hz), SoC/PCB/battery temperatures (C), fan speed (%), battery percent/voltage, SD card free/total bytes, and active foreground process.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "get_last_crash_report",
        "description": "Read the latest Atmosphere creport crash log from /atmosphere/crash_reports/ (up to 12KB, sorted by mtime). Optional title_id filter and clear flag.",
        "inputSchema": {"type": "object", "properties": {
            "title_id": {"type": "string", "description": "Optional 16-hex Title ID filter."},
            "clear": {"type": "boolean", "description": "If true, delete the crash report file after reading."}
        }},
    },
    {
        "name": "get_memory_layout",
        "description": "Read the active game/application process memory map: PID, Title ID, Build ID, module count, RTLD base & size, Main NSO base & size, Heap base & size, and Alias region base & size.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "query_memory",
        "description": "Inspect virtual memory mapping, size, and permissions (R/W/X) at the specified address in the active application.",
        "inputSchema": {"type": "object", "properties": {
            "address": {"type": "string", "description": "Address or offset to query (hex or decimal, e.g. '0x7100000000')."},
            "base": {"type": "string", "enum": ["absolute", "main", "heap", "alias"], "description": "Base address reference. Default: 'absolute'."}
        }, "required": ["address"]},
    },
    {
        "name": "peek_memory",
        "description": "Directly read bytes from the active application's virtual RAM (up to 1024 bytes). Supports absolute addresses, or offsets relative to 'main' NSO, 'heap', or 'alias' region.",
        "inputSchema": {"type": "object", "properties": {
            "address": {"type": "string", "description": "Address or offset to read from (hex or decimal, e.g. '0x7100000000' or '0x12345')."},
            "size": {"type": "integer", "description": "Number of bytes to read (1..1024, default 4)."},
            "base": {"type": "string", "enum": ["absolute", "main", "heap", "alias"], "description": "Base address reference. Default: 'absolute'."}
        }, "required": ["address"]},
    },
    {
        "name": "poke_memory",
        "description": "Directly write bytes to the active application's virtual RAM. Supports hex data string or typed integer value (u8/u16/u32/u64), with optional 'main', 'heap', or 'alias' base offset.",
        "inputSchema": {"type": "object", "properties": {
            "address": {"type": "string", "description": "Address or offset to write to (hex or decimal)."},
            "data": {"type": "string", "description": "Even-length hex byte string to write (e.g. 'DEADBEEF')."},
            "value": {"type": "integer", "description": "Optional integer value to write (if 'data' omitted)."},
            "type": {"type": "string", "enum": ["u8", "u16", "u32", "u64"], "description": "Integer width for 'value'. Default: 'u32'."},
            "base": {"type": "string", "enum": ["absolute", "main", "heap", "alias"], "description": "Base address reference. Default: 'absolute'."}
        }, "required": ["address"]},
    },
    {
        "name": "pointer_peek",
        "description": "Resolve a multi-level pointer chain ([base + off0] -> + off1 -> ...) in the active application and read bytes at the resolved address.",
        "inputSchema": {"type": "object", "properties": {
            "base": {"type": "string", "enum": ["main", "heap", "alias", "absolute"], "description": "Starting base region. Default: 'main'."},
            "offsets": {"type": "array", "items": {"type": "string"}, "description": "Ordered list of hex or decimal offsets (1..16 elements, e.g. ['0x123400', '0x18', '0x40'])."},
            "size": {"type": "integer", "description": "Number of bytes to read at the resolved address (1..1024, default 4)."}
        }, "required": ["offsets"]},
    },
    {
        "name": "pointer_poke",
        "description": "Resolve a multi-level pointer chain ([base + off0] -> + off1 -> ...) in the active application and write hex bytes or a typed integer at the resolved address.",
        "inputSchema": {"type": "object", "properties": {
            "base": {"type": "string", "enum": ["main", "heap", "alias", "absolute"], "description": "Starting base region. Default: 'main'."},
            "offsets": {"type": "array", "items": {"type": "string"}, "description": "Ordered list of hex or decimal offsets (1..16 elements)."},
            "data": {"type": "string", "description": "Even-length hex byte string to write."},
            "value": {"type": "integer", "description": "Optional integer value to write (if 'data' omitted)."},
            "type": {"type": "string", "enum": ["u8", "u16", "u32", "u64"], "description": "Integer width for 'value'. Default: 'u32'."}
        }, "required": ["offsets"]},
    },
    {
        "name": "search_memory",
        "description": "Scan readable pages of the active application's 'heap', 'main', or 'alias' region for a hex byte pattern or typed integer value (up to 64 matches).",
        "inputSchema": {"type": "object", "properties": {
            "base": {"type": "string", "enum": ["heap", "main", "alias"], "description": "Region to scan. Default: 'heap'."},
            "data": {"type": "string", "description": "Even-length hex byte pattern to find (1..64 bytes)."},
            "value": {"type": "integer", "description": "Optional integer value to search for (if 'data' omitted)."},
            "type": {"type": "string", "enum": ["u8", "u16", "u32", "u64"], "description": "Integer width for 'value'. Default: 'u32'."},
            "maxResults": {"type": "integer", "description": "Maximum matches to return (1..64, default 16)."}
        }},
    },
]

payload = json.dumps({"tools": tools}, separators=(",", ":"))
json.loads(payload)  # sanity

def c_escape(s):
    return s.replace("\\", "\\\\").replace('"', '\\"')

lines = [
    "// Generated tools/list payload. Regenerate with scripts/gen_tools.py if",
    "// you change the tool set (or edit carefully by hand and validate as JSON).",
    "#pragma once",
    "",
    "static const char kMcpToolsJson[] =",
]
chunk = 100
for i in range(0, len(payload), chunk):
    lines.append('    "%s"' % c_escape(payload[i:i+chunk]))
lines[-1] += ";"

out = os.path.join(os.path.dirname(__file__), "..", "source", "common", "mcp_tools.h")
with open(out, "w") as f:
    f.write("\n".join(lines) + "\n")
print("wrote", os.path.normpath(out), f"({len(payload)} JSON bytes)")

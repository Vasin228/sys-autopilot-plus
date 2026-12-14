#!/usr/bin/env python3
"""Cross-platform auto-discovery for sys-autopilot-plus (Windows / macOS / Linux)."""
import argparse
import concurrent.futures
import json
import socket
import sys
import urllib.request

DEFAULT_HTTP_PORT = 4150
DISCOVERY_UDP_PORT = 4151


def local_ipv4_prefixes():
    """Return unique /24 prefixes (e.g. '192.168.0') for active local interfaces."""
    prefixes = []
    seen = set()
    try:
        # Primary outbound interface
        s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        s.connect(("8.8.8.8", 80))
        ip = s.getsockname()[0]
        s.close()
        if not ip.startswith("127."):
            p = ".".join(ip.split(".")[:3])
            seen.add(p)
            prefixes.append(p)
    except OSError:
        pass
    try:
        _, _, addrs = socket.gethostbyname_ex(socket.gethostname())
        for ip in addrs:
            if ip.startswith("127.") or ip.startswith("169.254."):
                continue
            p = ".".join(ip.split(".")[:3])
            if p not in seen:
                seen.add(p)
                prefixes.append(p)
    except OSError:
        pass
    return prefixes


def udp_discover(prefixes, timeout=0.35):
    """Send UDP broadcast probe to port 4151 and return parsed info if answered."""
    targets = ["255.255.255.255"] + [f"{p}.255" for p in prefixes]
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
    sock.settimeout(timeout)
    try:
        for t in targets:
            try:
                sock.sendto(b"SYS_AUTOPILOT_DISCOVER", (t, DISCOVERY_UDP_PORT))
            except OSError:
                pass
        data, addr = sock.recvfrom(1024)
        info = json.loads(data.decode("utf-8", errors="replace"))
        if not info.get("ip"):
            info["ip"] = addr[0]
        return info
    except (OSError, ValueError):
        return None
    finally:
        sock.close()


def probe_http(ip, port=DEFAULT_HTTP_PORT, timeout=0.35):
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.settimeout(timeout)
    try:
        if s.connect_ex((ip, port)) != 0:
            return None
    finally:
        s.close()
    try:
        with urllib.request.urlopen(f"http://{ip}:{port}/status", timeout=1.0) as resp:
            st = json.loads(resp.read().decode("utf-8", errors="replace"))
            if "version" in st and "firmware" in st:
                return {
                    "service": "sys-autopilot",
                    "ip": ip,
                    "port": port,
                    "version": st.get("version"),
                    "firmware": st.get("firmware"),
                }
    except Exception:
        pass
    return None


def tcp_scan(prefixes, port=DEFAULT_HTTP_PORT):
    """Fast parallel /24 scan for port 4150 + /status verification."""
    # Prefer home LAN prefixes (192.168.*, 10.*) before virtual/VPN interfaces
    lan = [p for p in prefixes if p.startswith("192.168.") or p.startswith("10.")]
    other = [p for p in prefixes if p not in lan]
    for group in (lan, other):
        if not group:
            continue
        ips = [f"{p}.{i}" for p in group for i in range(1, 255)]
        with concurrent.futures.ThreadPoolExecutor(max_workers=64) as ex:
            for res in ex.map(lambda ip: probe_http(ip, port), ips):
                if res:
                    return res
    return None


def main():
    ap = argparse.ArgumentParser(description="Discover sys-autopilot-plus on the local network.")
    ap.add_argument("--port", type=int, default=DEFAULT_HTTP_PORT, help="HTTP port (default 4150)")
    ap.add_argument("--json", action="store_true", help="Output JSON")
    args = ap.parse_args()

    prefixes = local_ipv4_prefixes()
    found = udp_discover(prefixes)
    if not found:
        found = tcp_scan(prefixes, args.port)

    if not found:
        sys.stderr.write("sys-autopilot-plus not found on local network\n")
        return 1

    if args.json:
        print(json.dumps(found))
    else:
        print(f"http://{found['ip']}:{found.get('port', args.port)}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

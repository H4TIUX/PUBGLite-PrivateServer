#!/usr/bin/env bash
# Erangel Solo LAN host for Linux — a faithful port of Host-Erangel.ps1.
#
# Usage:  ./Host-Erangel.sh            (run from the package root, next to bin/)
# Stop :  Ctrl+C, or:  touch State/lan-host-stop.request
#
# What it does (same as the Windows script):
#   1. clears stale LITE_CPP_*/OGBG_*/ERANGEL_LOCAL_TEST_* variables,
#   2. loads gameplay defaults from RuntimeAssets/Erangel/Common-Gameplay.*,
#   3. generates a random 32-byte entry key and starts the TCP ticket
#      listener (same wire protocol as LanTickets.cs),
#   4. starts bin/Erangel-LAN-Server-linux as a managed training worker and
#      logs its output to State/lan-host-<timestamp>.log.
#
# Public/VPS mode: launch with  LITE_CPP_LAN_SUBNETS=0.0.0.0/0 ./Host-Erangel.sh
# to accept players from any IPv4 address (VPS hosting). Match entry stays
# gated by signed entry tickets; the script prints a warning in this mode.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# The worker resolves RuntimeAssets/ and State/ relative to its working
# directory, exactly like the Windows ProcessStartInfo.WorkingDirectory.
cd "$root"
worker="$root/bin/Erangel-LAN-Server-linux"
tickets_pid=""
worker_pid=""
# Explicit subnet override wins over auto-discovery below (the gameplay .cmd
# files may unset LITE_CPP_* variables before the discovery would run).
# "0.0.0.0/0" is the public-server sentinel accepted by LanNetworkPolicy.h.
user_subnets="${LITE_CPP_LAN_SUBNETS:-}"

# --- locate a usable Python 3 (ticket listener + helpers) -------------------
python=""
for candidate in python3 python /usr/bin/python3; do
    command -v "$candidate" >/dev/null 2>&1 || continue
    "$candidate" -c 'import sys; sys.exit(0 if sys.version_info >= (3, 6) else 1)' 2>/dev/null || continue
    python="$candidate"
    break
done
if [ -z "$python" ]; then
    echo 'Python 3.6+ is required for the LAN entry listener (apt install python3).' >&2
    exit 1
fi

cleanup() {
    trap - EXIT INT TERM
    if [ -n "$tickets_pid" ] && kill -0 "$tickets_pid" 2>/dev/null; then
        kill "$tickets_pid" 2>/dev/null || true
        wait "$tickets_pid" 2>/dev/null || true
    fi
    if [ "${worker_pid:-}" ] && kill -0 "$worker_pid" 2>/dev/null; then
        kill "$worker_pid" 2>/dev/null || true
        wait "$worker_pid" 2>/dev/null || true
    fi
    # Closing fd 8 drops the FIFO write end: the worker sees EOF on stdin and
    # stops by design even if a signal killed this parent first.
    exec 8>&- 2>/dev/null || true
    rm -f "${state:-/home/z/my-project/repo/State}/lan-host.stdin" 2>/dev/null || true
    exit "${exit_code:-0}"
}
trap cleanup EXIT INT TERM

# --- preflight --------------------------------------------------------------
if [ ! -x "$worker" ]; then
    echo "Missing or not executable: $worker. Extract the complete LAN package, then: chmod +x $worker" >&2
    exit 1
fi
port_raw="$(tr -d ' \t\r\n' < "$root/lan-port.txt" 2>/dev/null || true)"
port="${port_raw:-9001}"
if ! [[ "$port" =~ ^[0-9]+$ ]] || [ "$port" -lt 1 ] || [ "$port" -gt 65535 ]; then
    echo "Invalid port in lan-port.txt: '$port_raw'" >&2
    exit 1
fi
if "$python" - "$port" <<'PY'
import socket, sys
port = int(sys.argv[1])
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
try:
    s.bind(("0.0.0.0", port))
except OSError:
    print(f"UDP {port} is already in use.")
    sys.exit(1)
finally:
    s.close()
PY
then :; else exit 1; fi

state="$root/State"
mkdir -p "$state"
lock="$state/lan-host.lock"
if ! exec 9>"$lock"; then echo "Cannot open $lock" >&2; exit 1; fi
if ! flock -n 9; then
    echo 'Another LAN host is already running (State/lan-host.lock is held).' >&2
    exit 1
fi

# --- gameplay defaults (Common-Gameplay.cmd + Common-Inventory.cmd) ---------
# The .cmd files only set LITE_CPP_* variables with the same values on Linux,
# so parse them directly: the script then follows upstream setting updates.
# Shell-safe subset of cmd syntax: set "NAME=value" / set "NAME=" (to unset).
load_cmd_settings() {
    local file="$1" line name value
    [ -f "$file" ] || { echo "Missing gameplay settings: $file" >&2; exit 1; }
    while IFS= read -r line || [ -n "$line" ]; do
        line="${line%$'\r'}"
        case "$line" in
            'set "LITE_CPP_'*'"'*)
                line="${line#set \"}"; line="${line%\"}"
                name="${line%%=*}"; value="${line#*=}"
                if [ "$name" = "$line" ]; then continue; fi   # no '=' → not a variable
                if [ -z "$value" ]; then unset "$name" 2>/dev/null || true
                else export "$name=$value"; fi
                ;;
        esac
    done < "$file"
}
load_cmd_settings "$root/RuntimeAssets/Erangel/Common-Inventory.cmd"
load_cmd_settings "$root/RuntimeAssets/Erangel/Common-Gameplay.cmd"

# --- host-side session settings (from Host-Erangel.ps1) ---------------------
export LITE_CPP_NATIVE_AVATAR=1
export LITE_CPP_MALE_OUTFIT=1
export LITE_CPP_PERSPECTIVE=TPP
for name in \
    FFA_DAMAGE_PROBE FFA_STRUCTURED_HITS FFA_POINT_CONTEXT FFA_DEATH_STATUS \
    FFA_DEATH_MULTICAST FFA_DEATH_VIEW FFA_REMOTE_HEALTH FFA_KILLFEED \
    REMOTE_AVATAR REMOTE_WEAPONS REMOTE_EQUIPMENT REMOTE_COMBAT FRAGMENT_RECEIVE
do
    export "LITE_CPP_TEST_${name}=1"
done

# Fresh 32-byte entry key on every launch (hex), passed to worker and listener.
entry_key="$("$python" -c 'import secrets; print(secrets.token_hex(32))')"
export LITE_CPP_ERANGEL_ENTRY_KEY="$entry_key"
export LITE_CPP_ERANGEL_REQUIRE_ENTRY_TICKET=1
export LITE_CPP_ERANGEL_LATE_JOIN_CONFIG="$root/ErangelLateJoin.ini"

# --- LAN subnets -------------------------------------------------------------
# Same rules as LanNetworkPolicy.cs: private IPv4 ranges of non-virtual,
# UP interfaces; VPN/tunnel/virtual adapters are skipped; loopback implied.
# A pre-set LITE_CPP_LAN_SUBNETS bypasses discovery entirely (public/VPS mode).
if [ -n "$user_subnets" ]; then
    subnets="$user_subnets"
else
subnets="$("$python" <<'PY'
import fcntl, socket, struct, array, subprocess

def to_num(ip):
    b = socket.inet_aton(ip)
    return (b[0] << 24) | (b[1] << 16) | (b[2] << 8) | b[3]

def private(n):
    return ((n >> 24) == 10) or ((n >> 20) == 0xAC1) or \
           ((n >> 16) == 0xC0A8) or ((n >> 16) == 0xA9FE)

result = {"127.0.0.1/32"}
skip_words = ("tailscale", "zerotier", "wireguard", "vpn", "tap-", "tunnel", "virtual", "vethernet")

# List UP, non-loopback, non-tunnel interfaces via 'ip -o link show up'.
try:
    links = subprocess.run(["ip", "-o", "link", "show", "up"],
                           capture_output=True, text=True).stdout
except FileNotFoundError:
    links = ""
for line in links.splitlines():
    # Format: "<idx>: <name>: <flags> ..." — extract the interface name.
    parts = line.split(":", 2)
    if len(parts) < 3:
        continue
    name = parts[1].strip().split("@")[0]
    description = name.lower()
    if any(w in description for w in skip_words):
        continue
    # Fetch this interface's IPv4 addresses with their masks.
    try:
        addrs = subprocess.run(["ip", "-4", "-o", "addr", "show", "dev", name],
                               capture_output=True, text=True).stdout
    except FileNotFoundError:
        continue
    for addr_line in addrs.splitlines():
        # Format: "<idx>: <name> inet <ip>/<prefix> ..." (may include secondary).
        fields = addr_line.split()
        if "inet" not in fields:
            continue
        inet = fields[fields.index("inet") + 1]
        if "/" not in inet:
            continue
        ip_text, prefix_text = inet.split("/", 1)
        try:
            prefix = int(prefix_text)
        except ValueError:
            continue
        if not (1 <= prefix <= 32):
            continue
        ip = to_num(ip_text)
        mask = (0xFFFFFFFF << (32 - prefix)) & 0xFFFFFFFF
        if not private(ip) or mask == 0:
            continue
        network = ip & mask
        last = network | (~mask & 0xFFFFFFFF)
        # Mirror the C# boundary checks: the whole range stays inside one
        # private block and the address is the network address.
        if not (private(network) and private(last)):
            continue
        if (network >> 24) == 10:
            if (last >> 24) != 10:
                continue
        elif (network >> 20) == 0xAC1:
            if (last >> 20) != 0xAC1:
                continue
        elif (network >> 16) != (last >> 16):
            continue
        network_text = socket.inet_ntoa(
            bytes([(network >> 24) & 255, (network >> 16) & 255, (network >> 8) & 255, network & 255]))
        result.add(f"{network_text}/{prefix}")

print(";".join(sorted(result)))
PY
)"
fi
export LITE_CPP_LAN_SUBNETS="$subnets"
export LITE_CPP_ERANGEL_MIN_HUMANS=1
export LITE_CPP_ERANGEL_TEST_BOTS=98
export LITE_CPP_PLAYER_WATCH_DISABLED=1

echo "LAN-only subnets: $subnets"
case "$subnets" in
    *0.0.0.0/0*)
        echo 'PUBLIC MODE (0.0.0.0/0): players from ANY IPv4 address may request'
        echo 'entry tickets and join this match. Entry is still signed, but anyone'
        echo 'who can reach the port can ask for a ticket; restrict access with a'
        echo 'firewall (e.g. only your players'"'"' IPs) if that is not intended.'
        ;;
esac

# --- TCP entry-ticket listener (port of LanTickets.cs) ----------------------
# The Python child inherits LITE_CPP_ERANGEL_ENTRY_KEY, the port and the
# subnets; it answers "POST /entry/<ticket> HTTP/1.x" exactly like the C# code.
"$python" - "$port" "$subnets" <<'PY' &
import hashlib, hmac, os, re, socket, sys, threading

port = int(sys.argv[1])
subnets = sys.argv[2]
key = os.environ["LITE_CPP_ERANGEL_ENTRY_KEY"].encode("ascii")
entry_request = re.compile(r"\APOST /entry/(dmr-[a-f0-9]{32}) HTTP/1\.[01]\Z")

def to_num(ip):
    b = socket.inet_aton(ip)
    return (b[0] << 24) | (b[1] << 16) | (b[2] << 8) | b[3]

def private(n):
    return ((n >> 24) == 10) or ((n >> 20) == 0xAC1) or \
           ((n >> 16) == 0xC0A8) or ((n >> 16) == 0xA9FE)

class Policy:
    def __init__(self, ranges):
        # "0.0.0.0/0" is the public-server sentinel (see LanNetworkPolicy.h):
        # accept peers from any IPv4 address instead of private LANs only.
        self.public_mode = "0.0.0.0/0" in (ranges or "").split(";")
        self.subnets = []
        for part in (ranges or "").split(";"):
            if not part:
                continue
            ip_text, _, prefix_text = part.partition("/")
            prefix = int(prefix_text)
            first = to_num(ip_text)
            mask = (0xFFFFFFFF << (32 - prefix)) & 0xFFFFFFFF
            self.subnets.append((first, mask))

    def allows(self, ip_text):
        try:
            n = to_num(ip_text)
        except OSError:
            return False
        if n == 0x7F000001:
            return True
        if self.public_mode:
            return n != 0
        if not private(n):
            return False
        for network, mask in self.subnets:
            host = n & (~mask & 0xFFFFFFFF)
            if (n & mask) == network and (mask == 0xFFFFFFFF or (host != 0 and host != (~mask & 0xFFFFFFFF))):
                return True
        return False

policy = Policy(subnets)

def reply(conn, status, text):
    body = text.encode("ascii")
    header = (f"HTTP/1.1 {status}\r\nContent-Type: text/plain\r\n"
              f"Content-Length: {len(body)}\r\nCache-Control: no-store\r\n"
              f"Connection: close\r\n\r\n").encode("ascii")
    conn.sendall(header)
    conn.sendall(body)

def serve(conn, addr):
    try:
        with conn:
            if not policy.allows(addr[0]):
                return
            conn.settimeout(1.5)
            headers = b""
            while len(headers) < 4096:
                chunk = conn.recv(1)
                if not chunk:
                    return
                headers += chunk
                if headers.endswith(b"\r\n\r\n"):
                    request_line = headers.split(b"\r\n", 1)[0].decode("latin-1")
                    match = entry_request.match(request_line)
                    if not match:
                        reply(conn, "400 Bad Request", "")
                        return
                    ticket = match.group(1)
                    import time
                    body = f"{ticket}.{int(time.time()) + 90}"
                    domain = f"erangel:{port}:{body}"
                    digest = hmac.new(key, domain.encode("ascii"), hashlib.sha256).hexdigest()
                    reply(conn, "200 OK", f"{body}.{digest}")
                    return
    except OSError:
        pass

server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
server.bind(("0.0.0.0", port))
server.listen(16)
while True:
    try:
        conn, addr = server.accept()
    except OSError:
        continue
    threading.Thread(target=serve, args=(conn, addr), daemon=True).start()
PY
tickets_pid=$!

stop="$state/lan-host-stop.request"
rm -f "$stop"
log="$state/lan-host-$(date +%Y%m%d-%H%M%S-%3N).log"

echo "Erangel Solo LAN - port $port (UDP game, TCP entry)"
echo "On this computer enter 127.0.0.1:${port} in Join."
echo 'On another computer enter the address shown for the LAN adapter:'
"$python" - "$port" "$subnets" <<'PY'
import socket, subprocess, sys

port = sys.argv[1]
subnets = sys.argv[2].split(";")
public_mode = "0.0.0.0/0" in subnets

def to_num(ip):
    b = socket.inet_aton(ip)
    return (b[0] << 24) | (b[1] << 16) | (b[2] << 8) | b[3]

def private(n):
    return ((n >> 24) == 10) or ((n >> 20) == 0xAC1) or \
           ((n >> 16) == 0xC0A8) or ((n >> 16) == 0xA9FE)

def allows(ip_text):
    try:
        n = to_num(ip_text)
    except OSError:
        return False
    if n == 0x7F000001:
        return True
    if public_mode:
        return True
    if not private(n):
        return False
    for part in subnets:
        network_text, _, prefix = part.partition("/")
        if not prefix:
            continue
        mask = (0xFFFFFFFF << (32 - int(prefix))) & 0xFFFFFFFF
        network = to_num(network_text)
        host = n & (~mask & 0xFFFFFFFF)
        if (n & mask) == network and (mask == 0xFFFFFFFF or (host != 0 and host != (~mask & 0xFFFFFFFF))):
            return True
    return False

try:
    output = subprocess.run(["ip", "-o", "-4", "addr", "show"],
                            capture_output=True, text=True).stdout
except FileNotFoundError:
    output = ""
for line in output.splitlines():
    fields = line.split()
    if len(fields) < 4 or fields[2] != "inet":
        continue
    name = fields[1].rstrip(":").split("@")[0]
    if name == "lo":
        continue
    ip_text = fields[3].split("/")[0]
    if allows(ip_text):
        print(f"  {name}  {ip_text}:{port}")
PY

echo 'Keep this terminal open. Press Ctrl+C to stop the server.'

# --- run the worker (port of ErangelServerRunner.cs) ------------------------
# stdin of the worker is a FIFO owned by this parent: "stop" shuts it down
# gracefully; EOF (parent exit) also stops the worker by design.
fifo="$state/lan-host.stdin"
rm -f "$fifo"
mkfifo "$fifo"
# Open the FIFO read+write (O_RDWR never blocks on a FIFO): this keeps a
# writer attached so the worker's stdin open succeeds immediately, and
# closing fd 8 in cleanup later delivers the EOF that stops the worker.
exec 8<>"$fifo"

log="$state/lan-host-$(date +%Y%m%d-%H%M%S-%3N).log"
echo "Worker log: $log"
: > "$log"

ready=0
grep -q 'TRAINING_WORKER_READY' "$log" && ready=1
"$worker" --training-worker --bind 0.0.0.0 --game-port "$port" --erangel-br \
    <"$fifo" > >(while IFS= read -r line; do
        printf '%s\n' "$line" >> "$log"
        printf '%s\n' "$line"
    done) 2>&1 &
worker_pid=$!

exit_code=10
stop_worker() {
    [ -n "$worker_pid" ] || return 0
    if kill -0 "$worker_pid" 2>/dev/null; then
        printf 'stop\n' >&8 2>/dev/null || true
        for _ in 1 2 3 4 5; do
            kill -0 "$worker_pid" 2>/dev/null || return 0
            sleep 1
        done
        kill "$worker_pid" 2>/dev/null || true
    fi
}
while kill -0 "$worker_pid" 2>/dev/null; do
    if [ -f "$stop" ]; then
        stop_worker
        break
    fi
    sleep 1
done
rc=0
wait "$worker_pid" 2>/dev/null || rc=$?
worker_pid=""
if grep -q 'TRAINING_WORKER_READY' "$log"; then ready=1; fi
printf 'SERVER_EXIT_CODE=%s\n' "$rc" >> "$log"
if [ "$ready" -eq 1 ] && [ "$rc" -eq 0 ]; then exit_code=0; fi

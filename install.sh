#!/usr/bin/env bash
#
# install.sh — set up zigmon on AlmaLinux 9.
#
# Packages, service user, configuration, systemd unit, log rotation, nginx
# with TLS, php-fpm, SELinux, firewall, the MQTT account, and a check that it
# all works. Run it from inside the project folder, as root:
#
#     sudo ./install.sh
#
# Everything it asks can be given on the command line instead; --help lists
# the options. --dry-run prints what would happen and changes nothing.
# --upgrade replaces the program files and restarts. --uninstall removes the
# service and the dashboard but keeps the recorded history.
#
set -euo pipefail

VERSION="5.95.1"
SERVICE_USER="zigmon"
LIB_DIR="/usr/local/lib/zigmon"
BIN_LINK="/usr/local/bin/zigmon"
CONFIG_DIR="/etc/zigmon"
CONFIG_FILE="$CONFIG_DIR/config.json"
WEB_DIR="/var/www/zigmon"
CERT_DIR="/etc/nginx/certs"
NGINX_CONF="/etc/nginx/conf.d/zigmon.conf"
UNIT_FILE="/etc/systemd/system/zigmon.service"
LOGROTATE_FILE="/etc/logrotate.d/zigmon"
# SELinux: where the policy lives, and the folder of the API token the pages read
SELINUX_ETC="/etc/selinux"
SELINUX_RUN_DIR="/run/zigmon"

SOURCE_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DRY_RUN=""
ASSUME_YES=""
WITH_WEB="yes"
DO_UPGRADE=""
DO_UNINSTALL=""
KEEP_PHP=""                 # --keep-php: leave PHP as it is (no move to 8.3)
PHP_BRANCH="8.3"            # the branch the dashboard runs on, and the first
PHP_PATCH="36"              # release of it with the php2shell fix (8.3.36)
KEEP_PYTHON=""              # --keep-python: leave the daemon on the Python it runs on
NO_PYTHON_BUILD=""          # --no-python-build: only the repositories' Pythons, none built here
ZIGMON_PY="/usr/bin/python3"   # the Python the daemon and the command run on (ensure_python)
# (5.44) the "system level" of what this install.sh puts in besides the program
# (packages, Python, PHP, units, helpers, sudoers). Raised by a release whose
# system parts must be put in again on the command line; the same number as
# SYSTEM_LEVEL in zigmon.py (tools/make-release.sh checks). Written to
# SYSTEM_STAMP when it is done; no stamp counts as level 1.
SYSTEM_LEVEL=1
SYSTEM_STAMP="/etc/zigmon-system.json"

MQTT_HOST="127.0.0.1"
MQTT_PORT=""
MQTT_USER="zigmon"
MQTT_PASSWORD=""
MQTT_TLS=""
MQTT_CA=""
BASE_TOPIC="zigbee2mqtt"
CREATE_MQTT_USER=""
PIN=""
SERVER_NAME="mqtt.falco81.net"
ALLOW_FROM=""
CERT_FILE="server.pem"
KEY_FILE="server.key"
CA_FILE="server.ca"
HTPASSWD_USER=""
SENSOR_LISTEN=""
SENSOR_PORT="8088"

# ---------------------------------------------------------------------------
# Output helpers
# ---------------------------------------------------------------------------
if [[ -t 1 ]]; then
    C_HEAD=$'\033[1;36m'; C_OK=$'\033[32m'; C_WARN=$'\033[33m'; C_BAD=$'\033[1;31m'; C_DIM=$'\033[2m'; C_OFF=$'\033[0m'
else
    C_HEAD=""; C_OK=""; C_WARN=""; C_BAD=""; C_DIM=""; C_OFF=""
fi
step()  { printf '\n%s==> %s%s\n' "$C_HEAD" "$1" "$C_OFF"; [[ -z "${UPG_ON:-}" ]] || upgrade_step "$1"; }
say()   { printf '    %s\n' "$1"; }
note()  { printf '    %s%s%s\n' "$C_DIM" "$1" "$C_OFF"; }
good()  { printf '    %s%s%s\n' "$C_OK" "$1" "$C_OFF"; }
warn()  { printf '    %s%s%s\n' "$C_WARN" "$1" "$C_OFF"; }
fail()  { printf '\n%sERROR: %s%s\n' "$C_BAD" "$1" "$C_OFF" >&2; exit 1; }

run() {
    if [[ -n "$DRY_RUN" ]]; then
        note "[would run] $*"
        return 0
    fi
    "$@"
}

# (5.44.1) A program file put in whole or not at all. `install` takes the
# old file away and writes the new one in its place, and what it wrote stays
# in the page cache for up to half a minute: the power going in that time -
# an upgrade from the dashboard restarts the daemon within it - left
# zigmon.py (or its unit, or root's helpers) empty or cut short, and systemd
# started a program that was not there every ten seconds from then on.
# Written beside it, put on the disk, then renamed over it.
put_whole() {
    local mode="$1" src="$2" dst="$3"
    if [[ -n "$DRY_RUN" ]]; then
        note "[would run] install -m $mode $src $dst"
        return 0
    fi
    install -m "$mode" "$src" "$dst.zigmon-new"
    sync "$dst.zigmon-new" 2>/dev/null || true
    mv -f "$dst.zigmon-new" "$dst"
    sync "$(dirname "$dst")" 2>/dev/null || true
}

# As run, for a command whose last argument is a secret. The dry run printed
# the whole line, so --dry-run - the mode whose promise is that it changes
# nothing and only says what it would do - echoed the broker password into a
# terminal people paste into bug reports.
run_quietly() {
    if [[ -n "$DRY_RUN" ]]; then
        local shown=("${@:1:$#-1}")
        note "[would run] ${shown[*]} ********"
        return 0
    fi
    "$@"
}

ask() {          # ask VAR "prompt" "default"
    local var="$1" prompt="$2" default="${3:-}" answer
    if [[ -n "$ASSUME_YES" ]]; then
        printf -v "$var" '%s' "${!var:-$default}"
        return
    fi
    if [[ -n "$default" ]]; then
        read -r -p "    $prompt [$default]: " answer
    else
        read -r -p "    $prompt: " answer
    fi
    printf -v "$var" '%s' "${answer:-$default}"
}

ask_secret() {
    local var="$1" prompt="$2" answer
    if [[ -n "$ASSUME_YES" ]]; then
        return
    fi
    read -r -s -p "    $prompt: " answer
    echo
    printf -v "$var" '%s' "$answer"
}

confirm() {      # confirm "question" [default y|n]
    local default="${2:-y}" answer
    [[ -n "$ASSUME_YES" ]] && [[ "$default" == "y" ]] && return 0
    [[ -n "$ASSUME_YES" ]] && return 1
    read -r -p "    $1 [$( [[ $default == y ]] && echo Y/n || echo y/N )] " answer
    answer="${answer:-$default}"
    [[ "$answer" =~ ^[Yy] ]]
}

# ---- (5.54) how far an upgrade is, for the pages ----------------------------
# During --upgrade zigmon restarts, and then nginx and PHP: the pages would say
# "not answering" right when they should say "being upgraded, wait". So each
# step is written to one small file beside the pages, which PHP reads from the
# disk without asking zigmon: $WEB_DIR/.upgrade.json - a dot name, which nginx
# never serves (location ~ /\. { deny all; }); root's, 0644, written to a
# temporary file and renamed over it, never half written. Nothing secret in it.
# Started by root's upgrade helper (deploy/zigmon_upgrade.py) the numbering
# goes on from the helper's own parts (ZIGMON_UPGRADE_PRE) and the end is the
# helper's to say; run by hand, this says "done" itself. A run that fails, is
# stopped with Ctrl-C or killed (INT, HUP, TERM) ends as "failed" from the
# EXIT trap - never "running" for ever. Writing it never fails an upgrade: a
# write that does not go is left out.
UPG_ON=""; UPG_ENDED=""; UPG_PART=0; UPG_PARTS=0; UPG_PRE=0; UPG_POST=0
UPG_ID=""; UPG_STARTED=0; UPG_FROM=""; UPG_BY=""; UPG_DOWN=false; UPG_WORDS=""

upgrade_text() {         # $1 made the inside of a JSON string: control characters a space, cut to $2 bytes
    local s=""
    s="$(printf '%s' "$1" | LC_ALL=C tr '\001-\037\177' ' ' | head -c "${2:-160}")" || true
    s="${s//\\/\\\\}"
    s="${s//\"/\\\"}"
    printf '%s' "$s"
}

upgrade_tell() {         # upgrade_tell running|done|failed "words" ["what went wrong"]
    [[ -n "$UPG_ON" ]] || return 0
    {
        local dir="$WEB_DIR" tmp=""
        [[ -d "$dir" && ! -L "$dir" ]] || return 0
        tmp="$(mktemp "$dir/.upgrade.json.XXXXXX" 2>/dev/null)" || return 0
        if printf '{"state":"%s","id":"%s","version":"%s","from":"%s","by":"%s","part":%d,"parts":%d,"words":"%s","started":%d,"at":%d,"said":"%s","downgrade":%s}\n' \
                "$1" "$UPG_ID" "$VERSION" "$UPG_FROM" "$(upgrade_text "$UPG_BY" 100)" "$UPG_PART" "$UPG_PARTS" \
                "$(upgrade_text "${2:-}" 160)" "$UPG_STARTED" "$(date +%s)" "$(upgrade_text "${3:-}" 400)" \
                "$UPG_DOWN" > "$tmp" 2>/dev/null \
            && chmod 0644 "$tmp" 2>/dev/null && mv -f "$tmp" "$dir/.upgrade.json" 2>/dev/null; then
            :
        else
            rm -f "$tmp" 2>/dev/null
        fi
    } || true
    return 0
}

upgrade_step() {         # from step(): one part more
    [[ -n "$UPG_ON" ]] || return 0
    UPG_PART=$((UPG_PART + 1))
    (( UPG_PART + UPG_POST <= UPG_PARTS )) || UPG_PARTS=$((UPG_PART + UPG_POST))
    UPG_WORDS="$1"
    upgrade_tell running "$1"
}

upgrade_parts_count() {  # the steps do_upgrade takes on this machine (step() calls; cli_gate adds its own)
    local n=12           # preflight, program, Python, systemd, helpers, clock, console, console at login,
                         # backup tools, starting, checking, what changed in deploy/
    if [[ -d "$SELINUX_ETC" ]] || command -v getenforce >/dev/null 2>&1; then n=$((n + 1)); fi
    if [[ -n "$WITH_WEB" && -d "$WEB_DIR" ]]; then n=$((n + 1)); fi                     # Dashboard files
    if [[ -n "$WITH_WEB" && -f /etc/php-fpm.d/www.conf ]]; then n=$((n + 1)); fi       # PHP
    printf '%d' "$n"
}

upgrade_watch() {        # upgrade_watch VERSION-BEFORE: from here on the pages follow it
    [[ -z "$DRY_RUN" ]] || return 0
    UPG_ID="$(printf '%s' "${ZIGMON_UPGRADE_ID:-}" | tr -cd 'A-Za-z0-9' | head -c 64)" || true
    [[ -n "$UPG_ID" ]] || UPG_ID="cli$(date +%s)$$"
    UPG_STARTED="${ZIGMON_UPGRADE_STARTED:-}"
    [[ "$UPG_STARTED" =~ ^[0-9]{1,12}$ ]] || UPG_STARTED="$(date +%s)"
    UPG_PRE="${ZIGMON_UPGRADE_PRE:-0}"; [[ "$UPG_PRE" =~ ^[0-9]{1,2}$ ]] || UPG_PRE=0
    UPG_POST="${ZIGMON_UPGRADE_POST:-0}"; [[ "$UPG_POST" =~ ^[0-9]{1,2}$ ]] || UPG_POST=0
    UPG_FROM="${ZIGMON_UPGRADE_FROM:-${1:-}}"
    [[ "$UPG_FROM" =~ ^[0-9]+(\.[0-9]+){1,3}$ ]] || UPG_FROM=""
    if [[ -n "${ZIGMON_UPGRADE_PAGES_BY:-}" ]]; then
        UPG_BY="$ZIGMON_UPGRADE_PAGES_BY"
    elif [[ -n "${ZIGMON_UPGRADE_FROM_PAGES:-}" ]]; then
        UPG_BY="${ZIGMON_UPGRADE_BY:-somebody} on the dashboard"
    else
        UPG_BY="${SUDO_USER:-root} on the command line"
    fi
    UPG_DOWN=false
    if [[ -n "${ZIGMON_UPGRADE_DOWNGRADE:-}" ]]; then
        UPG_DOWN=true
    elif [[ -n "$UPG_FROM" && "$UPG_FROM" != "$VERSION" ]] \
            && [[ "$(printf '%s\n%s\n' "$UPG_FROM" "$VERSION" | sort -V | head -n 1)" == "$VERSION" ]]; then
        UPG_DOWN=true    # by hand, to an older version than the one there
    fi
    UPG_PART=$UPG_PRE
    UPG_PARTS=$((UPG_PRE + $(upgrade_parts_count) + UPG_POST))
    UPG_ON="yes"
    trap 'upgrade_exit $?' EXIT
    trap 'exit 130' INT
    trap 'exit 129' HUP
    trap 'exit 143' TERM
    [[ "$UPG_PRE" -gt 0 ]] || upgrade_tell running "install.sh --upgrade starts"
}

upgrade_finish() {       # the last line of do_upgrade: done - unless root's helper says it
    [[ -n "$UPG_ON" && -z "$UPG_ENDED" ]] || return 0
    UPG_ENDED="yes"
    [[ "$UPG_POST" -gt 0 ]] || upgrade_tell done "zigmon $VERSION runs"
    return 0
}

upgrade_exit() {         # the EXIT trap: an end nobody said is a failure
    local rc="${1:-1}"
    [[ -n "$UPG_ON" && -z "$UPG_ENDED" ]] || return 0
    UPG_ENDED="yes"
    if [[ "$rc" == 0 ]]; then
        [[ "$UPG_POST" -gt 0 ]] || upgrade_tell done "zigmon $VERSION runs"
        return 0
    fi
    local how="exit $rc" said
    case "$rc" in
        130) how="stopped with Ctrl-C, exit 130" ;;
        129) how="its terminal went away, exit 129" ;;
        143) how="stopped by SIGTERM, exit 143" ;;
    esac
    said="install.sh --upgrade stopped ($how) at step $UPG_PART${UPG_WORDS:+ ($UPG_WORDS)}"
    if [[ "$UPG_POST" -gt 0 && "$rc" != 130 && "$rc" != 129 && "$rc" != 143 ]]; then
        # root's helper puts the version before back and then says how it ended
        upgrade_tell running "$said - root puts ${UPG_FROM:-the version before} back"
    elif [[ "$UPG_POST" -gt 0 ]]; then
        upgrade_tell failed "$UPG_WORDS" "$said"
    else
        upgrade_tell failed "$UPG_WORDS" "$said - what it said is on the command line it was run on; zigmon may be half put in, run it again"
    fi
    return 0
}
# ---- (5.54) end -------------------------------------------------------------

# ---- one upgrade at a time --------------------------------------------------
# root's upgrade helper (deploy/zigmon_upgrade.py) holds an flock on this file
# for the whole of an upgrade or a downgrade; --upgrade run by hand takes the
# same one before it does anything (before the pages are told), and is refused
# while another upgrade holds it. Run by the helper (ZIGMON_UPGRADE_LOCK_HELD,
# or ZIGMON_UPGRADE_FROM_PAGES from a helper older than the lock) it takes
# nothing: its helper holds it. Held on fd 9 until this ends - an flock goes
# with the last process that has it open, also when it is killed, so nothing
# is left to go stale. Without flock (util-linux) it goes on as it always did.
UPG_LOCK_FILE="${ZIGMON_UPGRADE_LOCK:-${ZIGMON_ROOT_OWN:-/var/lib/zigmon-root}/upgrade.lock}"

upgrade_lock_words() {   # upgrade_lock_words FILE: why this one is not started, from what the holder wrote
    local words=""
    words="$(python3 -I - "$1" 2>/dev/null <<'LOCKWORDS'
import json, re, sys, time
try:
    with open(sys.argv[1], 'rb') as f:
        info = json.loads(f.read(4096).decode('utf-8', 'replace') or '{}')
except Exception:
    info = {}
info = info if isinstance(info, dict) else {}
down = info.get('downgrade') is True
bits = []
v = str(info.get('version') or '')
if re.match(r'^[0-9]+(\.[0-9]+){2,3}$', v):
    bits.append(('back to %s' if down else 'to %s') % v)
try:
    bits.append('started %s' % time.strftime('%H:%M', time.localtime(float(info['started']))))
except Exception:
    pass
by = re.sub(r'[\x00-\x1f\x7f]+', ' ', str(info.get('by') or '')).strip()[:100]
if by:
    if bits:
        bits[-1] += ' by %s' % by
    else:
        bits.append('by %s' % by)
print('another %s is running%s - this one was not started'
      % ('downgrade' if down else 'upgrade', (' (%s)' % ', '.join(bits)) if bits else ''))
LOCKWORDS
)" || true
    printf '%s' "${words:-another upgrade is running - this one was not started}"
}

upgrade_lock() {         # upgrade_lock VERSION-BEFORE: the first thing --upgrade does
    [[ -z "$DRY_RUN" ]] || return 0
    if [[ -n "${ZIGMON_UPGRADE_LOCK_HELD:-}" || -n "${ZIGMON_UPGRADE_FROM_PAGES:-}" ]]; then
        return 0         # root's helper runs this and holds the lock itself
    fi
    if ! command -v flock >/dev/null 2>&1; then
        warn "flock (util-linux) is not on this machine: nothing keeps another upgrade from running at the same time - going on"
        return 0
    fi
    local dir rc=0
    dir="$(dirname "$UPG_LOCK_FILE")"
    if [[ ! -d "$dir" ]] && ! install -d -m 700 "$dir" 2>/dev/null; then
        warn "could not make $dir for the upgrade lock - going on without it"
        return 0
    fi
    if [[ -L "$UPG_LOCK_FILE" ]] || ! { exec 9<>"$UPG_LOCK_FILE"; } 2>/dev/null; then
        warn "could not open the upgrade lock $UPG_LOCK_FILE - going on without it"
        return 0
    fi
    flock -n 9 || rc=$?
    if [[ $rc -eq 1 ]]; then
        local words
        words="$(upgrade_lock_words "$UPG_LOCK_FILE")"
        exec 9>&-
        fail "$words"
    elif [[ $rc -ne 0 ]]; then
        exec 9>&-
        warn "could not take the upgrade lock $UPG_LOCK_FILE (flock said $rc) - going on without it"
        return 0
    fi
    # held: what a second one is told (written whole over the old words; the
    # lock is on fd 9, which this does not close)
    local by="${SUDO_USER:-root} on the command line (install.sh --upgrade)" down=false
    if [[ -n "${1:-}" && "$1" != "$VERSION" ]] \
            && [[ "$(printf '%s\n%s\n' "$1" "$VERSION" | sort -V | head -n 1)" == "$VERSION" ]]; then
        down=true
    fi
    printf '{"what":"install.sh","by":"%s","version":"%s","from":"%s","downgrade":%s,"started":%d,"pid":%d}\n' \
        "$(upgrade_text "$by" 100)" "$VERSION" "$(upgrade_text "${1:-}" 20)" "$down" "$(date +%s)" "$$" \
        > "$UPG_LOCK_FILE" 2>/dev/null || true
    return 0
}
# ---- one upgrade at a time: end ---------------------------------------------

usage() {
    cat <<EOF
zigmon installer $VERSION — AlmaLinux 9

Usage: sudo ./install.sh [options]

  --mqtt-host HOST        broker address (default 127.0.0.1)
  --mqtt-port PORT        broker port (default 1883, or 8883 with --mqtt-tls)
  --mqtt-user NAME        broker account for the daemon (default zigmon)
  --mqtt-password PASS    its password
  --mqtt-tls              connect with TLS
  --mqtt-ca FILE          CA file that verifies the broker (with --mqtt-tls)
  --create-mqtt-user      create the account in the local mosquitto (passwd + ACL)
  --base-topic TOPIC      Zigbee2MQTT base topic (default zigbee2mqtt)
  --pin PIN               not used since 5.19 (the dashboard signs in by name and password);
                          with --yes still the password for --htpasswd
  --server-name HOST      hostname of the dashboard (default mqtt.falco81.net)
  --allow CIDR[,CIDR]     subnets allowed to open the dashboard
  --cert FILE --key FILE  certificate and key already in $CERT_DIR (default server.pem / server.key)
  --ca FILE               issuer chain, for OCSP (default server.ca)
  --htpasswd USER         also protect the dashboard with a password for USER
  --sensor-listen [PORT]  accept webhook pushes from battery Shelly sensors (default port 8088)
  --no-web                the daemon only, without nginx or the dashboard
  --source DIR            where the project files are (default: beside this script)
  -y, --yes               take defaults, ask nothing
  --dry-run               print every command it would run, change nothing
  --upgrade               replace the program files and restart, touching nothing else
  --uninstall             remove the service and dashboard, keep the history
  --keep-php              leave PHP as it is (by default it is brought to 8.3.36 or newer)
  --keep-python           leave the daemon on the Python it runs on (by default it moves
                          to Python 3.14: the repositories' own, else built from python.org)
  --no-python-build       never build Python here: the newest the repositories offer
  -h, --help              this text
EOF
}

# ---------------------------------------------------------------------------
# Arguments
# ---------------------------------------------------------------------------
while [[ $# -gt 0 ]]; do
    case "$1" in
        --mqtt-host)      MQTT_HOST="$2"; shift 2 ;;
        --mqtt-port)      MQTT_PORT="$2"; shift 2 ;;
        --mqtt-user)      MQTT_USER="$2"; shift 2 ;;
        --mqtt-password)  MQTT_PASSWORD="$2"; shift 2 ;;
        --mqtt-tls)       MQTT_TLS="yes"; shift ;;
        --mqtt-ca)        MQTT_CA="$2"; shift 2 ;;
        --create-mqtt-user) CREATE_MQTT_USER="yes"; shift ;;
        --base-topic)     BASE_TOPIC="$2"; shift 2 ;;
        --pin)            PIN="$2"; shift 2 ;;
        --server-name)    SERVER_NAME="$2"; shift 2 ;;
        --allow)          ALLOW_FROM="$2"; shift 2 ;;
        --cert)           CERT_FILE="$2"; shift 2 ;;
        --key)            KEY_FILE="$2"; shift 2 ;;
        --ca)             CA_FILE="$2"; shift 2 ;;
        --htpasswd)       HTPASSWD_USER="$2"; shift 2 ;;
        --sensor-listen)  SENSOR_LISTEN="yes"; if [[ "${2:-}" =~ ^[0-9]+$ ]]; then SENSOR_PORT="$2"; shift; fi; shift ;;
        --no-web)         WITH_WEB=""; shift ;;
        --source)         SOURCE_DIR="$2"; shift 2 ;;
        -y|--yes)         ASSUME_YES="yes"; shift ;;
        --dry-run)        DRY_RUN="yes"; shift ;;
        --upgrade)        DO_UPGRADE="yes"; shift ;;
        --uninstall)      DO_UNINSTALL="yes"; shift ;;
        --keep-php)       KEEP_PHP="yes"; shift ;;
        --keep-python)    KEEP_PYTHON="yes"; shift ;;
        --no-python-build) NO_PYTHON_BUILD="yes"; shift ;;
        -h|--help)        usage; exit 0 ;;
        *)                fail "unknown option $1 (see --help)" ;;
    esac
done

# ---------------------------------------------------------------------------
# Preflight
# ---------------------------------------------------------------------------
# The nginx site file has had two names over time; on an existing machine use
# whichever is there, so upgrades and uninstalls edit the file nginx really reads.
resolve_nginx_conf() {
    local candidate
    for candidate in "$NGINX_CONF" /etc/nginx/conf.d/nginx-zigmon.conf /etc/nginx/conf.d/zigmon.conf; do
        if [[ -f "$candidate" ]]; then NGINX_CONF="$candidate"; return; fi
    done
}

preflight() {
    resolve_nginx_conf
    step "Checking the machine"
    [[ $EUID -eq 0 ]] || fail "run this as root (sudo ./install.sh)"
    if [[ -f /etc/os-release ]]; then
        # Read in a subshell (5.44.2): /etc/os-release has a VERSION of its own
        # ("9.8 (Olive Jaguar)"), and sourced here it took the place of this
        # installer's - /etc/zigmon-system.json then said the root parts were
        # zigmon 9.8's, and the dashboard that they were from before it
        local os_id os_pretty
        os_id="$(. /etc/os-release 2>/dev/null; printf '%s' "${ID:-}")"
        os_pretty="$(. /etc/os-release 2>/dev/null; printf '%s' "${PRETTY_NAME:-}")"
        case "$os_id" in
            almalinux|rocky|rhel|centos) good "$os_pretty" ;;
            *) warn "written for AlmaLinux 9; this is ${os_pretty:-unknown}. Continuing anyway." ;;
        esac
    fi
    local f
    for f in zigmon.py deploy/zigmon.service deploy/config.json deploy/zigmon.logrotate; do
        [[ -f "$SOURCE_DIR/$f" ]] || fail "missing $SOURCE_DIR/$f — run the installer from the project folder"
    done
    if [[ -n "$WITH_WEB" ]]; then
        for f in web/index.php web/zigmon-api.php web/favicon.svg web/esptool.js web/deck-render.js deploy/nginx-zigmon.conf; do
            [[ -f "$SOURCE_DIR/$f" ]] || fail "missing $SOURCE_DIR/$f"
        done
    fi
    good "project files found in $SOURCE_DIR"
    command -v python3 >/dev/null || warn "python3 not found yet; it will be installed"
    if command -v getenforce >/dev/null; then
        note "SELinux: $(getenforce)"
    fi
}

# ---------------------------------------------------------------------------
# Questions
# ---------------------------------------------------------------------------
gather_answers() {
    step "The broker"
    say "The daemon subscribes to the MQTT broker Zigbee2MQTT publishes to."
    ask MQTT_HOST "Broker address" "$MQTT_HOST"
    if [[ -z "$MQTT_TLS" ]] && [[ -z "$ASSUME_YES" ]]; then
        if confirm "Connect with TLS? (plain is fine when the broker is on this machine)" n; then
            MQTT_TLS="yes"
        fi
    fi
    if [[ -n "$MQTT_TLS" ]]; then
        [[ -n "$MQTT_PORT" ]] || MQTT_PORT="8883"
        ask MQTT_PORT "Broker port" "$MQTT_PORT"
        ask MQTT_CA "CA file to verify the broker (empty = no verification)" "${MQTT_CA:-$CERT_DIR/server.ca}"
    else
        [[ -n "$MQTT_PORT" ]] || MQTT_PORT="1883"
        ask MQTT_PORT "Broker port" "$MQTT_PORT"
    fi
    ask BASE_TOPIC "Zigbee2MQTT base topic" "$BASE_TOPIC"
    ask MQTT_USER "Broker account for the daemon" "$MQTT_USER"
    if [[ -z "$MQTT_PASSWORD" ]]; then
        if [[ -n "$ASSUME_YES" ]]; then
            MQTT_PASSWORD="$(tr -dc 'A-Za-z0-9' </dev/urandom | head -c 20)"
            note "generated a random broker password"
        else
            ask_secret MQTT_PASSWORD "Its password (empty = generate one)"
            if [[ -z "$MQTT_PASSWORD" ]]; then
                MQTT_PASSWORD="$(tr -dc 'A-Za-z0-9' </dev/urandom | head -c 20)"
                note "generated a random broker password"
            fi
        fi
    fi
    if [[ -z "$CREATE_MQTT_USER" ]] && [[ -f /etc/mosquitto/passwd ]] \
       && [[ "$MQTT_HOST" =~ ^(127\.0\.0\.1|localhost|::1)$ || "$MQTT_HOST" == "$(hostname -f 2>/dev/null)" ]]; then
        if confirm "Create the account \"$MQTT_USER\" in the local mosquitto (passwd + ACL)?" y; then
            CREATE_MQTT_USER="yes"
        fi
    fi

    step "The dashboard"
    # 5.19: no PIN to ask for - the dashboard signs people in by name and
    # password; the first account, admin, is made when the daemon starts
    if [[ -n "$WITH_WEB" ]]; then
        ask SERVER_NAME "Hostname" "$SERVER_NAME"
        if [[ -z "$ALLOW_FROM" ]]; then
            local guess
            guess="$( (ip -4 route show 2>/dev/null || true) | awk '/proto kernel/ && /src/ {print $1}' | paste -sd, - || true)"
            ask ALLOW_FROM "Subnets allowed to open it (comma separated)" "${guess:-192.168.0.0/16}"
        fi
        if [[ -z "$HTPASSWD_USER" ]] && [[ -z "$ASSUME_YES" ]]; then
            if confirm "Also require a username and password in the browser?" n; then
                ask HTPASSWD_USER "Username" "admin"
            fi
        fi
    fi
}

# ---------------------------------------------------------------------------
# Steps
# ---------------------------------------------------------------------------
install_packages() {
    step "Packages"
    local wanted=(python3 python3-paho-mqtt sqlite)
    [[ -n "$WITH_WEB" ]] && wanted+=(nginx php-fpm php-opcache httpd-tools)
    if ! rpm -q epel-release >/dev/null 2>&1; then
        say "python3-paho-mqtt comes from EPEL"
        run dnf install -y epel-release >/dev/null || fail "could not enable EPEL"
    fi
    local missing=() package
    for package in "${wanted[@]}"; do
        rpm -q "$package" >/dev/null 2>&1 || missing+=("$package")
    done
    if [[ ${#missing[@]} -eq 0 ]]; then
        good "everything needed is already installed"
        return
    fi
    say "installing: ${missing[*]}"
    if [[ -n "$DRY_RUN" ]]; then
        note "[would run] dnf install -y ${missing[*]}"
        return
    fi
    dnf install -y "${missing[@]}" >/dev/null || fail "package installation failed"
    good "installed"
}

# The backups to other machines (5.21) reach SFTP and SCP servers with
# OpenSSH's own programs and SMB shares with smbclient. Neither is needed for
# anything else, so neither stops the install: missing, the page says which
# kinds cannot be used here, and FTP and FTPS (Python's own) still can.
install_backup_tools() {
    step "Tools for the backups to other machines"
    local wanted=(openssh-clients samba-client) missing=() package
    for package in "${wanted[@]}"; do
        rpm -q "$package" >/dev/null 2>&1 || missing+=("$package")
    done
    if [[ ${#missing[@]} -eq 0 ]]; then
        good "ssh, sftp, scp and smbclient are there"
        return 0
    fi
    if [[ -n "$DRY_RUN" ]]; then
        note "[would run] dnf install -y ${missing[*]}"
        return 0
    fi
    if dnf install -y -q "${missing[@]}" >/dev/null 2>&1; then
        good "installed: ${missing[*]}"
    else
        warn "could not install ${missing[*]}: backups to SFTP, SCP or SMB servers will not work until they are (FTP and FTPS do)"
    fi
}

create_user() {
    step "Service user"
    if id "$SERVICE_USER" >/dev/null 2>&1; then
        good "user $SERVICE_USER already exists"
    else
        run useradd --system --home-dir /var/lib/zigmon --no-create-home \
            --shell /sbin/nologin --comment "zigmon daemon" "$SERVICE_USER"
        good "created $SERVICE_USER"
    fi
    if [[ -n "$WITH_WEB" ]] && id nginx >/dev/null 2>&1; then
        # nginx (and php-fpm running as nginx) must read the API token, which
        # is 0640 owned by zigmon; group membership is how.
        if id -nG nginx | tr ' ' '\n' | grep -qx "$SERVICE_USER"; then
            good "nginx is already in the $SERVICE_USER group"
        else
            run usermod -aG "$SERVICE_USER" nginx
            good "added nginx to the $SERVICE_USER group"
        fi
    fi
}

install_program() {
    step "Program files"
    run install -d -m 755 "$LIB_DIR"
    put_whole 755 "$SOURCE_DIR/zigmon.py" "$LIB_DIR/zigmon.py"
    for doc in README.md INSTALL.md; do
        [[ -f "$SOURCE_DIR/$doc" ]] && run install -m 644 "$SOURCE_DIR/$doc" "$LIB_DIR/$doc"
    done
    run ln -sfn "$LIB_DIR/zigmon.py" "$BIN_LINK"
    good "$LIB_DIR/zigmon.py, command \"zigmon\""
    install_notifier_app
    install_streamdeck_plugin
    install_deck_render
    if [[ -z "$DRY_RUN" ]]; then
        python3 -c 'import paho.mqtt.client' 2>/dev/null || fail "python3-paho-mqtt is not importable; dnf install -y python3-paho-mqtt"
    fi
}

# (5.57) ZIGMon Notifier, the Windows tray app: the exe, its manifest and the
# manifest's signature by a release key, from windows/dist into $LIB_DIR/notifier,
# where the daemon hands them to the dashboard's administrator and to the app
# updating itself. All three or none: a package without them leaves nothing of an
# older one behind, so a stale app is never offered.
NOTIFIER_FILES=(ZigmonNotifier.exe notifier.json notifier.json.sig)
install_notifier_app() {
    local dest="$LIB_DIR/notifier" f all="yes"
    for f in "${NOTIFIER_FILES[@]}"; do
        [[ -f "$SOURCE_DIR/windows/dist/$f" ]] || all=""
    done
    if [[ -n "$all" ]]; then
        run install -d -m 755 "$dest"
        for f in "${NOTIFIER_FILES[@]}"; do
            run install -m 644 "$SOURCE_DIR/windows/dist/$f" "$dest/$f"
        done
        good "$dest: ZIGMon Notifier $(sed -n 's/.*"version":"\([0-9.]*\)".*/\1/p' "$SOURCE_DIR/windows/dist/notifier.json" | head -n1)"
    elif [[ -d "$dest" ]]; then
        for f in "${NOTIFIER_FILES[@]}"; do
            [[ -e "$dest/$f" ]] && run rm -f "$dest/$f"
        done
        note "this package carries no desktop app: none is offered from $dest"
    fi
    return 0
}

# (5.59) ZIGMon for Stream Deck, the Elgato plugin for Windows: the .streamDeckPlugin, its
# manifest and the manifest's signature by a release key, from streamdeck/dist into
# $LIB_DIR/streamdeck, where the daemon hands them to the dashboard's administrator and to
# the plugin updating itself. A package without them takes the old ones away.
STREAMDECK_FILES=(com.zigmon.streamdeck.streamDeckPlugin plugin.json plugin.json.sig)
install_streamdeck_plugin() {
    local dest="$LIB_DIR/streamdeck" f all="yes"
    for f in "${STREAMDECK_FILES[@]}"; do
        [[ -f "$SOURCE_DIR/streamdeck/dist/$f" ]] || all=""
    done
    if [[ -n "$all" ]]; then
        run install -d -m 755 "$dest"
        for f in "${STREAMDECK_FILES[@]}"; do
            run install -m 644 "$SOURCE_DIR/streamdeck/dist/$f" "$dest/$f"
        done
        good "$dest: ZIGMon for Stream Deck $(sed -n 's/.*"version":"\([0-9.]*\)".*/\1/p' "$SOURCE_DIR/streamdeck/dist/plugin.json" | head -n1)"
    elif [[ -d "$dest" ]]; then
        for f in "${STREAMDECK_FILES[@]}"; do
            [[ -e "$dest/$f" ]] && run rm -f "$dest/$f"
        done
        note "this package carries no Stream Deck plugin: none is offered from $dest"
    fi
    return 0
}

# (esp32 PROTOCOL.md 25.4) The gateways' deck tiles drawn exactly as the Stream Deck plugin draws its keys: the
# plugin's drawing as a Node.js helper (deckrender/helper.mjs), resvg for this machine (deckrender/resvg/*.node, vendored:
# nothing is fetched here) and the font it draws with (deckrender/fonts). Into $LIB_DIR/deckrender, whole: what an older
# package left there goes. Node.js itself comes from install_nodejs; without it the gateways draw their tiles themselves.
install_deck_render() {
    local src="$SOURCE_DIR/deckrender" dest="$LIB_DIR/deckrender" f
    if [[ ! -f "$src/helper.mjs" ]]; then
        [[ -d "$dest" ]] && run rm -rf "$dest"
        note "this package carries no deck tile drawing: the gateways draw their tiles their own way"
        return 0
    fi
    run rm -rf "$dest.zigmon-new"
    run install -d -m 755 "$dest.zigmon-new" "$dest.zigmon-new/fonts" "$dest.zigmon-new/resvg"
    run install -m 644 "$src/helper.mjs" "$dest.zigmon-new/helper.mjs"
    for f in "$src"/fonts/*; do [[ -f "$f" ]] && run install -m 644 "$f" "$dest.zigmon-new/fonts/"; done
    for f in "$src"/resvg/*; do [[ -f "$f" ]] && run install -m 644 "$f" "$dest.zigmon-new/resvg/"; done
    run rm -rf "$dest"
    run mv "$dest.zigmon-new" "$dest"
    good "$dest: the deck tiles' Stream Deck drawing"
    return 0
}

# Node.js 18 or newer for the deck tile helper above: from AlmaLinux 9's AppStream (the nodejs:20 module stream; the
# plain nodejs of EL 9.0 is 16). Not needed for anything else, so never a reason to stop: without it ZIGMon says so in
# the gateway's Deck section and the gateways draw their tiles their own way.
install_nodejs() {
    step "Node.js (the deck tiles drawn as the Stream Deck's keys)"
    local have major
    have="$(command -v node 2>/dev/null || true)"
    if [[ -n "$have" ]]; then
        major="$(node --version 2>/dev/null | sed -n 's/^v\([0-9]*\).*/\1/p')"
        if [[ -n "$major" ]] && (( major >= 18 )); then
            good "Node.js $(node --version) is there"
            return 0
        fi
        warn "Node.js $(node --version 2>/dev/null) is too old for the deck tiles (18 or newer)"
    fi
    local missing=()
    rpm -q nodejs >/dev/null 2>&1 && [[ -n "$have" ]] || missing+=(nodejs)
    if [[ -n "$DRY_RUN" ]]; then
        note "[would run] dnf module enable -y nodejs:20"
        note "[would run] dnf install -y ${missing[*]:-nodejs} (or dnf distro-sync nodejs)"
        return 0
    fi
    dnf -y -q module reset nodejs >/dev/null 2>&1 || true
    dnf -y -q module enable nodejs:20 >/dev/null 2>&1 || true
    if [[ ${#missing[@]} -gt 0 ]]; then
        dnf install -y -q "${missing[@]}" >/dev/null 2>&1 || true
    else
        dnf -y -q distro-sync nodejs >/dev/null 2>&1 || true
    fi
    major="$(node --version 2>/dev/null | sed -n 's/^v\([0-9]*\).*/\1/p')"
    if [[ -n "$major" ]] && (( major >= 18 )); then
        good "Node.js $(node --version) installed"
    else
        warn "Node.js 18 or newer could not be installed: the gateways draw their deck tiles their own way (dnf module enable nodejs:20 && dnf install nodejs)"
    fi
    return 0
}

write_config() {
    step "Configuration"
    run install -d -m 750 -o root -g "$SERVICE_USER" "$CONFIG_DIR"
    if [[ -f "$CONFIG_FILE" ]] && [[ -n "$DO_UPGRADE" ]]; then
        good "keeping the existing $CONFIG_FILE"
        return
    fi
    if [[ -f "$CONFIG_FILE" ]]; then
        run cp -a "$CONFIG_FILE" "$CONFIG_FILE.bak"
        note "the previous configuration is in $CONFIG_FILE.bak"
    fi
    local tls_json="false" ca_json="\"\"" pin_json="\"\""
    [[ -n "$MQTT_TLS" ]] && tls_json="true"
    [[ -n "$MQTT_CA" ]] && ca_json="$(printf '%s' "$MQTT_CA" | python3 -c 'import json,sys; print(json.dumps(sys.stdin.read()))')"
    [[ -n "$PIN" ]] && pin_json="$(printf '%s' "$PIN" | python3 -c 'import json,sys; print(json.dumps(sys.stdin.read()))')"
    local pw_json user_json host_json topic_json
    pw_json="$(printf '%s' "$MQTT_PASSWORD" | python3 -c 'import json,sys; print(json.dumps(sys.stdin.read()))')"
    user_json="$(printf '%s' "$MQTT_USER" | python3 -c 'import json,sys; print(json.dumps(sys.stdin.read()))')"
    host_json="$(printf '%s' "$MQTT_HOST" | python3 -c 'import json,sys; print(json.dumps(sys.stdin.read()))')"
    topic_json="$(printf '%s' "$BASE_TOPIC" | python3 -c 'import json,sys; print(json.dumps(sys.stdin.read()))')"
    if [[ -n "$DRY_RUN" ]]; then
        note "[would write] $CONFIG_FILE (broker $MQTT_HOST:$MQTT_PORT as $MQTT_USER, topic $BASE_TOPIC)"
        return
    fi
    # (5.44.1) made under umask 077: a new file came out 0644 with the broker
    # password in it, readable by every account on the machine until the
    # chmod below narrowed it (an existing one keeps its own mode)
    ( umask 077
    python3 - "$SOURCE_DIR/deploy/config.json" "$CONFIG_FILE" <<EOF
import json, sys
cfg = json.load(open(sys.argv[1]))
cfg.update({
    "mqtt_host": $host_json, "mqtt_port": int("$MQTT_PORT"), "mqtt_username": $user_json,
    "mqtt_password": $pw_json, "mqtt_tls": $tls_json, "mqtt_ca": $ca_json,
    "base_topic": $topic_json, "pin": $pin_json,
    "sensor_listen": $( [[ -n "$SENSOR_LISTEN" ]] && echo true || echo false ),
    "sensor_listen_port": int("$SENSOR_PORT"),
})
json.dump(cfg, open(sys.argv[2], "w"), indent=2)
open(sys.argv[2], "a").write("\n")
EOF
    )
    chown root:"$SERVICE_USER" "$CONFIG_FILE"
    chmod 640 "$CONFIG_FILE"
    good "$CONFIG_FILE (root:$SERVICE_USER 640 — it holds the broker password)"
}

create_mqtt_user() {
    [[ -n "$CREATE_MQTT_USER" ]] || return 0
    step "Broker account"
    command -v mosquitto_passwd >/dev/null || { warn "mosquitto_passwd not found; create the account by hand"; return; }
    local passwd_file="/etc/mosquitto/passwd" acl_file="/etc/mosquitto/acl"
    run_quietly mosquitto_passwd -b "$passwd_file" "$MQTT_USER" "$MQTT_PASSWORD" 2>/dev/null \
        || fail "mosquitto_passwd failed"
    good "account $MQTT_USER in $passwd_file"
    if [[ -f "$acl_file" ]]; then
        if grep -q "^user $MQTT_USER\$" "$acl_file"; then
            good "an ACL block for $MQTT_USER already exists; leaving it"
        elif [[ -z "$DRY_RUN" ]]; then
            # The file must end with a newline before we append, or the new
            # block glues itself to the last line and mosquitto refuses to start.
            [[ -z "$(tail -c1 "$acl_file")" ]] || echo >> "$acl_file"
            cat >> "$acl_file" <<EOF

user $MQTT_USER
topic read $BASE_TOPIC/#
topic write $BASE_TOPIC/bridge/request/#
topic read shellies/#
EOF
            good "ACL block added to $acl_file (read $BASE_TOPIC/#, write bridge/request/#)"
        else
            note "[would append] an ACL block for $MQTT_USER to $acl_file"
        fi
    else
        note "no $acl_file — the account has full access unless you add one"
    fi
    # zigmon reads the ACL to tell you what is missing from it (Control ->
    # System -> What the broker must allow). One read is all it needs, and
    # mosquitto keeps the file to itself, so ask for that read explicitly.
    if [[ -f "$acl_file" && -z "$DRY_RUN" ]]; then
        if sudo -u "$SERVICE_USER" test -r "$acl_file" 2>/dev/null; then
            good "$SERVICE_USER can read $acl_file (the ACL check works)"
        elif command -v setfacl >/dev/null && setfacl -m "u:$SERVICE_USER:r" "$acl_file" 2>/dev/null; then
            good "$SERVICE_USER may now read $acl_file (setfacl)"
        elif chgrp mosquitto "$acl_file" 2>/dev/null && chmod 640 "$acl_file" 2>/dev/null \
             && usermod -aG mosquitto "$SERVICE_USER" 2>/dev/null; then
            good "$SERVICE_USER added to the mosquitto group; $acl_file is 640"
        else
            note "$SERVICE_USER cannot read $acl_file — the ACL check will say so; setfacl -m u:$SERVICE_USER:r $acl_file fixes it"
        fi
    fi
    if [[ -z "$DRY_RUN" ]]; then
        systemctl restart mosquitto 2>/dev/null && good "mosquitto restarted" || warn "could not restart mosquitto"
    fi
}

# "Add them for me" writes the missing lines into the broker's ACL and then
# asks mosquitto to read the file again. A HUP is the polite way, but one
# user may not signal another's process, so systemd is asked instead - and
# this is the one line that lets it. An upgrade needs it as much as a fresh
# install: the first time round it was written only on a fresh install, and
# nobody upgrading ever got it.
allow_broker_reload() {
    [[ -n "$DRY_RUN" ]] && return 0
    command -v systemctl >/dev/null || return 0
    local sudoers=/etc/sudoers.d/zigmon
    local line="$SERVICE_USER ALL=(root) NOPASSWD: /usr/bin/systemctl kill -s HUP mosquitto"
    if [[ -f "$sudoers" ]] && grep -qF "$line" "$sudoers" 2>/dev/null; then
        good "$SERVICE_USER may already ask systemd to reload mosquitto"
        return 0
    fi
    if printf '%s\n' "$line" > "$sudoers" 2>/dev/null && chmod 440 "$sudoers" 2>/dev/null; then
        if command -v visudo >/dev/null && ! visudo -cf "$sudoers" >/dev/null 2>&1; then
            rm -f "$sudoers"
            note "$sudoers was not accepted by visudo and has been removed"
            return 0
        fi
        good "$SERVICE_USER may ask systemd to reload mosquitto ($sudoers)"
    else
        note "could not write $sudoers - after mending the ACL, reload mosquitto yourself"
    fi
}

# What the dashboard may ask of root (5.18): the certificate, who may reach
# which page, the firewall, a backup of the whole installation, and a new
# version. The daemon cannot do any of it - it runs as $SERVICE_USER under
# ProtectSystem=strict - so it lays a request down under /var/lib/zigmon and a
# path unit starts a helper of root's, which checks every value and does that
# one thing. The release keys are the ones a new version from the dashboard
# must be signed by; only root, and only this script, puts them there.
install_helpers() {
    step "What the dashboard may ask of root"
    put_whole 755 "$SOURCE_DIR/deploy/zigmon_root.py" "$LIB_DIR/zigmon_root.py"
    put_whole 755 "$SOURCE_DIR/deploy/zigmon_upgrade.py" "$LIB_DIR/zigmon_upgrade.py"
    run install -d -m 755 "$LIB_DIR/release-keys"
    local k u
    for k in "$SOURCE_DIR"/deploy/release-keys/*.pub; do
        [[ -f "$k" ]] && run install -m 644 "$k" "$LIB_DIR/release-keys/"
    done
    for u in zigmon-root.path zigmon-root.service zigmon-upgrade.path zigmon-upgrade.service; do
        put_whole 644 "$SOURCE_DIR/deploy/$u" "/etc/systemd/system/$u"
    done
    run install -d -m 750 -o "$SERVICE_USER" -g "$SERVICE_USER" /var/lib/zigmon
    run install -d -m 750 -o "$SERVICE_USER" -g "$SERVICE_USER" /var/lib/zigmon/root \
        /var/lib/zigmon/root/in /var/lib/zigmon/root/out /var/lib/zigmon/upgrade
    # root's own: the kept backups of the whole installation (they hold the
    # certificate's key and every password) and the key they are sealed with
    run install -d -m 700 /var/lib/zigmon-root /var/backups/zigmon
    run systemctl daemon-reload
    # a unit stopped by the old limit on how often it starts stays stopped
    # until told otherwise: told here, so an upgrade mends it
    run systemctl reset-failed zigmon-root.service zigmon-root.path zigmon-upgrade.service \
        zigmon-upgrade.path 2>/dev/null || true
    run systemctl enable --now zigmon-root.path zigmon-upgrade.path
    # a path unit reads what it watches when it starts: the network and the
    # clock (5.21) are asked in files of their own, which an old one ignores
    run systemctl restart zigmon-root.path
    good "zigmon_root.py and zigmon_upgrade.py, started by zigmon-root.path and zigmon-upgrade.path"
}

install_time_tools() {
    # The clock every schedule, sunrise scene and one-tap code of the house
    # runs on (5.21): chrony keeps it, and the dashboard's Time section sets
    # its servers. systemd-timesyncd and chronyd would fight over it.
    step "The clock"
    if ! command -v chronyc >/dev/null 2>&1; then
        if [[ -n "$DRY_RUN" ]]; then
            note "[would run] dnf install -y chrony"
        else
            dnf install -y chrony >/dev/null || { warn "chrony could not be installed - the Time section reads nothing"; return; }
        fi
    fi
    if systemctl is-active --quiet systemd-timesyncd 2>/dev/null; then
        run systemctl disable --now systemd-timesyncd
    fi
    run systemctl enable --now chronyd
    run timedatectl set-ntp true || true
    grep -Eq '^(server|pool) ' /etc/chrony.conf 2>/dev/null \
        || warn "/etc/chrony.conf names no time server - set some under Control - Time"
    command -v nmcli >/dev/null 2>&1 \
        || note "NetworkManager (nmcli) is not here: the Network section can only show the network, not change it"
    good "chronyd keeps the clock"
}

install_service() {
    step "systemd"
    put_whole 644 "$SOURCE_DIR/deploy/zigmon.service" "$UNIT_FILE"
    [[ -n "$DRY_RUN" ]] || python_point_at "$ZIGMON_PY"   # 5.31: the Python ensure_python chose
    run install -m 644 "$SOURCE_DIR/deploy/zigmon.logrotate" "$LOGROTATE_FILE"
    run install -d -m 750 -o "$SERVICE_USER" -g "$SERVICE_USER" /var/lib/zigmon /var/log/zigmon
    run systemctl daemon-reload
    good "$UNIT_FILE and $LOGROTATE_FILE"
}

# The zigmon console at login (5.21): root signing in at the machine's own
# screen or over SSH lands in `zigmon --console`; q leaves it for the shell. On
# unless switched off (`zigmon --console-at-login off`), which an upgrade
# leaves as it is. The switch is kept in /etc itself, where only root writes -
# not in /etc/zigmon, whose group is the service's: a flag the service could
# replace would be a link or a pipe for root's login to follow.
# The machine's own screen (5.38.1, otp 1.0.210). systemd's rc-local
# generator says "/etc/rc.d/rc.local is not marked executable, skipping" at
# every daemon-reload - an install, an upgrade, every dnf update of a package
# with units - and, as generators write to the kernel's log, the kernel
# prints it on the console wherever its console level lets warnings through
# (a kernel booted without quiet, or with loglevel=7): bursts of it over the
# zigmon console at login on tty1. Only errors on the console, then - RHEL's
# own 4 4 1 7; everything is still in journalctl -k. A kernel.printk set by
# the administrator anywhere else is theirs and left alone.
SYSCTL_DIR="${SYSCTL_DIR:-/etc/sysctl.d}"
SYSCTL_CONF="${SYSCTL_CONF:-/etc/sysctl.conf}"
CONSOLE_SYSCTL="$SYSCTL_DIR/80-zigmon-console.conf"

console_quiet() {
    step "The machine's console"
    local own
    own="$(grep -ls '^[[:space:]]*kernel\.printk' "$SYSCTL_DIR"/*.conf "$SYSCTL_CONF" 2>/dev/null \
           | grep -vx "$CONSOLE_SYSCTL" || true)"
    if [[ -n "$own" ]]; then
        good "kernel.printk is set by hand ($(echo $own)): left as it is"
        return 0
    fi
    if [[ -n "$DRY_RUN" ]]; then note "[would write] $CONSOLE_SYSCTL: kernel.printk = 4 4 1 7"; return 0; fi
    install -d -m 755 "$SYSCTL_DIR"
    printf '%s\n' '# Written by zigmon: only errors on the console; everything is in journalctl -k.' \
        'kernel.printk = 4 4 1 7' > "$CONSOLE_SYSCTL"
    chmod 0644 "$CONSOLE_SYSCTL"
    sysctl -q -p "$CONSOLE_SYSCTL" >/dev/null 2>&1 || true     # in a container it cannot be set
    good "only errors on the console (kernel.printk 4 4 1 7); the rest is in journalctl -k"
}

install_console() {
    step "The console at login"
    if [[ -n "$DRY_RUN" ]]; then note "[would write] /etc/profile.d/zz-zigmon-console.sh"; return 0; fi
    install -m 0644 "$SOURCE_DIR/deploy/zz-zigmon-console.sh" /etc/profile.d/zz-zigmon-console.sh
    local flag=/etc/zigmon-console-login
    # a link or anything else not a plain file is taken away, never followed
    if [[ -L "$flag" || ( -e "$flag" && ! -f "$flag" ) ]]; then rm -rf "$flag"; fi
    if [[ ! -f "$flag" ]]; then
        printf 'on\n' > "$flag"
        chmod 0644 "$flag"
    fi
    good "the zigmon console at login: $(head -c 4 "$flag" | tr -cd 'onf') (zigmon --console-at-login on|off)"
}

install_web() {
    [[ -n "$WITH_WEB" ]] || return 0
    step "Dashboard files"
    run install -d -m 755 "$WEB_DIR"
    put_whole 644 "$SOURCE_DIR/web/index.php" "$WEB_DIR/index.php"
    put_whole 644 "$SOURCE_DIR/web/zigmon-api.php" "$WEB_DIR/zigmon-api.php"
    run install -m 644 "$SOURCE_DIR/web/favicon.svg" "$WEB_DIR/favicon.svg"
    run install -m 644 "$SOURCE_DIR/web/esptool.js" "$WEB_DIR/esptool.js"   # 5.81: Flash a new ESP (Web Serial)
    run install -m 644 "$SOURCE_DIR/web/deck-render.js" "$WEB_DIR/deck-render.js"   # the deck tiles' Stream Deck drawing
    good "$WEB_DIR"

    # php-fpm serves it over a socket nginx can reach; the default pool runs as
    # apache, which is not in the zigmon group and so cannot read the token.
    if [[ -f /etc/php-fpm.d/www.conf ]] && [[ -z "$DRY_RUN" ]]; then
        if grep -q '^user = apache' /etc/php-fpm.d/www.conf; then
            cp -a /etc/php-fpm.d/www.conf /etc/php-fpm.d/www.conf.bak
            sed -i 's/^user = apache/user = nginx/; s/^group = apache/group = nginx/' /etc/php-fpm.d/www.conf
            sed -i 's/^listen.acl_users = apache,nginx/listen.acl_users = nginx/' /etc/php-fpm.d/www.conf
            good "php-fpm now runs as nginx (the original is kept as www.conf.bak)"
        else
            good "php-fpm is already running as nginx"
        fi
        if ! php -l "$WEB_DIR/index.php" >/dev/null 2>&1; then
            warn "php -l reports a problem in index.php"
        fi
        ensure_php                        # 5.30: PHP 8.3.36
        tune_php_fpm
        harden_php
    fi
    if [[ -z "$DRY_RUN" ]]; then
        systemctl enable --now php-fpm >/dev/null 2>&1 || true
        systemctl restart php-fpm >/dev/null 2>&1 || true
    fi
}

# php2shell, 21 October 2026: CVE-2026-109618 and CVE-2026-109619, both 9.2.
# Two holes in PHP's own handling of a request - one reached by running it out
# of memory, one by the state of a finished request outliving the memory it
# was in and being read by the next request on the same worker. Both are
# reached BEFORE any page of this house runs, so nothing in index.php, no PIN
# and no allow rule is between a caller and them.
#
# The only real fix is the version: 8.2.35, 8.3.36, 8.4.27, 8.5.12 or newer,
# or a distribution's backport. This function does not pretend otherwise - it
# says so, loudly, and then sets the two settings that take away one of the
# published ways in and the one that stops PHP announcing its own version to
# everybody who asks.
harden_php() {
    local ini=/etc/php.d/99-zigmon-hardening.ini
    [[ -d /etc/php.d ]] || return 0
    if [[ ! -f "$ini" ]]; then
        cat > "$ini" <<'PHPINI'
; Written by zigmon's installer. Safe to keep after PHP is updated.
;
; php2shell (CVE-2026-109618, CVE-2026-109619, 21 October 2026): the upload
; progress handler is one of the two published ways in, and nothing in this
; dashboard uses it - every file picker on the page is read in the browser
; and sent as JSON. Off.
session.upload_progress.enabled = 0
; A session id the server did not issue is never adopted. Good practice on
; its own, and it closes the door this house has no use for.
session.use_strict_mode = 1
; Do not announce the version of PHP in a header to everybody who asks. It
; does not mend anything; it stops this machine telling a scanner which of
; the two holes to try.
expose_php = Off
;
; Deliberately NOT open_basedir here. It is the obvious next line and it
; breaks this dashboard: index.php reads /etc/timezone to know what time it
; is, and a list of directories written by an installer is wrong the first
; time somebody puts the web root somewhere else. It also mends neither of
; the two holes above, which are reached before any of this page's code runs.
PHPINI
        good "PHP hardening written to $ini"
    else
        good "PHP hardening already in place ($ini)"
    fi
    # ...and then the thing that actually matters.
    local v; v="$(php-fpm -v 2>/dev/null || php -v 2>/dev/null)"
    v="$(printf '%s' "$v" | sed -n 's/^PHP \([0-9][0-9.]*\).*/\1/p' | head -n 1)"
    [[ -n "$v" ]] || return 0
    local branch="${v%.*}" patch="${v##*.}" want=""
    case "$branch" in
        8.5) want=12 ;;
        8.4) want=27 ;;
        8.3) want=36 ;;
        8.2) want=35 ;;
    esac
    # A branch newer than the four above is not "unfixed", it is newer than
    # this installer. Without this, 8.6 would be warned about as though it
    # were 8.1.
    local major="${branch%%.*}" minor="${branch##*.}"
    if [[ -z "$want" ]] && (( major > 8 || (major == 8 && minor > 5) )); then
        good "PHP $v is newer than the branches this installer knows about; nothing to say"
        return 0
    fi
    if rpm -q --changelog php-fpm 2>/dev/null | grep -qi 'CVE-2026-109618\|CVE-2026-109619'; then
        good "PHP $v — the distribution's own changelog names the php2shell fix"
    elif [[ -z "$want" ]]; then
        warn "PHP $v is on a branch upstream does not publish for (8.1 and older). php2shell (CVE-2026-109618, CVE-2026-109619, both 9.2) is reached by one request before any page runs — move to 8.2.35 / 8.3.36 / 8.4.27 / 8.5.12 or newer, or make sure this distribution carries the backport"
    elif (( patch < want )); then
        warn "PHP $v has the two php2shell holes (CVE-2026-109618, CVE-2026-109619, both 9.2). One request from anybody who can reach php-fpm is enough, and it is acted on before any page of the dashboard runs. Update to $branch.$want or newer: dnf update php php-fpm && systemctl restart php-fpm"
        warn "until then, 'pm.max_requests = 1' in /etc/php-fpm.d/www.conf retires a worker after every request, which is what the second of the two needs to survive — at the cost of a fork per request"
    else
        good "PHP $v carries the php2shell fix"
    fi
}

# PHP 8.3.36 (5.30): the dashboard's PHP brought to the 8.3 branch at its
# first release with the php2shell fix, at every install and upgrade. First
# the stream the machine has, updated; where that does not reach 8.3.36, the
# system's own php:8.3 stream if it carries it, else Remi's (php:remi-8.3,
# which follows PHP's own releases - with EPEL, which zigmon needs anyway).
# The configuration of php-fpm is kept (rpm keeps changed files), the stream
# it came from is written down, and if php-fpm does not start on the new one
# - or the dashboard does not read - the old stream is put back as it was.
# A branch newer than 8.3 that already carries the fix is left alone, and
# --keep-php leaves PHP as it is.
php_version() {
    local v; v="$( (php-fpm -v 2>/dev/null || php -v 2>/dev/null) | sed -n 's/^PHP \([0-9][0-9.]*\).*/\1/p' | head -n 1)"
    printf '%s' "$v"
}

php_good_enough() {      # 0 when the version is 8.3.36 or newer
    local v="$1" major minor patch
    [[ "$v" =~ ^([0-9]+)\.([0-9]+)\.([0-9]+) ]] || return 1
    major="${BASH_REMATCH[1]}" minor="${BASH_REMATCH[2]}" patch="${BASH_REMATCH[3]}"
    local wmaj="${PHP_BRANCH%%.*}" wmin="${PHP_BRANCH##*.}"
    # A newer branch has the fix only from its own release of it on (as the
    # daemon's PHP_FIXED has them): any 8.4 or 8.5 was taken for fixed, and
    # an 8.4.10 was left in front of the php2shell holes, said to be fine.
    local later="8.4.27 8.5.12" f
    for f in $later; do
        if [[ "$major.$minor" == "${f%.*}" ]]; then
            (( patch >= ${f##*.} )) && return 0
            return 1
        fi
    done
    (( major > wmaj )) && return 0
    (( major == wmaj && minor > wmin )) && return 0
    (( major == wmaj && minor == wmin && patch >= PHP_PATCH )) && return 0
    return 1
}

php_works() {            # php-fpm takes its own configuration, starts, and reads the dashboard
    php-fpm -t >/dev/null 2>&1 || return 1
    systemctl restart php-fpm >/dev/null 2>&1 || return 1
    [[ ! -f "$WEB_DIR/index.php" ]] || php -l "$WEB_DIR/index.php" >/dev/null 2>&1 || return 1
    systemctl is-active --quiet php-fpm
}

php_stream_now() {       # the php module stream enabled now, or nothing
    dnf -q module list --enabled php 2>/dev/null | awk '$1 == "php" {print $2; exit}'
}

php_to_stream() {        # switch to a stream and bring every php package to it
    local stream="$1"
    dnf -y -q module reset php >/dev/null 2>&1 || true
    if [[ -n "$stream" ]]; then
        dnf -y -q module enable "php:$stream" >/dev/null 2>&1 || return 1
    fi
    dnf -y -q distro-sync 'php*' >/dev/null 2>&1 || return 1
    # what the dashboard needs, in case the new stream names them apart
    rpm -q php-fpm >/dev/null 2>&1 || dnf -y -q install php-fpm >/dev/null 2>&1 || return 1
    rpm -q php-opcache >/dev/null 2>&1 || dnf -y -q install php-opcache >/dev/null 2>&1 || true
    return 0
}

ensure_php() {
    [[ -n "$WITH_WEB" ]] || return 0
    step "PHP $PHP_BRANCH.$PHP_PATCH"
    if [[ -n "$KEEP_PHP" ]]; then
        say "--keep-php: PHP is left as it is ($(php_version))"
        return 0
    fi
    if [[ -n "$DRY_RUN" ]]; then
        note "[would bring PHP to $PHP_BRANCH.$PHP_PATCH or newer: dnf update, else the php:$PHP_BRANCH stream, else Remi's php:remi-$PHP_BRANCH]"
        return 0
    fi
    command -v dnf >/dev/null 2>&1 || { warn "no dnf here: bring PHP to $PHP_BRANCH.$PHP_PATCH by hand"; return 0; }
    local v; v="$(php_version)"
    if php_good_enough "$v"; then
        good "PHP $v (already $PHP_BRANCH.$PHP_PATCH or newer)"
        return 0
    fi
    local old_stream; old_stream="$(php_stream_now)"
    say "PHP ${v:-not installed}; moving to $PHP_BRANCH.$PHP_PATCH (stream now: ${old_stream:-none})"
    # 1. what the machine's own stream has now
    dnf -y -q upgrade 'php*' >/dev/null 2>&1 || true
    v="$(php_version)"
    if php_good_enough "$v" && php_works; then
        good "PHP $v"
        return 0
    fi
    # 2. the system's own 8.3 stream, where it carries the release, then Remi's
    local tried="" stream
    for stream in "$PHP_BRANCH" "remi-$PHP_BRANCH"; do
        if [[ "$stream" == remi-* ]] && ! rpm -q remi-release >/dev/null 2>&1; then
            local el; el="$(. /etc/os-release 2>/dev/null; printf '%s' "${VERSION_ID%%.*}")"
            rpm -q epel-release >/dev/null 2>&1 || dnf -y -q install epel-release >/dev/null 2>&1 || true
            if ! dnf -y -q install "https://rpms.remirepo.net/enterprise/remi-release-${el:-9}.rpm" >/dev/null 2>&1; then
                warn "Remi's repository could not be added (no network to rpms.remirepo.net?)"
                continue
            fi
            good "Remi's repository added (remi-release-${el:-9})"
        fi
        dnf -q module list php 2>/dev/null | awk '$1 == "php" {print $2}' | grep -qx "$stream" || continue
        tried="$tried $stream"
        if php_to_stream "$stream"; then
            v="$(php_version)"
            if php_good_enough "$v" && php_works; then
                good "PHP $v (stream php:$stream; it was ${old_stream:-none})"
                return 0
            fi
            warn "php:$stream gave PHP ${v:-nothing that runs}"
        fi
    done
    # 3. none of it: the stream that was, put back as it was
    warn "PHP could not be brought to $PHP_BRANCH.$PHP_PATCH (tried:${tried:- nothing that offers it}); putting back what was there"
    php_to_stream "$old_stream" || true
    php_works || warn "php-fpm does not start on the stream put back either - systemctl status php-fpm"
    warn "PHP is $(php_version); the dashboard is in front of the php2shell holes until it is $PHP_BRANCH.$PHP_PATCH or newer"
}

# The dashboard holds one php-fpm worker per open tab (the live wait) and
# fires a dozen requests when a page opens. The stock pool keeps five idle
# workers, so an opening page makes php-fpm fork the rest first - each fork
# is a visible pause. More idle workers, and the opcode cache so index.php
# is not recompiled on every request.
tune_php_fpm() {
    local conf=/etc/php-fpm.d/www.conf
    [[ -f "$conf" ]] || return 0
    if ! grep -q '^pm.start_servers = 8' "$conf"; then
        [[ -f "$conf.bak" ]] || cp -a "$conf" "$conf.bak"
        sed -i 's/^pm.max_children = .*/pm.max_children = 50/; s/^pm.start_servers = .*/pm.start_servers = 8/; s/^pm.min_spare_servers = .*/pm.min_spare_servers = 6/; s/^pm.max_spare_servers = .*/pm.max_spare_servers = 24/' "$conf"
        good "php-fpm pool: 8 workers ready, 6-24 kept idle"
    fi
    if ! rpm -q php-opcache >/dev/null 2>&1; then
        dnf install -y -q php-opcache >/dev/null 2>&1 && good "php-opcache installed" || warn "php-opcache could not be installed; the dashboard's PHP is recompiled on every request"
    fi
}

# The Python the daemon runs on (5.31, 3.14 since 5.32). AlmaLinux 9's own
# python3 is 3.9 and stays so - dnf and the system's tools run on it, so it is
# never touched. The daemon and the zigmon command run on Python 3.14: the
# repositories' own python3.14 where AppStream or EPEL carries it, else built
# here from python.org's source of the newest 3.14 release (into /usr/local
# with make altinstall, against the system's OpenSSL, SQLite, zlib and the
# rest, so dnf keeps those patched; at the lowest CPU and disk priority, so
# the house is not slowed), and built again when a newer 3.14 release is out.
# Neither to be had, the newest python3.X the repositories carry. It is a
# separate interpreter, so paho-mqtt (and Duo's package, if there) is given to
# it: its own RPM where there is one, else the very package the system Python
# has, copied into $LIB_DIR/pythonX.Y, else from PyPI. Nothing is switched
# until the new one imports everything the daemon needs and runs it; anything
# less and the daemon stays where it was. The root helper and the upgrader
# stay on the system's python3: they are what puts a failed upgrade back.
PY_NEWEST=14             # the highest python3.X looked for
PY_OLDEST=11             # and the lowest worth moving to
PY_BIN_DIR=/usr/bin      # where the repositories put them
PY_WANT=14               # the one wanted: built from python.org when no repository has it
PY_OWN_DIR=/usr/local/bin   # where a Python built here goes (make altinstall)
PY_SOURCE=https://www.python.org/ftp/python
PY_BUILD_MAX=15m         # a build longer than this is given up (the upgrade has 25 min)
PY_BUILD_TMP=/var/tmp
PY_BUILD_LOG=/var/log/zigmon-python-build.log

python_of_unit() {       # the interpreter the installed unit starts, or nothing
    [[ -f "$UNIT_FILE" ]] || return 0
    sed -n 's|^ExecStart=\(/[^ ]*/python3[0-9.]*\) .*|\1|p' "$UNIT_FILE" | head -n 1
}

python_minor() {         # 12 for /usr/bin/python3.12; nothing when it does not run
    "$1" -c 'import sys; print(sys.version_info[1])' 2>/dev/null
}

python_site() {          # the folder of packages zigmon keeps for that Python
    local v; v="$("$1" -c 'import sys; print("%d.%d" % sys.version_info[:2])' 2>/dev/null)"
    printf '%s/python%s' "$LIB_DIR" "$v"
}

python_ready() {         # 0 when that Python has all the daemon imports and runs it
    local py="$1" site; site="$(python_site "$py")"
    "$py" -I -c "import sys; sys.path.append('$site')
import ssl, sqlite3, curses, json, hashlib, ctypes, http.server, email, ftplib, pty
import paho.mqtt.client" >/dev/null 2>&1 || return 1
    [[ ! -f "$LIB_DIR/zigmon.py" ]] || "$py" "$LIB_DIR/zigmon.py" --version >/dev/null 2>&1
}

python_give_package() {  # $1 the Python, $2 the module, $3 its RPM name part, $4 its PyPI name
    local py="$1" mod="$2" rpmname="$3" pypi="$4" minor site sys_dir
    minor="$(python_minor "$py")"
    "$py" -I -c "import $mod" >/dev/null 2>&1 && return 0
    # 1. the repositories' own build for that Python
    if dnf -y -q install "python3.$minor-$rpmname" >/dev/null 2>&1 && "$py" -I -c "import $mod" >/dev/null 2>&1; then
        return 0
    fi
    site="$(python_site "$py")"
    # 2. the package the system Python runs with (paho and duo are pure Python)
    local top="${mod%%.*}"
    sys_dir="$($PY_BIN_DIR/python3 -I -c "import os, $top; print(os.path.dirname(list($top.__path__)[0]))" 2>/dev/null)"
    rm -rf "$site/$top.zigmon-new"
    install -d -m 755 "$site"
    if [[ -n "$sys_dir" && -d "$sys_dir/$top" ]]; then
        cp -a "$sys_dir/$top" "$site/$top.zigmon-new" \
            && find "$site/$top.zigmon-new" -name __pycache__ -prune -exec rm -rf {} + \
            && rm -rf "$site/$top" && mv "$site/$top.zigmon-new" "$site/$top"
        "$py" -I -c "import sys; sys.path.append('$site'); import $mod" >/dev/null 2>&1 && return 0
    fi
    # 3. PyPI, through that Python's own pip
    rpm -q "python3.$minor-pip" >/dev/null 2>&1 || dnf -y -q install "python3.$minor-pip" >/dev/null 2>&1 || true
    "$py" -m pip --disable-pip-version-check -q install --no-compile --upgrade --target "$site" "$pypi" >/dev/null 2>&1 || true
    "$py" -I -c "import sys; sys.path.append('$site'); import $mod" >/dev/null 2>&1
}

python_point_at() {      # the unit and the zigmon command start this Python
    local py="$1"
    if [[ -f "$UNIT_FILE" ]]; then
        sed -i "s|^ExecStart=/[^ ]*/python3[0-9.]* |ExecStart=$py |" "$UNIT_FILE"
    fi
    if [[ -f "$LIB_DIR/zigmon.py" ]]; then
        sed -i "1s|^#!.*python.*$|#!$py|" "$LIB_DIR/zigmon.py"
    fi
}

python_from_repos() {    # $1 the minor: installed or brought to its latest patch from dnf; prints its path
    local n="$1" py="$PY_BIN_DIR/python3.$1"
    [[ -x "$py" ]] || dnf -q list --available "python3.$n" >/dev/null 2>&1 || return 1
    if rpm -q "python3.$n" >/dev/null 2>&1; then
        dnf -y -q upgrade "python3.$n" "python3.$n-libs" >/dev/null 2>&1 || true
    else
        dnf -y -q install "python3.$n" >/dev/null 2>&1 || true
    fi
    [[ -x "$py" ]] || return 1
    say "python3.$n from the repositories: $("$py" -V 2>&1)" >&2
    printf '%s' "$py"
}

python_latest() {        # $1 the minor: the newest 3.$1.N release python.org has the source of
    local n="$1" list v
    list="$(curl -fsS --max-time 30 "$PY_SOURCE/" 2>/dev/null | grep -o "href=\"3\.$n\.[0-9]*/\"" | grep -o "3\.$n\.[0-9]*" | sort -t. -k3,3nr -u)" || return 1
    for v in $list; do
        # a folder for a release still in testing holds only its rc tarballs
        if curl -fsSI --max-time 30 "$PY_SOURCE/$v/Python-$v.tar.xz" >/dev/null 2>&1; then
            printf '%s' "$v"; return 0
        fi
    done
    return 1
}

python_build() {         # $1 the minor: python3.$1 built from source into /usr/local; prints its path
    local n="$1" py="$PY_OWN_DIR/python3.$1" have="" v
    [[ -x "$py" ]] && have="$("$py" -c 'import platform; print(platform.python_version())' 2>/dev/null)"
    v="$(python_latest "$n")" || v=""
    if [[ -z "$v" ]]; then
        if [[ -n "$have" ]]; then
            say "python.org not reachable; python3.$n stays at $have" >&2
            printf '%s' "$py"; return 0
        fi
        warn "python.org not reachable: python3.$n cannot be built" >&2
        return 1
    fi
    if [[ "$have" == "$v" ]]; then
        say "python3.$n is $v, the newest" >&2
        printf '%s' "$py"; return 0
    fi
    say "building Python $v from python.org (${have:+it is $have now; }a few minutes, at the lowest priority)" >&2
    local deps=(gcc make tar xz openssl-devel bzip2-devel libffi-devel zlib-devel xz-devel
                sqlite-devel ncurses-devel readline-devel libuuid-devel gdbm-devel)
    local missing=() d
    for d in "${deps[@]}"; do rpm -q "$d" >/dev/null 2>&1 || missing+=("$d"); done
    if [[ ${#missing[@]} -gt 0 ]] && ! dnf -y -q install "${missing[@]}" >/dev/null 2>&1; then
        warn "the tools to build Python could not be installed (${missing[*]})" >&2
        [[ -n "$have" ]] && { printf '%s' "$py"; return 0; }
        return 1
    fi
    local work; work="$(mktemp -d "$PY_BUILD_TMP/zigmon-python.XXXXXX")" || return 1
    chmod 700 "$work"
    local ok=""
    if curl -fsS --max-time 600 -o "$work/src.tar.xz" "$PY_SOURCE/$v/Python-$v.tar.xz" \
        && tar -xJf "$work/src.tar.xz" -C "$work" \
        && ( cd "$work/Python-$v" \
             && nice -n 19 ./configure --prefix=/usr/local --with-ensurepip=install >"$work/build.log" 2>&1 \
             && timeout "$PY_BUILD_MAX" nice -n 19 ionice -c 3 make -j"$(nproc)" >>"$work/build.log" 2>&1 \
             && nice -n 19 make altinstall >>"$work/build.log" 2>&1 ); then
        ok=yes
    fi
    if [[ -n "$ok" ]] && [[ -x "$py" ]] && "$py" -c 'import ssl, sqlite3, curses, ctypes, lzma, bz2, zlib' >/dev/null 2>&1; then
        command -v restorecon >/dev/null 2>&1 && restorecon -R "$py" "/usr/local/lib/python3.$n" >/dev/null 2>&1
        rm -rf "${work:?}"
        say "Python $v built: $py" >&2
        printf '%s' "$py"; return 0
    fi
    cp -f "$work/build.log" "$PY_BUILD_LOG" 2>/dev/null || true
    rm -rf "${work:?}"
    warn "Python $v could not be built (the log: $PY_BUILD_LOG)" >&2
    [[ -n "$have" ]] && "$py" -c 'import ssl' >/dev/null 2>&1 && { printf '%s' "$py"; return 0; }
    return 1
}

ensure_python() {
    step "Python"
    local was; was="$(python_of_unit)"; was="${was:-$PY_BIN_DIR/python3}"
    if [[ -n "$KEEP_PYTHON" ]]; then
        [[ -x "$was" ]] || was=$PY_BIN_DIR/python3
        ZIGMON_PY="$was"
        say "--keep-python: the daemon stays on $was ($("$was" -V 2>&1))"
        return 0
    fi
    if [[ -n "$DRY_RUN" ]]; then
        note "[would move the daemon to python3.$PY_WANT - the repositories' own, else built from python.org - with paho-mqtt for it]"
        return 0
    fi
    command -v dnf >/dev/null 2>&1 || { ZIGMON_PY="$was"; warn "no dnf here: the daemon stays on $was"; return 0; }
    local n py="" best=""
    # 1. the repositories (AppStream, EPEL) carry python3.$PY_WANT or newer
    for (( n = PY_NEWEST; n >= PY_WANT; n-- )); do
        py="$(python_from_repos "$n")" && { best="$n"; break; }
        py=""
    done
    # 2. they do not: built from python.org's source, against the system's
    #    own OpenSSL, SQLite and the rest, so dnf keeps those patched
    if [[ -z "$py" && -z "$NO_PYTHON_BUILD" ]]; then
        py="$(python_build "$PY_WANT")" && best="$PY_WANT" || py=""
    fi
    # 3. neither: the newest the repositories do carry
    if [[ -z "$py" ]]; then
        for (( n = PY_WANT - 1; n >= PY_OLDEST; n-- )); do
            py="$(python_from_repos "$n")" && { best="$n"; break; }
            py=""
        done
    fi
    if [[ -z "$py" ]]; then
        ZIGMON_PY="$was"
        good "no newer Python to be had; the daemon stays on $was ($("$was" -V 2>&1))"
        return 0
    fi
    python_give_package "$py" paho.mqtt.client paho-mqtt 'paho-mqtt<3' \
        || warn "paho-mqtt could not be given to python3.$best (no RPM for it, none on the system Python, no PyPI)"
    if $PY_BIN_DIR/python3 -I -c 'import duo_client' >/dev/null 2>&1 || [[ -d "$(python_site "$py")/duo_client" ]]; then
        python_give_package "$py" duo_client duo_client duo-client \
            || warn "duo_client could not be given to python3.$best: Duo requests use the daemon's own signing"
    fi
    if python_ready "$py"; then
        ZIGMON_PY="$py"
        if [[ "$py" == "$was" ]]; then
            good "the daemon runs on $("$py" -V 2>&1)"
        else
            good "the daemon moves from $("$was" -V 2>&1) to $("$py" -V 2>&1)"
        fi
        return 0
    fi
    # what was there, if it still runs the daemon; else the system's own
    if [[ "$was" != "$py" ]] && python_ready "$was"; then
        ZIGMON_PY="$was"
    else
        ZIGMON_PY=$PY_BIN_DIR/python3
    fi
    warn "$("$py" -V 2>&1) does not run the daemon (a module missing); it stays on $("$ZIGMON_PY" -V 2>&1)"
}

check_certificate() {
    [[ -n "$WITH_WEB" ]] || return 0
    step "TLS certificate"
    local cert="$CERT_DIR/$CERT_FILE" key="$CERT_DIR/$KEY_FILE" ca="$CERT_DIR/$CA_FILE"
    [[ "$CERT_FILE" == /* ]] && cert="$CERT_FILE"
    [[ "$KEY_FILE" == /* ]] && key="$KEY_FILE"
    [[ "$CA_FILE" == /* ]] && ca="$CA_FILE"
    if [[ -n "$DRY_RUN" ]] && { [[ ! -f "$cert" ]] || [[ ! -f "$key" ]]; }; then
        warn "[dry run] $cert / $key not found here; the real run needs them"
        CERT_FILE="$cert"; KEY_FILE="$key"; CA_FILE="$ca"
        return
    fi
    [[ -f "$cert" ]] || fail "certificate $cert not found — put it in $CERT_DIR or pass --cert"
    [[ -f "$key" ]] || fail "key $key not found — pass --key"
    CERT_FILE="$cert"; KEY_FILE="$key"
    if [[ -f "$ca" ]]; then CA_FILE="$ca"; else CA_FILE=""; warn "no CA file $ca; OCSP stapling will be left off"; fi
    if command -v openssl >/dev/null; then
        local subject
        subject="$(openssl x509 -in "$cert" -noout -subject 2>/dev/null | sed 's/^subject=//')"
        good "$cert — $subject"
        if ! openssl x509 -in "$cert" -noout -checkend 0 >/dev/null 2>&1; then
            warn "the certificate has expired"
        fi
        local cmod kmod
        cmod="$(openssl x509 -in "$cert" -noout -modulus 2>/dev/null | md5sum)"
        kmod="$(openssl rsa -in "$key" -noout -modulus 2>/dev/null | md5sum)"
        if [[ -n "$cmod" ]] && [[ -n "$kmod" ]] && [[ "$cmod" != "$kmod" ]]; then
            warn "the key does not seem to belong to the certificate"
        fi
        if ! openssl x509 -in "$cert" -noout -ext subjectAltName 2>/dev/null | grep -q "$SERVER_NAME"; then
            warn "the certificate does not list $SERVER_NAME in its SAN; browsers will complain"
        fi
    fi
}

configure_nginx() {
    [[ -n "$WITH_WEB" ]] || return 0
    step "nginx"
    if [[ -n "$DRY_RUN" ]]; then
        note "[would write] $NGINX_CONF for $SERVER_NAME, allowing $ALLOW_FROM"
        return
    fi
    local allow_lines="" cidr
    IFS=',' read -r -a cidrs <<< "$ALLOW_FROM"
    for cidr in "${cidrs[@]}"; do
        cidr="$(echo "$cidr" | xargs)"
        [[ -n "$cidr" ]] && allow_lines+="    allow $cidr;"$'\n'
    done
    python3 - "$SOURCE_DIR/deploy/nginx-zigmon.conf" "$NGINX_CONF" "$SERVER_NAME" "$CERT_FILE" "$KEY_FILE" "$CA_FILE" "$allow_lines" "$HTPASSWD_USER" <<'EOF'
import re, sys
src, dst, name, cert, key, ca, allow, htuser = sys.argv[1:9]
text = open(src).read()
text = text.replace('mqtt.falco81.net', name)
text = re.sub(r'ssl_certificate\s+\S+;', 'ssl_certificate           %s;' % cert, text)
text = re.sub(r'ssl_certificate_key\s+\S+;', 'ssl_certificate_key       %s;' % key, text)
if ca:
    text = re.sub(r'ssl_trusted_certificate\s+\S+;', 'ssl_trusted_certificate   %s;' % ca, text)
else:
    text = re.sub(r'\n\s*ssl_trusted_certificate[^\n]*', '', text)
    text = re.sub(r'\n\s*ssl_stapling(_verify)?\s+on;', '', text)
    text = re.sub(r'\n\s*resolver[^\n]*', '', text)
text = re.sub(r'(    allow [^\n]*\n)+', allow, text, count=1)
if htuser:
    text = text.replace('    # auth_basic           "Sensors";', '    auth_basic           "Sensors";')
    text = text.replace('    # auth_basic_user_file /etc/nginx/zigmon.htpasswd;', '    auth_basic_user_file /etc/nginx/zigmon.htpasswd;')
open(dst, 'w').write(text)
EOF
    if [[ -n "$HTPASSWD_USER" ]]; then
        if [[ ! -f /etc/nginx/zigmon.htpasswd ]] || ! grep -q "^$HTPASSWD_USER:" /etc/nginx/zigmon.htpasswd; then
            say "password for $HTPASSWD_USER in the browser:"
            htpasswd -B ${ASSUME_YES:+-b} -c /etc/nginx/zigmon.htpasswd "$HTPASSWD_USER" ${ASSUME_YES:+"$PIN"} \
                || fail "htpasswd failed"
        fi
        chown root:nginx /etc/nginx/zigmon.htpasswd; chmod 640 /etc/nginx/zigmon.htpasswd
    fi
    if grep -qE '^\s*listen\s+80\s+default_server' /etc/nginx/nginx.conf 2>/dev/null; then
        warn "nginx.conf still has a default server on port 80; it may catch http://$SERVER_NAME before the redirect does"
    fi
    nginx -t >/dev/null 2>&1 || { nginx -t; fail "nginx rejects the configuration"; }
    systemctl enable --now nginx >/dev/null 2>&1 || true
    systemctl reload nginx
    good "$NGINX_CONF, reloaded"
}

# ---------------------------------------------------------------------------
# SELinux (otp 1.0.233 - 1.0.265). Nothing here changes the mode: a machine
# with SELinux disabled stays so, and runs exactly as before. What is done is
# getting ready - the tools, zigmon's module where SELinux is on - and what the
# pages and nginx need. The way to enforcing is Settings - Security - SELinux,
# or zigmon --selinux-check / --selinux STEP as root.
# ---------------------------------------------------------------------------
selinux_tools() {
    # on dnf systems with SELinux there (disabled too: "Make it ready" and
    # --selinux-check need them); offline, said and gone on
    command -v dnf >/dev/null 2>&1 || return 0
    [[ -d "$SELINUX_ETC" ]] || command -v getenforce >/dev/null 2>&1 || return 0
    local want=() p
    for p in policycoreutils libselinux-utils policycoreutils-python-utils audit selinux-policy-targeted; do
        rpm -q "$p" >/dev/null 2>&1 || want+=("$p")
    done
    if (( ${#want[@]} )); then
        if run dnf install -y "${want[@]}" >/dev/null 2>&1; then
            good "SELinux: put in ${want[*]}"
        else
            warn "SELinux: ${want[*]} could not be put in (no repository reached?) - dnf install -y ${want[*]}"
        fi
    fi
    # where SELinux is on, what it refuses must be written down - without
    # auditd nothing is, and enforcing would be switched on on no evidence.
    # Some releases refuse systemctl for auditd: service(8) then.
    if command -v getenforce >/dev/null 2>&1 && [[ "$(getenforce 2>/dev/null)" != "Disabled" ]] \
            && command -v auditd >/dev/null 2>&1 && ! systemctl is-active --quiet auditd 2>/dev/null; then
        if { run systemctl enable --now auditd >/dev/null 2>&1 || run service auditd start >/dev/null 2>&1; }; then
            good "SELinux: auditd started - what SELinux refuses is written down"
        else
            warn "SELinux: auditd could not be started - systemctl enable --now auditd"
        fi
    fi
    return 0
}

selinux_module() {
    # zigmon's module (deploy/zigmon_server.cil): /run/zigmon labelled for the
    # pages, systemd's chown of it. Copied beside the program always; put into
    # the policy only where SELinux is on, and only when it changed - compared
    # with the copy last put in (.in-policy), never with the one beside the
    # program: one semodule that failed would leave that new and the policy old
    # for good.
    [[ -f "$SOURCE_DIR/deploy/zigmon_server.cil" ]] || return 0
    local had="" want=""
    if cmp -s "$SOURCE_DIR/deploy/zigmon_server.cil" "$LIB_DIR/zigmon_server.cil.in-policy" 2>/dev/null; then
        had=1
    fi
    run install -D -m 0644 "$SOURCE_DIR/deploy/zigmon_server.cil" "$LIB_DIR/zigmon_server.cil"
    command -v getenforce >/dev/null 2>&1 || return 0
    command -v semodule >/dev/null 2>&1 || return 0
    [[ "$(getenforce 2>/dev/null)" != "Disabled" ]] || return 0
    if [[ -z "$had" ]] || ! semodule -l 2>/dev/null | awk '$1=="zigmon_server"{f=1} END{exit !f}'; then
        if run semodule -i "$LIB_DIR/zigmon_server.cil" >/dev/null 2>&1; then
            run install -m 0644 "$LIB_DIR/zigmon_server.cil" "$LIB_DIR/zigmon_server.cil.in-policy"
            good "SELinux: zigmon's module (zigmon_server) is in the policy"
        else
            warn "SELinux: zigmon's module could not be put in: semodule -i $LIB_DIR/zigmon_server.cil"
        fi
    fi
    if [[ -d "$SELINUX_RUN_DIR" ]] && command -v restorecon >/dev/null 2>&1; then
        run restorecon -R "$SELINUX_RUN_DIR" >/dev/null 2>&1 || true
    fi
    # said when the policy does not label it: under enforcing the pages could
    # not read the API token - Settings - Security - SELinux says what else
    if command -v matchpathcon >/dev/null 2>&1 && [[ -z "$DRY_RUN" ]]; then
        want="$(matchpathcon "$SELINUX_RUN_DIR" 2>/dev/null || true)"
        case "$want" in
            *httpd_var_run_t*|*httpd_runtime_t*) ;;
            *) warn "SELinux: the policy does not label $SELINUX_RUN_DIR for the pages (${want:-nothing}) - zigmon --selinux-check" ;;
        esac
    fi
    return 0
}

selinux_nginx_ports() {
    # nginx on a port of no type it may bind (http_port_t, http_cache_port_t)
    # does not start under enforcing: such a port labelled http_port_t - with
    # -a only, never -m, which would take it from the service it belongs to
    [[ -f "$NGINX_CONF" ]] || return 0
    command -v getenforce >/dev/null 2>&1 || return 0
    [[ "$(getenforce 2>/dev/null)" != "Disabled" ]] || return 0
    local port ports
    ports="$(sed -E 's/#.*//' "$NGINX_CONF" | sed -nE 's/^[[:space:]]*listen[[:space:]]+([^;[:space:]]+).*$/\1/p' \
             | sed -nE 's/^(.*:)?([0-9]{1,5})$/\2/p' | sort -un)"
    for port in $ports; do
        if [[ "$port" == 80 || "$port" == 443 ]]; then continue; fi
        if ! command -v semanage >/dev/null 2>&1; then
            warn "SELinux: semanage is not here, so nginx's port $port may be shut to it (dnf install policycoreutils-python-utils)"
            return 0
        fi
        if semanage port -l 2>/dev/null | awk -v p="$port" '
                ($1 == "http_port_t" || $1 == "http_cache_port_t") && $2 == "tcp" {
                    for (i = 3; i <= NF; i++) { v = $i; gsub(/,/, "", v); n = split(v, r, "-")
                        if (p + 0 >= r[1] + 0 && p + 0 <= (n > 1 ? r[2] : r[1]) + 0) f = 1 } }
                END { exit f ? 0 : 1 }'; then
            continue
        fi
        if run semanage port -a -t http_port_t -p tcp "$port" >/dev/null 2>&1; then
            good "SELinux: nginx may listen on $port"
        else
            warn "SELinux: port $port could not be labelled http_port_t (another service's?) - choose another port for nginx"
        fi
    done
    return 0
}

configure_selinux() {
    [[ -d "$SELINUX_ETC" ]] || command -v getenforce >/dev/null 2>&1 || return 0
    step "SELinux"
    selinux_tools
    selinux_module
    if ! command -v getenforce >/dev/null 2>&1 || [[ "$(getenforce 2>/dev/null)" == "Disabled" ]]; then
        note "SELinux is disabled: nothing changed. Settings - Security - SELinux makes it ready, a step at a time."
        return 0
    fi
    # PHP talks to the daemon on 127.0.0.1:9849, which is not a labelled http port.
    if [[ -n "$WITH_WEB" ]] && ! getsebool httpd_can_network_connect 2>/dev/null | grep -q -- '--> on'; then
        run setsebool -P httpd_can_network_connect 1
    fi
    if [[ -n "$WITH_WEB" ]] && [[ -d "$WEB_DIR" ]] && command -v restorecon >/dev/null 2>&1; then
        if command -v semanage >/dev/null 2>&1 && ! semanage fcontext -l 2>/dev/null | grep -qF "$WEB_DIR(/.*)?"; then
            run semanage fcontext -a -t httpd_sys_content_t "$WEB_DIR(/.*)?" >/dev/null 2>&1 || true
        fi
        run restorecon -R "$WEB_DIR" >/dev/null 2>&1 || true
    fi
    selinux_nginx_ports
    good "done - Settings - Security - SELinux says what else, and takes it to enforcing"
}

configure_firewall() {
    [[ -n "$WITH_WEB" ]] || return 0
    command -v firewall-cmd >/dev/null || return 0
    systemctl is-active firewalld >/dev/null 2>&1 || { note "firewalld is not running"; return 0; }
    step "Firewall"
    run firewall-cmd --permanent --add-service=http
    run firewall-cmd --permanent --add-service=https
    [[ -n "$SENSOR_LISTEN" ]] && run firewall-cmd --permanent --add-port="$SENSOR_PORT/tcp"
    run firewall-cmd --reload
    good "http and https open"
}

start_service() {
    step "Starting the daemon"
    run systemctl enable zigmon
    run systemctl restart zigmon
    [[ -n "$DRY_RUN" ]] && return
    sleep 3
    if systemctl is-active zigmon >/dev/null; then
        good "zigmon.service is running"
    else
        journalctl -u zigmon -n 20 --no-pager
        fail "zigmon.service did not start"
    fi
}

verify() {
    [[ -n "$DRY_RUN" ]] && return
    step "Checking"
    if "$BIN_LINK" --check --no-color; then
        good "healthy"
    else
        warn "the check reported problems (see above)"
    fi
    if [[ -n "$WITH_WEB" ]]; then
        local code
        code="$(curl -sk -o /dev/null -w '%{http_code}' --resolve "$SERVER_NAME:443:127.0.0.1" "https://$SERVER_NAME/?api=health" \
                ${HTPASSWD_USER:+-u "$HTPASSWD_USER:$PIN"} 2>/dev/null || echo 000)"
        if [[ "$code" == "200" ]]; then
            good "the dashboard answers over https"
        else
            warn "the dashboard returned HTTP $code — check: systemctl status nginx php-fpm; tail /var/log/nginx/zigmon-error.log"
        fi
    fi
}

summary() {
    step "Done"
    [[ -n "$WITH_WEB" ]] && say "Dashboard   https://$SERVER_NAME/"
    say "Service     systemctl status zigmon"
    say "Log         journalctl -u zigmon -f    or  /var/log/zigmon/zigmon.log"
    say "Config      $CONFIG_FILE"
    say "Health      zigmon --check    and    zigmon --diag"
    say "Live feed   zigmon --watch"
    say "Plugs       add them to $CONFIG_FILE under \"plugs\", then: systemctl restart zigmon"
    say "Shelly      zigmon shelly --help    (discover, info, dump, config, ble, matter, call ...)"
    # the daemon makes the first account when it starts with none: a moment
    local _w
    for _w in 1 2 3 4 5 6 7 8 9 10; do
        [[ -n "$DRY_RUN" || -f /var/lib/zigmon/first-login.txt ]] && break
        [[ -n "$(sqlite3 /var/lib/zigmon/history.db 'SELECT 1 FROM accounts LIMIT 1' 2>/dev/null || true)" ]] && break
        sleep 1
    done
    if [[ -f /var/lib/zigmon/first-login.txt ]]; then
        echo
        note "Sign in to the dashboard as admin; the first password is in /var/lib/zigmon/first-login.txt"
        note "(root only), and is changed at the first sign-in. More accounts: Settings - Access,"
        note "or sudo zigmon --account-add NAME operator"
    fi
    if [[ -n "$SENSOR_LISTEN" ]]; then
        echo
        note "Battery sensors push here: http://$(hostname -I 2>/dev/null | awk '{print $1}'):$SENSOR_PORT/?t=\${ev.tC}&rh=\${ev.rh}&id=NAME"
        note "Create the webhook on the sensor once:  zigmon shelly --host <ip> call Webhook.Create '{...}'"
    fi
    if [[ -z "$CREATE_MQTT_USER" ]]; then
        echo
        note "The broker account \"$MQTT_USER\" must exist with these rights:"
        note "  topic read  $BASE_TOPIC/#"
        note "  topic write $BASE_TOPIC/bridge/request/#     (permit join from the dashboard)"
        note "  topic read  shellies/#                         (if Shelly WiFi devices publish there)"
    fi
}

# ---------------------------------------------------------------------------
# Upgrade / uninstall
# ---------------------------------------------------------------------------
# Which deploy/ files changed in which release, and why. Kept by hand,
# because the only thing worth telling somebody is what WE changed since the
# version they are running - not how their own config differs from the
# packaged one, which it always will: a running house has its own addresses,
# its own allow rules and its own certificates in those files, and saying so
# every time teaches people to skip the message.
#
# One line per release that touched deploy/, oldest first:
#     <version>|<file>|<what changed, in a few words>
DEPLOY_CHANGES="
4.6.2|nginx-tap-front.conf|a default server that refuses anything asked for by address
4.6.3|nginx-tap-front.conf|the default blocks write to the log the house reads, so what they refuse is weighed
4.6.4|nginx-tap-front.conf|a refusal no longer names the header it wants
4.7.3|nginx-ntfy-front.conf|new: ntfy published under a name of its own
4.8.2|ntfy-server.yml|new: a private ntfy, shut properly
4.9.1|ntfy-server.yml|upstream-base-url, without which an iPhone is never woken
4.13.1|nginx-ntfy-front.conf|a rate limit, a limit on methods, and a body limit
4.19.1|nginx-ntfy-front.conf|moved from a port of its own to a name of its own
4.29.0|ntfy-server.yml|log-file is set, so the house can read what ntfy says - rotate it, see the note
4.30.0|ntfy.logrotate|new: rotates ntfy's own two files without taking them away from ntfy
4.33.0|nginx-tap-front.conf|a full JSON log of every request at /tap - body, headers, times - for the weighing to read
4.34.0|nginx-ntfy-front.conf|the same full JSON log for the ntfy name, weighed by its own rules
4.35.0|nginx-tap-front.conf|the full log is written for every request, not only the one road
4.35.0|nginx-ntfy-front.conf|its full log moved into the location, so the TLS fields are filled in
4.35.0|ntfy.logrotate|rotates the two full logs as well - they are the biggest of the lot
4.36.1|nginx-tap-front.conf|says how to log the secret itself, and what that costs, for anyone who wants it
4.36.2|nginx-ntfy-front.conf|the full line for requests turned away before they reach the location, too
4.40.0|suricata-on-the-proxy.md|new: how to put Suricata on the proxy so the house can read what it saw
4.41.2|suricata.yaml|new: the working config from a real Alma 9 proxy, beside the note
4.44.0|suricata.yaml|tls turned on, for the fingerprints - and the packet option written down
4.44.4|suricata.yaml|the fingerprinting itself turned on - asking for it in eve-log was not enough
4.47.2|nginx-zigmon.conf|a road of its own for the SMS gateway's pushed messages, shut to everybody else
5.17.0|nginx-zigmon.conf|/tap hands PHP api=tap and nothing else (it handed on the whole query); the tap rate limit counts the last X-Forwarded-For address
5.17.0|nginx-tap-front.conf|the full log says whether a cookie or an Authorization header was sent, not what it was; /tap drops the query
5.17.0|nginx-ntfy-front.conf|the full log says whether a cookie was sent, not what it was
5.46.0|nginx-tap-front.conf|every header in the full log, and every secret written by its shape alone, never whole
5.46.0|nginx-ntfy-front.conf|the same: every header in the full log, the phones' login by its shape alone
5.47.0|nginx-tap-front.conf|more secrets masked: quoted, encoded, across lines, in a Referer or an Origin, a JWT's claims
5.47.0|nginx-ntfy-front.conf|the same
5.90.0|nginx-zigmon.conf|new: a plain-HTTP server on port 8008 for one address, the audio of an ESP32-WROOM-32 gateway (signed, one-use tokens)
5.91.0|nginx-zigmon.conf|removed: the plain-HTTP server on port 8008 (the ESP32-WROOM-32 is no longer supported) - take it out of yours
5.93.3|nginx-zigmon.conf|new: the audio gateways' roads /gw/audio-fetch and /gw/audio-chunk, each with its own list (added to yours by itself; who may use them is set under Settings -> Firewall -> The gateways' audio)
"

report_deploy_changes() {
    local had="$1"
    step "What changed in deploy/ since the version you were running"
    if [[ -z "$had" ]]; then
        note "could not tell which version was here before, so nothing is compared"
        return
    fi
    local said="" line version file what
    while IFS='|' read -r version file what; do
        [[ -n "$version" ]] || continue
        # is this release newer than the one that was installed?
        # anything at or before the version that was already here is not news
        if [[ "$version" == "$had" ]]; then
            continue
        fi
        if [[ "$(printf '%s\n%s\n' "$version" "$had" | sort -V | head -n 1)" == "$version" ]]; then
            continue
        fi
        warn "$file - $what"
        note "    packaged: $SOURCE_DIR/deploy/$file"
        local live
        live="$(deploy_live_path "$file")"
        [[ -n "$live" ]] && note "    yours:    $live"
        said="yes"
    done <<< "$DEPLOY_CHANGES"
    if [[ -z "$said" ]]; then
        good "nothing in deploy/ has changed since $had"
    else
        note "None of these were written over: a config on a running house has its own names,"
        note "addresses and certificates in it. Look at the packaged one and take what you want."
    fi
}

deploy_live_path() {
    case "$1" in
        zigmon.service)        echo "/etc/systemd/system/zigmon.service" ;;
        zigmon.logrotate)      echo "/etc/logrotate.d/zigmon" ;;
        nginx-zigmon.conf)     echo "$NGINX_CONF" ;;
        nginx-tap-front.conf)  echo "/etc/nginx/conf.d/zigmon-tap.conf" ;;
        nginx-ntfy-front.conf) echo "/etc/nginx/conf.d/zigmon-ntfy.conf" ;;
        ntfy-server.yml)       echo "/etc/ntfy/server.yml" ;;
        ntfy.logrotate)        echo "/etc/logrotate.d/ntfy" ;;
        suricata-on-the-proxy.md) echo "" ;;   # something to read, not something to install
        suricata.yaml)         echo "/etc/suricata/suricata.yaml" ;;
        config.json)           echo "$CONFIG_FILE" ;;
        *)                     echo "" ;;
    esac
}

# ---- (5.44) a release that must be put in on the command line ---------------
# release.json in the package (signed with the rest of it, see
# deploy/zigmon_upgrade.py) may say the release must be put in by a person on
# the command line, or the release may need a higher system level than this
# machine's stamp. Asked of the package's own zigmon_upgrade.py. Started from
# the dashboard (ZIGMON_UPGRADE_FROM_PAGES, set by root's upgrade service) such
# a release stops here, before anything is changed - also when the root helper
# that started it is an older one that does not know of release.json. On the
# command line it is said and goes on.
cli_gate() {
    [[ -f "$SOURCE_DIR/deploy/zigmon_upgrade.py" ]] || return 0
    local said rc=0
    said="$(ZIGMON_LIB="$LIB_DIR" python3 -I "$SOURCE_DIR/deploy/zigmon_upgrade.py" --needs-cli "$SOURCE_DIR" 2>&1)" || rc=$?
    [[ $rc -eq 3 ]] || return 0
    if [[ -n "${ZIGMON_UPGRADE_FROM_PAGES:-}" ]]; then
        fail "refused from the dashboard: $said"
    fi
    [[ -z "${UPG_ON:-}" ]] || UPG_PARTS=$((UPG_PARTS + 1))  # (5.54) a step more than counted
    step "This version is put in on the command line"
    warn "$said"
    good "this is the command line: going on"
}

write_system_stamp() {
    local by="the command line"
    [[ -z "${ZIGMON_UPGRADE_FROM_PAGES:-}" ]] || by="the dashboard"
    if [[ -n "$DRY_RUN" ]]; then
        note "[would write] $SYSTEM_STAMP (system level $SYSTEM_LEVEL, zigmon $VERSION, by $by)"
        return 0
    fi
    # what root's parts are as this install.sh left them, each with its hash:
    # the daemon says so on every page when they drift from it, or when the
    # program runs a version this stamp was not written for
    local parts=("$LIB_DIR/zigmon_root.py" "$LIB_DIR/zigmon_upgrade.py" "$LIB_DIR/zigmon_server.cil" "$UNIT_FILE"
                 /etc/systemd/system/zigmon-root.path /etc/systemd/system/zigmon-root.service
                 /etc/systemd/system/zigmon-upgrade.path /etc/systemd/system/zigmon-upgrade.service
                 "$LOGROTATE_FILE" /etc/profile.d/zz-zigmon-console.sh)
    if python3 -I - "$SYSTEM_STAMP.new" "$SYSTEM_LEVEL" "$VERSION" "$by" "${parts[@]}" <<'STAMP'
import hashlib, json, os, sys, time
out, level, version, by = sys.argv[1], int(sys.argv[2]), sys.argv[3], sys.argv[4]
parts = {}
for p in sys.argv[5:]:
    if os.path.isfile(p):
        with open(p, 'rb') as f:
            parts[p] = hashlib.sha256(f.read()).hexdigest()
with open(out, 'w') as f:
    json.dump({'system_level': level, 'version': version, 'by': by, 'at': int(time.time()),
               'parts': parts}, f, indent=1)
STAMP
    then
        chmod 644 "$SYSTEM_STAMP.new" && mv -f "$SYSTEM_STAMP.new" "$SYSTEM_STAMP" \
            && good "$SYSTEM_STAMP: system level $SYSTEM_LEVEL, root's parts as zigmon $VERSION puts them"
    else
        rm -f "$SYSTEM_STAMP.new"
        warn "could not write $SYSTEM_STAMP"
    fi
}
# ---- (5.44) end -------------------------------------------------------------

do_upgrade() {
    local had=""
    if [[ -f "$LIB_DIR/zigmon.py" ]]; then
        had="$(sed -n "s/^__version__ = '\(.*\)'/\1/p" "$LIB_DIR/zigmon.py" | head -n 1)"
    fi
    upgrade_lock "$had"      # one upgrade at a time: refused before the pages are told
    upgrade_watch "$had"     # 5.54: the pages follow it, a part per step
    cli_gate                 # 5.44: before anything is changed
    preflight
    install_program
    ensure_python            # 5.31: the newest python3.X of the repositories
    install_service          # the unit changes with the program; a reload is cheap
    install_helpers
    configure_selinux        # the module, the tools, nginx's ports - before nginx is reloaded
    install_time_tools
    install_console
    console_quiet
    allow_broker_reload
    install_backup_tools     # 5.21: ssh and smbclient for the backups to other machines
    install_nodejs           # the deck tiles drawn as the Stream Deck's keys (optional)
    [[ -n "$WITH_WEB" ]] && [[ -d "$WEB_DIR" ]] && {
        step "Dashboard files"
        put_whole 644 "$SOURCE_DIR/web/index.php" "$WEB_DIR/index.php"
        put_whole 644 "$SOURCE_DIR/web/zigmon-api.php" "$WEB_DIR/zigmon-api.php"
        run install -m 644 "$SOURCE_DIR/web/favicon.svg" "$WEB_DIR/favicon.svg"
        run install -m 644 "$SOURCE_DIR/web/esptool.js" "$WEB_DIR/esptool.js"   # 5.81: Flash a new ESP
        run install -m 644 "$SOURCE_DIR/web/deck-render.js" "$WEB_DIR/deck-render.js"   # the deck tiles' Stream Deck drawing
        good "$WEB_DIR"
        # 2.23: backup uploads travel in pieces of a few MB; the old 16k cap would block them
        if [[ -f "$NGINX_CONF" ]] && grep -Eq 'client_max_body_size +[0-9]+[kK]?;' "$NGINX_CONF"; then
            run sed -Ei 's/client_max_body_size +[0-9]+[kK]?;/client_max_body_size 6m;/' "$NGINX_CONF"
            if nginx -t >/dev/null 2>&1; then run systemctl reload nginx; good "nginx: client_max_body_size raised to 6m"; else warn "nginx config test failed after raising client_max_body_size; check $NGINX_CONF"; fi
        fi
        # 2.58.1: compress the JSON the dashboard fetches on every live update
        if [[ -f "$NGINX_CONF" ]] && ! grep -q '^\s*gzip on;' "$NGINX_CONF" && grep -q 'client_max_body_size' "$NGINX_CONF"; then
            run sed -i '0,/client_max_body_size/s//gzip on;\n    gzip_types application\/json text\/html text\/css application\/javascript image\/svg+xml;\n    gzip_min_length 1024;\n    gzip_vary on;\n    client_max_body_size/' "$NGINX_CONF"
            if nginx -t >/dev/null 2>&1; then run systemctl reload nginx; good "nginx: gzip enabled for the dashboard"; else warn "nginx config test failed after adding gzip; check $NGINX_CONF"; fi
        fi
        # 3.54: the header road for the one-tap links - one address, the
        # secret in a header of a POST, nothing of it in this log. Written
        # whole rather than patched line by line: 3.54.0 shipped it refusing a
        # browser with a bare 403 and 3.54.1 with default_type inside an if,
        # which nginx will not start with. One block, put right whatever is
        # there now.
        # Duo's own package, if the links are set to ask Duo to approve them.
        # The daemon can sign for itself and says so, but that is four ways of
        # signing kept in step with somebody else's API by hand; theirs is the
        # reference.
        if python3 -c 'import duo_client' >/dev/null 2>&1; then
            good "duo_client present: Duo requests go through Duo's own package"
        else
            note "duo_client not installed - only needed if a one-tap link asks Duo to approve it (pip3 install duo-client)"
        fi
        # The one-tap roads. What is already there is left exactly as it is:
        # a config on a running house has been edited by hand - its own
        # addresses, its own allow rules, a server in front - and an installer
        # that writes its idea of the block over that does damage every time
        # it runs. So: missing, add the one from this package; present, say
        # nothing at all unless it differs from the packaged one, and then
        # only say so.
        #
        # And nothing is left broken: the file is copied first, and if nginx
        # refuses the result the copy goes back.
        if [[ -f "$NGINX_CONF" ]]; then
            local tap_state
            # the copy that goes back if nginx refuses what comes out
            cp -a "$NGINX_CONF" "$NGINX_CONF.zigmon-before" 2>/dev/null || true
            tap_state="$(python3 - "$NGINX_CONF" "$SOURCE_DIR/deploy/nginx-zigmon.conf" <<'PATCH'
import sys


def block_of(text, head):
    """The whole of one location, braces counted rather than guessed: the
    tap block holds an if block of its own, and looking for the first "\n    }"
    cut the file in half at that one."""
    at = text.find(head)
    if at < 0:
        return ''
    depth, i = 0, text.index('{', at)
    for j in range(i, len(text)):
        if text[j] == '{':
            depth += 1
        elif text[j] == '}':
            depth -= 1
            if depth == 0:
                return text[at:j + 1]
    return ''


live_path, shipped_path = sys.argv[1], sys.argv[2]
live = open(live_path).read()
try:
    shipped = open(shipped_path).read()
except OSError:
    shipped = ''

head = '    location = /tap {'
here, theirs = block_of(live, head), block_of(shipped, head)


def tidy(block):
    return '\n'.join(l.strip() for l in block.splitlines()
                     if l.strip() and not l.strip().startswith('#'))


if here:
    print('same' if tidy(here) == tidy(theirs) else 'theirs')
    raise SystemExit(0)
if not theirs:
    print('nothing-to-add')
    raise SystemExit(0)

# it is missing: add the zone it leans on, then the block itself
zone = 'limit_req_zone $binary_remote_addr zone=zigmon_tap:1m rate=60r/m;'
if 'zone=zigmon_tap' not in live.split('server {')[0]:
    at = live.index('server {')
    live = live[:at] + zone + '\n\n' + live[at:]
mark = '    location ~ "^/tap/'
if mark in live:
    live = live.replace(mark, theirs + '\n\n' + mark, 1)
else:
    at = live.rindex('}')
    live = live[:at] + theirs + '\n}' + live[at + 1:]
open(live_path, 'w').write(live)
print('added')
PATCH
)" || tap_state="failed"
            case "$tap_state" in
                same)   : ;;                      # already what this ships: nothing to say
                theirs) note "nginx: your own location = /tap is kept as it is (it differs from the one in this package)" ;;
                added)
                    if nginx -t >/dev/null 2>&1; then
                        run systemctl reload nginx
                        good "nginx: the one-tap header road is open at /tap"
                    else
                        warn "nginx refused the config after adding location = /tap; put back as it was"
                        run cp -a "$NGINX_CONF.zigmon-before" "$NGINX_CONF"
                    fi ;;
                *)      warn "nginx: could not read $NGINX_CONF to see whether /tap is there" ;;
            esac
        fi
        # (5.93.3) the audio gateways' roads, /gw/audio-fetch and /gw/audio-chunk: added where missing, with the
        # helper's own fixed text (the same the dashboard's list "The gateways' audio" puts in) - only this machine
        # inside until the dashboard writes the gateways' addresses into their list; nothing else of the file is
        # touched, the allow lines least of all. Put back as it was when nginx refuses the result.
        if [[ -f "$NGINX_CONF" ]]; then
            local gwaudio_state
            cp -a "$NGINX_CONF" "$NGINX_CONF.zigmon-before" 2>/dev/null || true
            gwaudio_state="$(python3 - "$NGINX_CONF" "$SOURCE_DIR/deploy/zigmon_root.py" <<'PATCH'
import importlib.util
import sys

live_path, helper = sys.argv[1], sys.argv[2]
spec = importlib.util.spec_from_file_location('zigmon_root_for_install', helper)
zr = importlib.util.module_from_spec(spec)
spec.loader.exec_module(zr)
text = open(live_path).read()
if zr.gw_audio_state(text) == 'present':
    print('same')
    raise SystemExit(0)
new, _said = zr.gw_audio_into(text)
open(live_path, 'w').write(new)
print('added')
PATCH
)" || gwaudio_state="failed"
            case "$gwaudio_state" in
                same) : ;;
                added)
                    if nginx -t >/dev/null 2>&1; then
                        run systemctl reload nginx
                        good "nginx: the audio gateways' roads are in at /gw/ (who may use them: Settings -> Firewall -> The gateways' audio)"
                    else
                        warn "nginx refused the config after adding the audio gateways' roads; put back as it was"
                        run cp -a "$NGINX_CONF.zigmon-before" "$NGINX_CONF"
                    fi ;;
                *)    warn "nginx: could not put the audio gateways' roads into $NGINX_CONF" ;;
            esac
        fi
        if [[ -f "$NGINX_CONF" ]] && ! grep -q 'client_max_body_size' "$NGINX_CONF"; then
            warn "$NGINX_CONF has no client_max_body_size; nginx's default 1m caps backup uploads - add 'client_max_body_size 6m;' to the server block"
        fi
        # php2shell (CVE-2026-109618, CVE-2026-109619, 21 October 2026): one
        # of the two is reached through PHP's own multipart parser, before any
        # page of the dashboard runs. Nothing here ever sends a multipart body
        # - every file picker on the page is read in the browser - so the
        # shape is refused in front of PHP. Added to a config that was
        # installed before this version existed, the same careful way as the
        # one-tap road above: written, tested, reloaded, and put back exactly
        # as it was if nginx will not have it.
        if [[ -f "$NGINX_CONF" ]] && [[ -z "$DRY_RUN" ]] \
                && ! grep -q 'content_type.*multipart' "$NGINX_CONF"; then
            cp -a "$NGINX_CONF" "$NGINX_CONF.zigmon-before-multipart"
            if python3 - "$NGINX_CONF" <<'MPATCH'
import re, sys
path = sys.argv[1]
text = open(path).read()
line = ('\n    # php2shell (CVE-2026-109618, CVE-2026-109619): PHP\'s own multipart\n'
        '    # parser is one of the two ways in, and nothing in this dashboard ever\n'
        '    # sends a multipart body - every file picker on the page is read in the\n'
        '    # browser and sent as JSON. Refused in front of PHP; costs nothing here.\n'
        '    if ($http_content_type ~* "^multipart/") { return 415; }\n')
# after client_max_body_size where there is one, otherwise before the first
# location of the server block - never inside a location, where it would
# cover one road and leave the rest open
at = text.find('client_max_body_size')
if at >= 0:
    at = text.index('\n', at) + 1
else:
    at = text.find('\n    location ')
    if at < 0:
        print('nowhere')
        raise SystemExit(1)
    at += 1
open(path, 'w').write(text[:at] + line + text[at:])
print('added')
MPATCH
            then
                if nginx -t >/dev/null 2>&1; then
                    run systemctl reload nginx
                    good "nginx now refuses multipart bodies in front of PHP (php2shell)"
                else
                    warn "nginx refused the config after adding the multipart rule; put back as it was"
                    run cp -a "$NGINX_CONF.zigmon-before-multipart" "$NGINX_CONF"
                fi
            else
                warn "could not find a place in $NGINX_CONF for the multipart rule; add by hand to the server block: if (\$http_content_type ~* \"^multipart/\") { return 415; }"
            fi
        fi
    }
    put_whole 644 "$SOURCE_DIR/deploy/zigmon.service" "$UNIT_FILE"
    [[ -n "$DRY_RUN" ]] || python_point_at "$ZIGMON_PY"
    run systemctl daemon-reload
    if [[ -f /etc/php-fpm.d/www.conf ]]; then
        ensure_php                       # 5.30: PHP 8.3.36, at every upgrade
    fi
    if [[ -z "$DRY_RUN" ]] && [[ -f /etc/php-fpm.d/www.conf ]]; then
        tune_php_fpm                     # 2.65: idle workers + opcache for the dashboard
        harden_php                       # 5.15: php2shell, and the version that mends it
        systemctl restart php-fpm >/dev/null 2>&1 || true
    fi
    write_system_stamp       # 5.44: before zigmon starts and looks at it
    start_service
    verify
    report_deploy_changes "$had"
    upgrade_finish           # 5.54: done (or root's helper says it)
}

do_uninstall() {
    [[ $EUID -eq 0 ]] || fail "run this as root"
    step "Removing zigmon (history in /var/lib/zigmon is kept)"
    run systemctl disable --now zigmon 2>/dev/null || true
    run systemctl disable --now zigmon-root.path zigmon-upgrade.path 2>/dev/null || true
    run rm -f /etc/systemd/system/zigmon-root.path /etc/systemd/system/zigmon-root.service \
        /etc/systemd/system/zigmon-upgrade.path /etc/systemd/system/zigmon-upgrade.service
    run rm -f /etc/sudoers.d/zigmon
    run rm -f /etc/profile.d/zz-zigmon-console.sh /etc/zigmon-console-login "$CONSOLE_SYSCTL"
    run rm -f "$SYSTEM_STAMP"
    run rm -f "$UNIT_FILE" "$LOGROTATE_FILE" "$BIN_LINK"
    # zigmon's SELinux modules go with it - its own and the local rules put in
    # from Settings - Security - SELinux (zigmon_local); the mode, the booleans
    # and the ports are the machine's and stay as they are
    if command -v semodule >/dev/null 2>&1 && semodule -l 2>/dev/null | awk '$1=="zigmon_server"{f=1} END{exit !f}'; then
        if run semodule -r zigmon_server; then
            good "SELinux: zigmon's module (zigmon_server) taken out of the policy"
        else
            warn "SELinux: zigmon's module could not be taken out: semodule -r zigmon_server"
        fi
    fi
    if command -v semodule >/dev/null 2>&1 && semodule -l 2>/dev/null | awk '$1=="zigmon_local"{f=1} END{exit !f}'; then
        if run semodule -r zigmon_local; then
            good "SELinux: zigmon's local rules (zigmon_local) taken out of the policy"
        else
            warn "SELinux: zigmon's local rules could not be taken out: semodule -r zigmon_local"
        fi
    fi
    run rm -rf "$LIB_DIR" "$WEB_DIR"
    if [[ -f "$NGINX_CONF" ]]; then
        run rm -f "$NGINX_CONF"
        run systemctl reload nginx 2>/dev/null || true
    fi
    run systemctl daemon-reload
    good "removed. Left in place: $CONFIG_DIR, /var/lib/zigmon, /var/log/zigmon, the $SERVICE_USER user"
    note "and the backups of the whole installation in /var/backups/zigmon, with the key that seals them in /var/lib/zigmon-root"
    note "rules zigmon put in the firewall stay too: turn them off on the dashboard first (Firewall and access) if you want them gone"
}

# ---------------------------------------------------------------------------
main() {
    if [[ -n "$DO_UNINSTALL" ]]; then do_uninstall; exit 0; fi
    if [[ -n "$DO_UPGRADE" ]]; then do_upgrade; exit 0; fi
    preflight
    gather_answers
    install_packages
    install_backup_tools
    install_nodejs
    create_user
    install_program
    ensure_python
    write_config
    create_mqtt_user
    allow_broker_reload
    install_service
    install_helpers
    install_time_tools
    install_console
    console_quiet
    install_web
    check_certificate
    configure_nginx
    configure_selinux
    configure_firewall
    write_system_stamp       # 5.44: before zigmon starts and looks at it
    start_service
    verify
    summary
}
main

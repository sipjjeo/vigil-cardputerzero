#!/bin/sh
# Build the VIGIL CardputerZero .deb (APPLaunch layout) from build/vigil.
set -eu
cd "$(dirname "$0")/.."
VERSION=${1:-1.0.0}
REV=${2:-1}
OUT=build/applauncher-packages
STAGE=$OUT/debian-vigil
SKILL=/home/user/.doubao/agent_mode/workspace/.user_skills/cardputer-zero-app

python3 "$SKILL/scripts/make_applauncher_package.py" \
  --app-name VIGIL --package vigil --version "$VERSION" --revision "$REV" \
  --binary build/vigil --wrapper-name run-vigil --icon assets/vigil.png \
  --out "$OUT" \
  --description "VIGIL — ARTEX on-call console for CardputerZero (LVGL 320x170). Approve or deny agent actions, watch live activity, findings and coverage radar for a remote ARTEX backend." \
  --maintainer "VIGIL <vigil@local>" >/dev/null

APP=$STAGE/usr/share/APPLaunch
# helper copies the binary under --wrapper-name; move it to bin/vigil and install a real wrapper
mv "$APP/bin/run-vigil" "$APP/bin/vigil"
chmod 755 "$APP/bin/vigil"
cat > "$APP/bin/run-vigil" <<'EOS'
#!/bin/sh
# VIGIL launcher wrapper for CardputerZero APPLaunch
set -eu
APP_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
cd "$APP_DIR"
exec "$APP_DIR/vigil" "$@"
EOS
chmod 755 "$APP/bin/run-vigil"
sed -i 's|^Exec=.*|Exec=bin/run-vigil|' "$APP/applications/vigil.desktop"

mkdir -p "$APP/share/vigil" "$STAGE/usr/share/doc/vigil"
cat > "$APP/share/vigil/config" <<'EOS'
# VIGIL first-run defaults. The per-user config ($HOME/.config/vigil/config)
# takes precedence; edit the host on the VIGIL login screen to save it there.
host=http://127.0.0.1:8787
user=
token=
# set to 1 to skip TLS certificate verification (self-signed ARTEX)
insecure=0
EOS
chmod 644 "$APP/share/vigil/config"

cp docs/README.md "$STAGE/usr/share/doc/vigil/README.md"
chmod 644 "$STAGE/usr/share/doc/vigil/README.md"

cat > "$STAGE/DEBIAN/postinst" <<'EOS'
#!/bin/sh
# VIGIL postinst: best-effort restart of the APPLaunch launcher session so the
# new entry shows up immediately.
set -e
if [ "$1" = "configure" ]; then
    OWNER=$(ps -eo user=,args= 2>/dev/null | awk '/[A]PPLaunch\/bin|[A]PPLaunch\.service|[A]pp_launch/{print $1}' | head -n1)
    if [ -z "$OWNER" ] || [ "$OWNER" = "root" ]; then
        OWNER=$(getent passwd pi m5stack 2>/dev/null | head -n1 | cut -d: -f1)
    fi
    if [ -n "$OWNER" ]; then
        UID_N=$(id -u "$OWNER" 2>/dev/null || true)
        if [ -n "$UID_N" ] && [ -S "/run/user/$UID_N/bus" ]; then
            runuser -u "$OWNER" -- env XDG_RUNTIME_DIR="/run/user/$UID_N" DBUS_SESSION_BUS_ADDRESS="unix:path=/run/user/$UID_N/bus" \
                systemctl --user restart APPLaunch.service >/dev/null 2>&1 || true
        fi
    fi
    if command -v systemctl >/dev/null 2>&1 && systemctl is-active --quiet APPLaunch.service 2>/dev/null; then
        systemctl restart APPLaunch.service >/dev/null 2>&1 || true
    fi
fi
exit 0
EOS
chmod 755 "$STAGE/DEBIAN/postinst"

DEB=$OUT/vigil_${VERSION}-${REV}_arm64.deb
dpkg-deb -b "$STAGE" "$DEB"
echo "$DEB"
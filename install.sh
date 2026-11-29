#!/bin/zsh
# Installs the bclm bundled with Bazuca Battery in a root-only folder, allows its 3 presets in sudo without a
# password, and sets a persistent limit (60% by default). Bazuca Battery runs it by itself the first time,
# asking for the administrator password:  sudo BATTERY_USER=<user> install.sh [limit]
set -e
[[ $EUID -eq 0 ]] || { echo "Run with sudo: sudo $0"; exit 1; }
USER_NAME=${BATTERY_USER:-${SUDO_USER:?run with sudo from your account}}
LIMIT=${1:-60}
SRC="$(dirname "$0")/bclm"
DST=/Library/PrivilegedHelperTools/bclm

install -o root -g wheel -m 755 "$SRC" "$DST"

TMP=$(mktemp)
cat > "$TMP" <<EOF
# Bazuca Battery (menu bar): only these 3 exact commands, without a password
$USER_NAME ALL=(root) NOPASSWD: $DST write 60, $DST write 80, $DST write 100
EOF
visudo -cf "$TMP"
install -o root -g wheel -m 440 "$TMP" /etc/sudoers.d/battery
rm -f "$TMP" /etc/sudoers.d/charge  # the rule's old name

# The command in PATH points to the root copy (not a binary the user could swap).
ln -sf "$DST" /usr/local/bin/bclm

# Set the limit again at every startup (LaunchDaemon com.zackelia.bclm, pointing to $DST).
"$DST" unpersist 2>/dev/null || true
"$DST" write "$LIMIT"
"$DST" persist
echo "ok — limit: $("$DST" read)%"

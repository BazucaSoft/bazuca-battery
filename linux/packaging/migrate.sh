#!/bin/sh
# Bazuca Battery: run by the .deb and .rpm after installing. Before the packages, it was installed by hand
# (install.sh and `sudo make install` under /usr/local). What that left would shadow the package: its service ran
# the old helper and its app came first in the PATH. Only files that are recognisably Bazuca Battery's are removed.
set -u
if grep -qs "bazuca-battery-helper" /etc/sudoers.d/bazuca-battery; then
    rm -f /etc/sudoers.d/bazuca-battery
fi
if grep -qs "/usr/local/sbin/bazuca-battery-helper" /etc/systemd/system/bazuca-battery.service; then
    systemctl disable bazuca-battery.service >/dev/null 2>&1 || true
    rm -f /etc/systemd/system/bazuca-battery.service
fi
for old in /usr/local/sbin/bazuca-battery-helper /usr/local/bin/bazuca-battery \
           /usr/local/lib/bazuca-battery/bazuca-battery-helper; do
    if [ -f "$old" ] && grep -qs "bazuca" "$old"; then rm -f "$old"; fi
done
rm -f /usr/local/lib/bazuca-battery/install.sh /usr/local/lib/bazuca-battery/bazuca-battery.service
rmdir /usr/local/lib/bazuca-battery 2>/dev/null || true
rm -rf /usr/local/share/bazuca-battery
rm -f /usr/local/share/applications/bazuca-battery.desktop /usr/local/share/icons/hicolor/*/apps/bazuca-battery.png

# The limit chosen before (/var/lib/bazuca-battery/limit) is kept; set it again at every startup.
systemctl daemon-reload >/dev/null 2>&1 || true
systemctl enable bazuca-battery.service >/dev/null 2>&1 || true
exit 0

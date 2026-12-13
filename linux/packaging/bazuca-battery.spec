# Built by `make rpm` from an installed tree (%{root}).
Name:           bazuca-battery
Version:        %{version}
Release:        1
Summary:        Limit how far the battery charges
License:        MIT
URL:            https://github.com/BazucaSoft/bazuca-battery
Requires:       polkit
Recommends:     PackageKit

%description
A top bar icon with three charge limits (60%, 80%, 100%) to keep a laptop that is always plugged in healthy.
Works on laptops whose kernel driver has a charge limit (ThinkPad, ASUS, Dell, Framework, System76…) and on Intel
Macs. The limit is set again at every startup, and the app updates itself.

%install
cp -a %{root}/. %{buildroot}/

%post
/usr/libexec/bazuca-battery/migrate.sh

%preun
if [ $1 -eq 0 ]; then
    systemctl disable bazuca-battery.service >/dev/null 2>&1 || true
    # Without the app nothing could change the limit again: back to a full charge, and close the icon.
    /usr/libexec/bazuca-battery/bazuca-battery-helper write 100 >/dev/null 2>&1 || true
    pkill -x bazuca-battery >/dev/null 2>&1 || true
fi

%postun
systemctl daemon-reload >/dev/null 2>&1 || true
if [ $1 -eq 0 ]; then
    rm -rf /var/lib/bazuca-battery
fi

%files
/usr/bin/bazuca-battery
/usr/libexec/bazuca-battery
/usr/share/bazuca-battery
/usr/share/applications/bazuca-battery.desktop
/usr/share/icons/hicolor/*/apps/bazuca-battery.png
/usr/share/polkit-1/actions/com.bazucasoft.battery.policy
/usr/lib/systemd/system/bazuca-battery.service
/etc/xdg/autostart/bazuca-battery.desktop
%doc /usr/share/doc/bazuca-battery

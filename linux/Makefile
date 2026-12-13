# Bazuca Battery for Linux.
#   make               builds bazuca-battery (the top bar icon) and bazuca-battery-helper (root, run through pkexec)
#   sudo make install  installs under PREFIX (/usr/local) with the polkit action and the startup service, and
#                      enables the service; the app starts at every login
#   make deb / rpm     the packages the GitHub releases carry (PREFIX=/usr); those update from inside the app
# Needs the development files of GLib, libsoup 3 and json-glib (Debian/Ubuntu: libglib2.0-dev libsoup-3.0-dev
# libjson-glib-dev; Fedora: glib2-devel libsoup3-devel json-glib-devel). The version is the Mac app's (../Info.plist).
PREFIX ?= /usr/local
BINDIR = $(PREFIX)/bin
LIBEXECDIR = $(PREFIX)/libexec/bazuca-battery
DATADIR = $(PREFIX)/share
HELPER = $(LIBEXECDIR)/bazuca-battery-helper
ICONDIR = $(DATADIR)/bazuca-battery/icons
# polkit only reads its actions here, whatever the PREFIX; systemd's own units go to /usr/lib, an admin's to /etc.
POLKITDIR = /usr/share/polkit-1/actions
UNITDIR ?= $(if $(filter /usr,$(PREFIX)),/usr/lib/systemd/system,/etc/systemd/system)
SIZES = 16 32 64 128 256 512

# How this copy updates: deb or rpm (installs the new package through PackageKit) or source (opens the release page).
CHANNEL ?= source
VERSION := $(shell sed -n 's:.*<key>CFBundleShortVersionString</key><string>\([^<]*\)</string>.*:\1:p' ../Info.plist)
DEB_ARCH ?= $(shell dpkg --print-architecture 2>/dev/null || echo amd64)
RPM_ARCH ?= $(shell uname -m)
ASSET_deb = bazuca-battery_%s-1_$(DEB_ARCH).deb
ASSET_rpm = bazuca-battery-%s-1.$(RPM_ARCH).rpm
ASSET_source =

CFLAGS ?= -O2 -Wall -Wextra
DEFS = -DVERSION='"$(VERSION)"' -DCHANNEL='"$(CHANNEL)"' -DASSET='"$(ASSET_$(CHANNEL))"' -DBINDIR='"$(BINDIR)"' \
	-DHELPER='"$(HELPER)"' -DICONDIR='"$(ICONDIR)"'
LIBS = gio-2.0 libsoup-3.0 json-glib-1.0

all: bazuca-battery bazuca-battery-helper

bazuca-battery: main.c update.c update.h ../Info.plist
	$(CC) $(CFLAGS) $(DEFS) -o $@ main.c update.c $(shell pkg-config --cflags --libs $(LIBS)) $(LDFLAGS)

bazuca-battery-helper: helper.c
	$(CC) $(CFLAGS) -o $@ helper.c $(LDFLAGS)

install: all
	install -d $(DESTDIR)$(BINDIR) $(DESTDIR)$(LIBEXECDIR) $(DESTDIR)$(ICONDIR) $(DESTDIR)$(POLKITDIR) \
		$(DESTDIR)$(UNITDIR) $(DESTDIR)$(DATADIR)/applications $(DESTDIR)/etc/xdg/autostart \
		$(DESTDIR)$(DATADIR)/doc/bazuca-battery
	install -m 755 bazuca-battery $(DESTDIR)$(BINDIR)/
	install -m 755 bazuca-battery-helper packaging/migrate.sh $(DESTDIR)$(LIBEXECDIR)/
	install -m 644 icons/*-symbolic.svg $(DESTDIR)$(ICONDIR)/
	for s in $(SIZES); do install -d $(DESTDIR)$(DATADIR)/icons/hicolor/$${s}x$${s}/apps && \
		install -m 644 icons/bazuca-battery-$$s.png $(DESTDIR)$(DATADIR)/icons/hicolor/$${s}x$${s}/apps/bazuca-battery.png; done
	sed 's|@HELPER@|$(HELPER)|' com.bazucasoft.battery.policy.in > $(DESTDIR)$(POLKITDIR)/com.bazucasoft.battery.policy
	sed 's|@HELPER@|$(HELPER)|' bazuca-battery.service.in > $(DESTDIR)$(UNITDIR)/bazuca-battery.service
	chmod 644 $(DESTDIR)$(POLKITDIR)/com.bazucasoft.battery.policy $(DESTDIR)$(UNITDIR)/bazuca-battery.service
	install -m 644 bazuca-battery.desktop $(DESTDIR)$(DATADIR)/applications/
	install -m 644 bazuca-battery.desktop $(DESTDIR)/etc/xdg/autostart/
	install -m 644 ../LICENSE $(DESTDIR)$(DATADIR)/doc/bazuca-battery/copyright
	@if [ -z "$(DESTDIR)" ]; then systemctl daemon-reload && systemctl enable bazuca-battery.service; fi

uninstall:
	-systemctl disable bazuca-battery.service
	rm -f $(BINDIR)/bazuca-battery $(DATADIR)/applications/bazuca-battery.desktop \
		/etc/xdg/autostart/bazuca-battery.desktop $(DATADIR)/icons/hicolor/*/apps/bazuca-battery.png \
		$(POLKITDIR)/com.bazucasoft.battery.policy $(UNITDIR)/bazuca-battery.service
	rm -rf $(LIBEXECDIR) $(DATADIR)/bazuca-battery $(DATADIR)/doc/bazuca-battery

# The packages are built for /usr and with their channel, so the app knows how to update itself.
DEB = build/bazuca-battery_$(VERSION)-1_$(DEB_ARCH).deb
deb:
	$(MAKE) clean && $(MAKE) PREFIX=/usr CHANNEL=deb
	rm -rf build/deb && $(MAKE) install PREFIX=/usr CHANNEL=deb DESTDIR=$(CURDIR)/build/deb
	chmod -R go-w build/deb
	install -d build/deb/DEBIAN
	sed -e 's/@VERSION@/$(VERSION)/' -e 's/@ARCH@/$(DEB_ARCH)/' packaging/debian-control > build/deb/DEBIAN/control
	install -m 755 packaging/debian-postinst build/deb/DEBIAN/postinst
	install -m 755 packaging/debian-prerm build/deb/DEBIAN/prerm
	install -m 755 packaging/debian-postrm build/deb/DEBIAN/postrm
	dpkg-deb --root-owner-group --build build/deb $(DEB)

rpm:
	$(MAKE) clean && $(MAKE) PREFIX=/usr CHANNEL=rpm
	rm -rf build/rpm && $(MAKE) install PREFIX=/usr CHANNEL=rpm DESTDIR=$(CURDIR)/build/rpm/root
	chmod -R go-w build/rpm/root
	rpmbuild -bb --define "_topdir $(CURDIR)/build/rpm" --define "root $(CURDIR)/build/rpm/root" \
		--define "version $(VERSION)" --target $(RPM_ARCH) packaging/bazuca-battery.spec
	cp build/rpm/RPMS/$(RPM_ARCH)/*.rpm build/

clean:
	rm -f bazuca-battery bazuca-battery-helper

.PHONY: all install uninstall deb rpm clean

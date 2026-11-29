# Builds "Bazuca Battery.app" for Intel Macs (macOS 12+) and installs it in /Applications: make
# `make zip` makes Bazuca-Battery.zip for a GitHub release instead.
# The bundle is put together in a new folder and moved into place: rewriting the binary in place makes the
# kernel kill the next launch (cached signature no longer matches, OS_REASON_CODESIGNING).
# Personal settings go in local.mk (not in git), for example:
#   SIGN = Apple Development          sign with your certificate (Xcode › Settings › Apple Accounts); with the
#                                     default ad-hoc signature macOS asks for the permissions again after every build
#   OTHER = user@intel-mac.local      `make other` builds here and installs on that Mac instead, restarting its
#                                     LaunchAgent ~/Library/LaunchAgents/local.battery.plist
NAME = battery
EXE = Bazuca Battery
APP = /Applications/Bazuca Battery.app
TMP = $(NAME).app.tmp
ZIP = Bazuca-Battery.zip
SIGN = -
-include local.mk
RESTART = launchctl bootout gui/$$(id -u)/local.$(NAME) 2>/dev/null; sleep 2; launchctl bootstrap gui/$$(id -u) ~/Library/LaunchAgents/local.$(NAME).plist

install: bundle
	rm -rf "$(APP)" && mv $(TMP) "$(APP)"

# The app for a GitHub release, always ad-hoc signed: $(ZIP)
zip:
	$(MAKE) bundle SIGN=-
	rm -rf zip.tmp && mkdir zip.tmp && mv $(TMP) "zip.tmp/$(EXE).app"
	ditto -c -k --keepParent "zip.tmp/$(EXE).app" $(ZIP)
	rm -rf zip.tmp

bundle:
	rm -rf $(TMP) && mkdir -p $(TMP)/Contents/MacOS $(TMP)/Contents/Resources
	swiftc -O -swift-version 5 -target x86_64-apple-macos12.0 -o "$(TMP)/Contents/MacOS/$(EXE)" *.swift
	strip -x "$(TMP)/Contents/MacOS/$(EXE)"
	cp Info.plist $(TMP)/Contents/
	cp LICENSE $(TMP)/Contents/Resources/
	cp $(NAME).icns $(TMP)/Contents/Resources/
	cp install.sh bclm bclm-LICENSE $(TMP)/Contents/Resources/
	codesign -s "$(SIGN)" -f $(TMP)

other: bundle
	@[ -n "$(OTHER)" ] || { echo "Set OTHER = user@host in local.mk"; exit 1; }
	ssh $(OTHER) 'rm -rf /Applications/$(TMP)'
	scp -rq $(TMP) $(OTHER):/Applications/$(TMP)
	ssh $(OTHER) 'rm -rf "$(APP)" && mv /Applications/$(TMP) "$(APP)" && { $(RESTART); }'
	rm -rf $(TMP)

# Publishes v$(VERSION) on GitHub with $(ZIP) (needs gh with push access): change CFBundleShortVersionString in
# Info.plist and commit first. The notes list the commits since the previous release.
VERSION = $(shell /usr/libexec/PlistBuddy -c "Print CFBundleShortVersionString" Info.plist)
release:
	@[ -z "$$(git status --porcelain)" ] || { echo "Commit your changes first."; exit 1; }
	@! gh release view v$(VERSION) >/dev/null 2>&1 || { echo "v$(VERSION) exists: change CFBundleShortVersionString in Info.plist."; exit 1; }
	git push -q
	$(MAKE) zip
	git fetch -q --tags
	N=$$(mktemp) && PREV=$$(git describe --tags --abbrev=0 2>/dev/null || true) && \
		{ git log --format='- %s' $${PREV:+$$PREV..}HEAD; printf '\nInstall and requirements: see the README.\n'; } > $$N && \
		gh release create v$(VERSION) $(ZIP) --title "$(EXE) $(VERSION)" --notes-file $$N; rm -f $$N
	rm -f $(ZIP)

.PHONY: install release zip bundle other

# Builds "Bazuca Battery.app" for Intel Macs (macOS 12+) and installs it in /Applications: make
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
SIGN = -
-include local.mk
RESTART = launchctl bootout gui/$$(id -u)/local.$(NAME) 2>/dev/null; sleep 2; launchctl bootstrap gui/$$(id -u) ~/Library/LaunchAgents/local.$(NAME).plist

install: bundle
	rm -rf "$(APP)" && mv $(TMP) "$(APP)"

bundle:
	rm -rf $(TMP) && mkdir -p $(TMP)/Contents/MacOS $(TMP)/Contents/Resources
	swiftc -O -swift-version 5 -target x86_64-apple-macos12.0 -o "$(TMP)/Contents/MacOS/$(EXE)" *.swift
	strip -x "$(TMP)/Contents/MacOS/$(EXE)"
	cp Info.plist $(TMP)/Contents/
	cp $(NAME).icns $(TMP)/Contents/Resources/
	cp install.sh bclm bclm-LICENSE $(TMP)/Contents/Resources/
	codesign -s "$(SIGN)" -f $(TMP)

other: bundle
	@[ -n "$(OTHER)" ] || { echo "Set OTHER = user@host in local.mk"; exit 1; }
	ssh $(OTHER) 'rm -rf /Applications/$(TMP)'
	scp -rq $(TMP) $(OTHER):/Applications/$(TMP)
	ssh $(OTHER) 'rm -rf "$(APP)" && mv /Applications/$(TMP) "$(APP)" && { $(RESTART); }'
	rm -rf $(TMP)

.PHONY: install bundle other

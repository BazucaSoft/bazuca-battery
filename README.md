# Bazuca Battery

> **Intel Macs only.** It sets the charge limit through the SMC key `BCLM`, which only exists on Intel Macs.

Limits how far the battery charges, from the menu bar — keeps a Mac that is always plugged in healthy.

![The Bazuca Battery menu: battery and health, and the three charge limits](screenshots/01-charge-limits.webp)

## Features

- **Server — 60%**: always plugged in (recommended for a Mac used as a server)
- **Balanced — 80%**: mixed use
- **Full charge — 100%**: only before unplugging
- The limit is kept across restarts.

## Requirements

**Intel Macs only**, macOS 12 or later.

## Install

1. Download `Bazuca-Battery.zip` from the [latest release](../../releases/latest) and unzip it.
2. Move **Bazuca Battery.app** to **Applications** and open it.
3. macOS will say it can't verify the developer: Bazuca Soft apps are free and not notarized by Apple. Open
**System Settings › Privacy & Security**, scroll down and click **Open Anyway** next to "Bazuca Battery" (only the first time).
4. The first time, it asks for your administrator password to install its helper (see below).
5. To start it at login: **System Settings › Users & Groups › Login Items › +** and choose Bazuca Battery.

Because the app isn't signed with a paid Apple certificate, macOS asks for the permissions again after each update.

## Build from source

Requires Xcode (the command line tools alone lack `actool`, used for the icon).

```sh
make            # builds and installs /Applications/Bazuca Battery.app
```

Optional `local.mk` (ignored by git) for your own settings, for example `SIGN = Apple Development` to sign with
your certificate so the permissions survive rebuilds.

## How it works

Bazuca Battery bundles [bclm](https://github.com/zackelia/bclm) (MIT, © Zack Elia — see `bclm-LICENSE`). On first use
`install.sh` copies it to `/Library/PrivilegedHelperTools/bclm` (owned by root), adds a sudoers rule that allows only
`bclm write 60`, `80` and `100` without a password, and makes the limit persist across restarts.

## License

MIT — see [LICENSE](LICENSE). © 2026 Francisco Pedroso (Bazuca Soft).

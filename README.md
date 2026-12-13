# Bazuca Battery

Limits how far the battery charges, from the menu bar or the top bar — keeps a laptop that is always plugged in
healthy. For **Intel Macs** (macOS 12+) and for **Linux** laptops whose battery driver has a charge limit.

![The Bazuca Battery menu: battery and health, and the three charge limits](screenshots/01-charge-limits.webp)

## Features

- **Server — 60%**: always plugged in (recommended for a Mac used as a server)
- **Balanced — 80%**: mixed use
- **Full charge — 100%**: only before unplugging
- The limit is kept across restarts.

## Requirements

- **Mac:** Intel Macs only, macOS 12 or later. It sets the limit through the SMC key `BCLM`, which only exists on
  Intel Macs.
- **Linux:** see [which computers](#which-computers). Packages for x86_64 and ARM64.

## Install on the Mac

1. Download `Bazuca-Battery.zip` from the [latest release](../../releases/latest) and unzip it.
2. Move **Bazuca Battery.app** to **Applications** and open it.
3. macOS will say it can't verify the developer: Bazuca Soft apps are free and not notarized by Apple. Open
**System Settings › Privacy & Security**, scroll down and click **Open Anyway** next to "Bazuca Battery" (only the first time).
4. The first time, it asks for your administrator password to install its helper (see below).
5. To start it at login: **System Settings › Users & Groups › Login Items › +** and choose Bazuca Battery.

Because the app isn't signed with a paid Apple certificate, macOS asks for the permissions again after each update.

## Install on Linux

For Ubuntu, Linux Mint, Debian, Pop!_OS and other distributions based on them:

1. Download `bazuca-battery_<version>_amd64.deb` (`_arm64` on ARM) from the [latest release](../../releases/latest).
2. Open it: on Ubuntu the App Center opens it, click **Install**. Or in a terminal:
   `sudo apt install ./bazuca-battery_*_amd64.deb`

On Fedora and openSUSE: download `bazuca-battery-<version>.x86_64.rpm` (`aarch64` on ARM) and
`sudo dnf install ./bazuca-battery-*.rpm` (`sudo zypper install` on openSUSE).

It starts at every login, as an icon in the top bar. It updates itself: when there's a new version, its menu says
so, and the system asks for your password to install it. Ubuntu 22.04 or later, Debian 12 or later, Fedora 38 or later.

The icon needs a top bar that shows app icons: KDE, Cinnamon (Mint), Xfce, MATE, Budgie and Ubuntu do; on other
GNOME desktops (Fedora, Debian) turn on the AppIndicator extension. If it can't show its icon, Bazuca Battery says so.

### Which computers

Laptops whose kernel driver lets the charge be limited (`charge_control_end_threshold`): Lenovo ThinkPad, ASUS,
Dell, Framework, System76, Huawei, Samsung, LG, MSI and others — and Intel Macs, through the SMC. Some drivers only
accept certain values. On other laptops (many HP and Acer, Lenovo IdeaPad) the menu says the computer can't limit
its charge.

## Build from source

Requires Xcode (the command line tools alone lack `actool`, used for the icon).

```sh
make            # builds and installs /Applications/Bazuca Battery.app
```

Optional `local.mk` (ignored by git) for your own settings, for example `SIGN = Apple Development` to sign with
your certificate so the permissions survive rebuilds.

The Linux version is in [`linux/`](linux) (C with GLib, libsoup and json-glib):

```sh
sudo apt install build-essential libglib2.0-dev libsoup-3.0-dev libjson-glib-dev   # Fedora: glib2-devel libsoup3-devel json-glib-devel
make -C linux && sudo make -C linux install      # or: make -C linux deb / rpm
```

GitHub Actions build the .deb and .rpm packages and attach them to each release that `make release` publishes.

## How it works

**Linux:** a small helper (`bazuca-battery-helper`) writes the limit to the battery driver, or to the SMC on Intel
Macs. The app runs it through polkit (`pkexec`): the person at the computer can change the limit without a password,
anyone else needs an administrator's. A startup service sets the chosen limit again at every boot.

**Mac:**

Bazuca Battery bundles [bclm](https://github.com/zackelia/bclm) (MIT, © Zack Elia — see `bclm-LICENSE`). On first use
`install.sh` copies it to `/Library/PrivilegedHelperTools/bclm` (owned by root), adds a sudoers rule that allows only
`bclm write 60`, `80` and `100` without a password, and makes the limit persist across restarts.

## License

MIT — see [LICENSE](LICENSE). © 2026 Francisco Pedroso (Bazuca Soft).

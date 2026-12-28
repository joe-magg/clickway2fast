# clickway2fast

**clickway2fast** (`cw2f`) is an autoclicker for **KDE Plasma 6 on Wayland**, written in
[Blood](https://github.com/anomalyco/blood). It uses KDE's GlobalShortcuts portal for the toggle
shortcut and a mouse-only system helper for clicks. No root prompt on launch or when changing the
shortcut.

![clickway2fast GUI](docs/screenshot.png)

## Features

- **Start / Stop** — toggle clicking; **Ctrl-Q** quits.
- **Speed** — presets 1 / 5 / 10 / 20 / 50 / 100 CPS plus a typed 1–100 CPS box; applies live,
  invalid input reverts on Enter or focus loss.
- **Mouse button** — Left / Right / Middle.
- **Shortcut** — KDE-managed via **Change** (or System Settings → Shortcuts → clickway2fast).
- **Retry** — reconnects the helper or reopens `/dev/uinput`.
- **Mouse-only helper** — `cw2f-helper` opens only `/dev/uinput` and never reads keyboards or evdev.
  It runs as a systemd service installed once by the package; the GUI runs unprivileged.

## Permissions

- **Shortcut:** handled by KDE's XDG GlobalShortcuts portal; no keyboard capture, no root/polkit
  prompt to change it.
- **Clicks:** `cw2f-helper` is sandboxed to `/dev/uinput`, accepts mouse-click commands only, and
  serves only the active local seat's user. Same-user processes can request clicks but cannot read
  keyboards or inject keys.

## Install (Fedora RPM)

Download the latest `.rpm` from
[Releases](https://github.com/joe-magg/clickway2fast/releases), then:

```sh
sudo dnf install ./clickway2fast-*.rpm
```

Installs the GUI and enables/starts `cw2f-helper.service`. Building and packaging live in
[docs/BUILDING.md](docs/BUILDING.md).

## CLI Usage

```sh
clickway2fast
clickway2fast --cps 50 --button right
```

## Limitations

- **KDE Plasma 6 Wayland only**; no fallback for other compositors. The portal provides keyboard
  shortcuts only (no mouse-button hotkeys).
- x86-64 only for now.

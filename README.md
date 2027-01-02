<img src="docs/images/logo.svg" width="112" alt="TOTK: Unbound logo: a gold letter U on emerald green">

# TOTK: Unbound

TOTK Unbound is an unofficial PC port of *The Legend of Zelda: Tears of the Kingdom* for Windows and Linux. It is a static
recompilation (a "recomp"): the game runs as a native PC program, without an emulator. It adds online co-op (beta),
ray tracing, a free camera and mod support. You bring your own game files.

Until version 2.0 it was called **TotK Recomp SLOPPY ADDITIONS**. It is a separate project from TotK Recomp, with its
own releases.

**[Download for Windows][latest-release]** (the file ending in `windows.zip`) · **[Download for Linux][latest-release]** (experimental) · [Discord](https://discord.gg/SwQAXwrNHd)

[![Latest release](https://img.shields.io/github/v/release/EmperorRK/TOTK-Unbound?label=latest%20release)][latest-release]
[![Downloads](https://img.shields.io/github/downloads/EmperorRK/TOTK-Unbound/total)][latest-release]

> [!IMPORTANT]
> **No game files are included.** Use your own legally obtained base game and update, dumped from your console. We don't
> provide dumping instructions. The program built on your PC contains game data: keep it private.

This is an unofficial fan project. It is not affiliated with, endorsed by or sponsored by Nintendo.

## What it adds

- **[Online co-op](docs/online.md)** (beta): two to four friends in one world, up to eight, with voice chat and trading.
- **[Ray tracing](docs/graphics-suite.md#hardware-ray-tracing-experimental)** (experimental) and a full set of
  [graphics options](docs/features.md#graphics-suite), with DLSS and FSR.
- **[Free camera and photo mode](docs/features.md#free-camera-and-photo-mode)**: fly, pause the world, focus, record camera paths.
- **[Inventory+](docs/inventory-plus.md)**: new inventory screens with search, and armor you can try on first.
- **[Mods](docs/mods.md)**: TKMM archives, texture packs and [ZGW](docs/zgw.md#player-guide) on game 1.2.1 and 1.4.3.
- **[TotK Companion](docs/companion.md)**: saves, mods, a map of your progress and problem reports in one window.

[What's in 2.0.3](#whats-in-203) · [Every feature, and where to find it](docs/features.md) · [The whole menu in pictures](docs/settings-gallery.md)

| Place up to 32 lights, in any color | Fly the camera anywhere |
|---|---|
| [![The Placed lights page of the F1 menu, with a color picker](docs/images/front/placed-lights.png)](docs/settings-gallery.md#placed-lights) | [![The Free camera page of the F1 menu](docs/images/front/free-camera.png)](docs/settings-gallery.md#camera) |

## Installing

**You need:** game update **1.2.1** (most tested) or **1.4.3**, Windows 10 or later, a graphics card with Vulkan 1.3, and
about 36 GiB free during setup (20 GiB after).

1. Download `TOTK-Unbound-<version>-windows.zip` from the [latest release][latest-release] and unpack it.
2. Start `TotK-Setup.exe`. If SmartScreen warns about an unsigned app, choose *More info*, then *Run anyway*.
3. Pick your game files and an install folder, and press *Start*. Setup builds the game once.
4. Play `totk.exe` from the install folder. **F1** opens the settings menu.

Game **1.1.0** is accepted but untested here; **1.5.0** does not work yet ([request #52](https://github.com/EmperorRK/TOTK-Unbound/issues/52)).

<a id="linux-experimental"></a><a id="updating"></a><a id="antivirus-warnings"></a>

**More help:** [full requirements and steps](docs/install.md) · [Linux](docs/install.md#linux-experimental) ·
[updating](docs/install.md#updating) · [antivirus warnings](docs/install.md#antivirus-warnings) · [controls](docs/controls.md)

<a href="https://recomplauncher.com"><picture><source media="(prefers-color-scheme: dark)" srcset="https://recomplauncher.com/assets/press/launcher/badge-light.svg"><img alt="Get it on RecompLauncher" src="https://recomplauncher.com/assets/press/launcher/badge-dark.svg" height="48"></picture></a>

## What's in 2.0.3

- **ZGW patches page and gameplay clips:** Zelda's own right arm is a choice (*F1 › Mods › ZGW patches*), and clips have
  settings for size, frame rate, length and sound (*F1 › Camera › Photos*).
- **Armor, items and enemies:** saved outfits go on exactly as saved, food shows its hearts and stamina, and the actor
  watcher sets the health of enemies (*F1 › Game*).
- **Fixes:** crashes while changing armor and with some modded models, co-op beside Master Cycle Zero on 1.2.1, and
  on-screen messages in your menu language.

Updating from 1.9.x to 2.0.x builds the game's code again, which takes about as long as a first install.
[Every release](CHANGELOG.md) · [Roadmap](ROADMAP.md)

> [!WARNING]
> **Copy your save before you play co-op.** What happens in a room stays in your save, and *Shared progress* changes it for
> good. Everyone needs the same game version. Read [what it does to your save](docs/online.md#what-it-does-to-your-save)
> and the [known problems](docs/online.md#known-problems).

## Suggesting a feature

[Open a feature request](https://github.com/EmperorRK/TOTK-Unbound/issues/new?template=5-feature.yml) or post in
`#feature-suggestions` on [Discord](https://discord.gg/SwQAXwrNHd). The [roadmap](ROADMAP.md) shows what is already planned.

<a id="known-limitations"></a>

## Reporting a problem

1. Check the [known limitations](docs/features.md#known-limitations). Most visual bugs come from one graphics option: turn
   them off one at a time.
2. Press **Ctrl+F8** right after it happens, or open **Companion → Report a problem** after a crash. Both save a ZIP with
   the log and your settings. Look through it for personal information before you share it.
3. [Open an issue](https://github.com/EmperorRK/TOTK-Unbound/issues/new/choose) with that ZIP, the port version and game update (*F1 › System › General*), your
   graphics card and driver, and the steps that cause it.

For setup questions, ask in `#recomp-help` on [Discord](https://discord.gg/SwQAXwrNHd). Testers: [tester guide](docs/tester-guide.md).

## Community performance

Players share 60-second runs made with **Ctrl+F11**. [See the results and add yours](docs/benchmarks.md).

## Developing

[How it works](docs/architecture.md) · [Building from source](docs/building.md) · [Contributing](CONTRIBUTING.md) ·
[All documents](docs/README.md)

## Support the project

If you enjoy TOTK: Unbound, you can [leave EmperorRK a tip on DonationAlerts](https://www.donationalerts.com/r/emperorrk).
Tips are optional. All features remain free.

## License

TOTK: Unbound is developed by [EmperorRK](https://github.com/EmperorRK). It began as a fork of
[TotK Recomp](https://github.com/valentderah/totk-pc-recomp) by valentderah and has been almost completely rewritten since.
It still includes some work by valentderah and the contributors from before version 2.0.

The code is under the [MIT License](LICENSE). Code from other projects keeps its own licence, listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Nintendo, *The Legend of Zelda* and *Tears of the Kingdom* are trademarks
of Nintendo. The U in the logo is from [Hylia Serif](https://artsyomni.com/hyliaserif), a free font by Omni Jacala.

[latest-release]: https://github.com/EmperorRK/TOTK-Unbound/releases/latest

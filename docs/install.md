# Install and update

The short version is on the [main page](../README.md#installing).

On this page: [Windows](#windows) · [Linux (experimental)](#linux-experimental) · [Updating](#updating) · [Antivirus warnings](#antivirus-warnings)

## Windows

**Requirements:** Windows 10 or later, an x86-64 CPU with SSE4.2 (AVX2/FMA machines get a faster build), a GPU with
Vulkan 1.3 (`VK_EXT_external_memory_host` recommended: without it the game copies its memory pools and runs slower), and
about 36 GiB free during setup (20 GiB after). For Linux see [Linux (experimental)](#linux-experimental).

1. Download `TOTK-Unbound-<version>-windows.zip` from the [latest release][latest-release] and unpack it.
2. Start `TotK-Setup.exe`. If SmartScreen warns about an unsigned app, choose *More info*, then *Run anyway*. If an
   antivirus program reports a trojan, see [Antivirus warnings](#antivirus-warnings).
3. Pick your game files (**1.2.1** or **1.4.3** recommended, **1.1.0** untested), the language and an install folder, and
   press *Start*. The setup builds the game once. With an NVIDIA RTX GPU it also downloads NVIDIA DLSS, unless you untick
   *Download NVIDIA DLSS*; turn DLSS on in the menu (F1). With *Download AMD FSR 4* ticked (the default with an AMD GPU)
   it downloads AMD's FSR SDK libraries; in the menu, pick *AMD FSR 4* as the *3D scene upscaler*.
4. Play `totk.exe` from the install folder. `F1` opens the settings menu; the controls are in
   [docs/controls.md](controls.md).

## Linux (experimental)

> [!NOTE]
> **The Linux download is experimental.** It is built from the same code as the Windows release and players run it,
> but it is tested less than Windows. Report what breaks in a
> [bug report](https://github.com/EmperorRK/TOTK-Unbound/issues/new/choose) with `logs/totk.log`
> from the install folder.

**Requirements:** x86-64 Linux 6.7 or later (SteamOS 3.8 qualifies), glibc 2.34 or later, a Vulkan 1.3 driver (Mesa
RADV or NVIDIA) and the same disk space as on Windows.

1. Download `TOTK-Unbound-<version>-linux-x86_64.AppImage` from the [latest release][latest-release].
2. Make it executable (`chmod +x`, or *Properties › Allow executing*) and start it from a desktop session. On a Steam
   Deck, use Desktop Mode.
3. Pick the game files and an install folder as on Windows. The setup builds the game there; start `totk` in that folder.

**What does not work on Linux:**

- **In-game updates.** *F1 › System › General* says updates are not supported. To update, download the new AppImage
  and run it on your existing install folder. Saves, settings and mods are kept.
- **FSR 4.** AMD ships its FSR 4 library for Windows only, so the upscaler turns itself off. FSR 3 is unaffected.
- **DLSS download.** The setup does not fetch NVIDIA DLSS on Linux. DLSS works only if you place
  `libnvidia-ngx-dlss.so.<version>` beside `totk` yourself.
- **AMD GPU readings** (temperature, clocks) in the performance overlay. NVIDIA readings and frame times work.
- **The loading window** the game shows while it starts is Windows only; on Linux the game window opens when it is ready.
- **Not checked by us:** the Steam Deck (players run it there), HDR, long play sessions, and the newer features (graphics suite, free
  camera, frame generation) on Linux drivers.

Building from source instead: [docs/building.md](building.md#linux-in-progress).

## Updating

Back up `profile/save` first. Both platforms keep your saves, settings and mods when you select the existing install folder.

| Platform | How to update |
|---|---|
| Windows | Use **F1 → System → General** (**F1 → General → Updates** in 1.8.0 and earlier) or run the setup from the latest `-windows.zip`. |
| [Linux (experimental)](#linux-experimental) | Download the new `-linux-x86_64.AppImage`, make it executable and run it on the same folder. |

The following steps apply to Windows.

**From the game (recommended):** in the settings menu (`F1`), *System*, *General*, press *Check for updates*, then
*Download update* and, when it is ready, *Install now*. The game fetches only the files of the new release that differ
from your install's own copy of the setup tools (`build-kit`): usually a few tens of MB, not the whole download. The
game closes, the setup window installs the update and starts the game again. Turn on *Automatic updates* to have every
start check and download in the background; the start after a download installs it. *What's new* on the same page
lists the changes of every release since yours, newest first, and the first start after an update points to it. When an
update fails, `logs/update-fail.log` in the game folder says why; attach it (or a Ctrl+F8 problem report, which
includes it) when you ask for help.

<img src="images/tabs/general.png" width="560" alt="The General page: updates, what's new and how the game behaves in the background">

**With the download:** unpack `TOTK-Unbound-<version>-windows.zip` into a new folder, start its
`TotK-Setup.exe` and pick your existing install folder. Unpacking it over the folder of an earlier download works too.

On 1.3.7 or earlier, the in-game update knew only the small `-update-windows.zip` that releases up to 1.3.7 carried,
so it asks for the full setup once: use the download. After that the game updates itself.

The setup window asks GitHub once at start whether a newer release exists and, if so, links to its release page (no
account and no data sent; offline it stays quiet). The setup is described in [docs/installer.md](installer.md).

## Antivirus warnings

<details>
<summary>Why some antivirus programs flag the game or the setup, and how to check a download</summary>

Some antivirus programs report `totk.exe`, `TotK-Setup.exe` or a file in `bin\` as a trojan or a hacking tool. These
reports are false positives. They happen for these reasons:

- **`totk.exe` is compiled on your PC** during setup, from your own game files. Every player's copy is a new, unsigned
  file that no antivirus has seen before, and machine-learning detections (names ending in `!ml` or `-gen`, or
  *Wacatac*) treat such files as suspicious.
- **The game does things malware also does:** it reads the keyboard, restarts itself to get a fresh memory layout, and
  pauses its own threads to interrupt them.
- **The setup downloads two libraries** when their boxes are ticked: NVIDIA DLSS from NVIDIA's GitHub and AMD FSR from
  AMD's GitHub. It checks each file against a fixed SHA-256 and uses nothing else from the internet.

To check a download, compare `Get-FileHash <zip>` in PowerShell with the SHA-256 the release page shows next to the
zip. Everything in the zip is built from this repository or copied from pinned official downloads
([tools/make_release.py](../tools/make_release.py) lists each one with its SHA-256).

If your antivirus flags a file, [open an issue](https://github.com/EmperorRK/TOTK-Unbound/issues)
with the detection name and the file's path, so it can be reported to the antivirus vendor as a false positive. Keep
your antivirus on.

</details>

[latest-release]: https://github.com/EmperorRK/TOTK-Unbound/releases/latest

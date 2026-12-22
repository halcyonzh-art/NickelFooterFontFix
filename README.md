# NickelFontFix

A small plugin for the Kobo Clara BW that fixes missing Chinese characters in the reading screen's **chapter bar** and **footer (book title / page info)** when the system language is **English**.

With an English system language, Kobo draws those labels with a Latin font and fills missing Chinese characters from two Japanese fonts. Characters that exist only in Simplified Chinese (for example 华) then show up blank. This plugin makes labels that contain Chinese text use Kobo's own Chinese font (AR UDJingxihei), the same one Kobo uses when the system language is Chinese. Simplified and Traditional text both work. English text is untouched.

It does not add any setting, menu entry or gesture, and it does not touch the library or home screen.

## Status and compatibility

| Device | Firmware | Status |
| --- | --- | --- |
| Kobo Clara BW P365 | 4.46.23852 | Written against the firmware's own stylesheet and tested in a desktop simulation. **Not yet confirmed on a real device.** |
| Other Kobo models / firmware | any | Not tested. |

* The footer label (`caption`) is expected to be fixed. The top chapter bar depends on which widget Kobo uses for it. If it is an ordinary label it is fixed too; if it is not, it is left as it was.
* Symbol-free: the plugin uses no private Kobo functions, only standard Qt properties, so it should survive firmware updates better than most mods. A firmware update can still replace the plugin; reinstall the same file afterwards.
* Compatible with NickelWarmth and other NickelHook plugins (separate library, separate uninstall flag).

**Use at your own risk.** This is an unofficial modification, provided without warranty. Back up your device (copy the whole drive including the hidden `.kobo` folder) before installing.

## Install

1. Connect the Kobo by USB.
2. Copy `KoboRoot.tgz` into the hidden `.kobo` folder. On macOS press `Cmd+Shift+.` in Finder to show hidden folders.
3. **Eject the device properly** and wait until the drive disappears before unplugging.
4. The Kobo restarts and installs the update. Do not touch it until the home screen appears.
5. Open a book with Chinese text and turn a page.

## Uninstall

1. In the root of the device drive (the folder that contains `.kobo`), create an **empty file** named exactly `nickelfontfix_uninstall` (no extension).
2. Eject properly and unplug.
3. **Restart the Kobo** (power it off and on). The file is only checked at boot.
4. On that boot the plugin removes itself and deletes the flag file.

If you create the file and change your mind, delete it before the next restart.

## Diagnostic mode (v0.2)

If Chinese characters are still missing, create an empty file named `nickelfontfix_debug` in the drive root, eject, restart, and open a book. Chinese labels are then marked on screen: **white text on black** = the plugin sees the label as part of the reading screen and fixes it; **a thick black border** = Chinese text outside the reading screen. Labels with no mark are not ordinary labels, so the plugin cannot see them. The mode only reads that file; it never writes to the device. Delete the file to turn it off.

## If something goes wrong

* **Crash at startup.** NickelHook's failsafe disables the plugin on the next boot if Nickel did not start properly within 30 seconds.
* **Characters still missing.** Tell me which label (top or bottom) and which characters.
* **Still stuck.** Uninstall as above.

## How it works

* When a label inside the reading view paints text that contains Chinese characters, the plugin sets that label's `localeName` property to `zh` and re-polishes the widget. Kobo's own stylesheet then applies the Chinese font (`Sans-SerifZH-Simplified`, an alias of AR UDJingxihei, which Kobo also uses for Traditional Chinese).
* If the label later shows text without Chinese characters, the original value is put back.
* The only trigger is the label being painted. No touch handling, no hooks, no private functions.
* Only display properties change. Nothing is written to the device (`/mnt/onboard` is never touched); diagnostics go to syslog only.

## Build from source

Fork or copy this repository; the workflow in `.github/workflows/build.yml` builds `KoboRoot.tgz` with the [NickelTC](https://github.com/pgaskin/NickelTC) Docker image and uploads it as a build artifact. Or build locally:

```sh
docker run --rm -v "$PWD":/src -w /src ghcr.io/pgaskin/nickeltc:1.0 make all koboroot
```

`NickelHook/` is a pinned copy of upstream (see `NickelHook/PINNED_COMMIT.txt`).

## License and credits

MIT License, see `LICENSE`. Third-party licence text is in `THIRD_PARTY_NOTICES.md`.

* **[NickelHook](https://github.com/pgaskin/NickelHook)** by Patrick Gaskin (MIT) provides the plugin loading, failsafe and uninstall mechanism.
* **[NickelTC](https://github.com/pgaskin/NickelTC)** by Patrick Gaskin provides the cross-compile toolchain.

This is an independent project, not affiliated with or endorsed by Rakuten Kobo Inc.

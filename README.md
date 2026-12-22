# NickelFontFix

A small plugin for the Kobo Clara BW that fixes missing Chinese characters in the reading screen's **chapter bar** and **footer (book title / page info)** when the system language is **English**.

With an English system language, Kobo draws those labels with a Latin font and fills missing Chinese characters from two Japanese fonts. Characters that exist only in Simplified Chinese (for example 华) then show up blank. This plugin makes labels that contain Chinese text use Kobo's own Chinese font (AR UDJingxihei), the same one Kobo uses when the system language is Chinese. Simplified and Traditional text both work. English text is untouched.

It does not add any setting, menu entry or gesture, and it does not touch the library or home screen.

## Status and compatibility

| Device | Firmware | Status |
| --- | --- | --- |
| Kobo Clara BW P365 | 4.46.23852 | The footer and chapter bar were confirmed to be found and modified by the plugin (v0.2 diagnostic). The v0.3 font change was confirmed to work on a real device; the first-paint fix (v0.5) was confirmed; the 7 px alignment compensation (v0.6) is **not yet confirmed.** |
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

## If something goes wrong

* **Crash at startup.** NickelHook's failsafe disables the plugin on the next boot if Nickel did not start properly within 30 seconds.
* **Characters still missing.** Tell me which label (top or bottom) and which characters.
* **Still stuck.** Uninstall as above.

## How it works

* When a label in the reading screen gets text that contains Chinese characters, the plugin gives that label the stylesheet rule `font-family: Sans-SerifZH-Simplified;`. That is the alias Kobo itself registers for its Chinese font (AR UDJingxihei, used for both Simplified and Traditional Chinese). A rule on the widget itself wins over Kobo's application stylesheet.
* The Chinese font makes the text sit lower than the default font. Measured on a Clara BW P365 (firmware 4.46.23852) the difference is about 7 pixels, so the plugin moves those labels up by that much (`NFF_UP_PX` in `src/nickelfontfix.cc`). If the line box of the Chinese font were taller, the plugin also scales the font size down; on the tested device that was not needed.
* If the label later shows text without Chinese characters, its original stylesheet is put back.
* Triggers: a layout request (sent right after a label's text changes, before it is repainted), a widget being shown, and the label's paint event as a safety net. Work is queued per widget and runs right after the current events. No touch handling, no hooks, no private functions.
* Only display properties change. Nothing is written to the device (`/mnt/onboard` is never touched); diagnostics go to syslog only.
* The whole label uses the Chinese font, including digits and Latin letters in it (for example "260 OF 6163").
* History: v0.1/v0.2 changed the label's `localeName` property, which did not change the font on a real device. v0.3 set the font directly but was slow to react, missed the header when header and footer appeared together, and shifted the text down. v0.4 addressed the header and the timing, v0.5 applies the font before the first paint, and v0.6 compensates the measured 7 px shift.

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

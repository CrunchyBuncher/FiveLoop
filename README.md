# FiveLoop

A five-track looper plugin (VST3), expandable to nine tracks, similar to a popular piece of hardware that lets you loop tracks and overdub as well.
Personal project, not affiliated with any company.

![The FiveLoop panel with loops playing, overdubbing and recording](docs/fiveloop.png)

## Install

Windows 64-bit only.

1. Download the zip from the [latest release](https://github.com/CrunchyBuncher/FiveLoop/releases/latest) and unzip it.
2. Copy the whole `FiveLoop.vst3` folder into `C:\Program Files\Common Files\VST3`.
3. Rescan plugins in your DAW. In FL Studio: Options > Manage plugins > Find installed plugins.
4. Add **FiveLoop** to an effect slot on the mixer track that receives your sound or mic.

The plugin isn't code-signed, so Windows may warn you about the download.

## Playing

| Control | Mouse | Key | MIDI note |
|---|---|---|---|
| Record > play > overdub | big round button | 1-9 | 36-40, tracks 6-9: 53-56 |
| Stop (hold 2 s to clear) | square button | Q W E R T Y U I O | 41-45, tracks 6-9: 57-60 |
| Undo/redo | UNDO/REDO, then the track's big button | Z, then 1-9 | 46-50, tracks 6-9: 61-64 |
| All start/stop | ALL START/STOP | 0 | 51 |
| Rhythm on/off | RHYTHM START/STOP | X | 52 |

The - and + buttons beside the tracks remove and add tracks, from 5 up to 9. The last track must be cleared before it can be removed.
Keys for tracks that aren't shown are passed on to the DAW.

Undo is one level per track, toggling between undo and redo, as on the hardware.
Drag knobs and faders up/down; Shift is fine control; double-click resets. Right-click an FX button and pick **Edit this FX** to change it.

### MIDI controllers

Right-click a fader, knob or button to get the DAW's own menu for it. In FL Studio, pick **Link to controller...** and move the control on your device.

- Undo and clear are in submenus: right-click a track's big button for undo, its square button for clear.
- Holding a linked stop button for 2 seconds clears the track, as on the panel. The ring around it fills up as a warning.
- A linked button acts each time it goes from off to on, so set your device's buttons to momentary, not toggle. A stop button that stays on (toggle mode, or DAW automation) counts as held and clears the track.
- The four small knobs under the screen can't be linked, because what they change depends on the page. Neither can the buttons that only change what the screen shows, or - and +.
- In a DAW that doesn't offer such a menu, link from its own list of plugin parameters.

### Changing keys

Right-click a button that has a key in the table above, pick **Change key**, then press the new key (Esc cancels).
If another button had that key, it loses it. The same menu can remove the key or reset all keys.
Your keys are kept for all projects. Single keys only, no Ctrl or Alt combinations.

## Timing

- With the DAW playing, loops lock to its bars and follow its play/stop. `MENU` > `DAW PLAY: IGNORE` turns following off.
- With the DAW stopped, the first loop can be any length and sets the tempo. Later loops round to whole bars of it.
- `LOOP` > `QUANTIZE: MEASURE` makes recording wait for the next bar.
- If live recordings land late, raise `MENU` > `REC COMP` (roughly your audio device's round-trip latency).
- Loops are not time-stretched. Set the tempo before recording.

Loops are saved inside the DAW project.

## Building

Needs Visual Studio 2022 (C++), CMake and Ninja, with JUCE 9 unpacked at `third_party/juce/JUCE`. From an x64 developer prompt:

    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
    cmake --build build --target FiveLoop_VST3

Then run `install.ps1` to copy the plugin into the VST3 folder (Windows asks for permission).

Checks: build and run the `EngineTests`, `HostCheck` and `UiCheck` targets.

## Releasing

1. Change the version in `CMakeLists.txt`, then commit and push.
2. Tag that commit and push the tag:

       git tag v0.3.0
       git push origin v0.3.0

3. GitHub Actions builds and tests the plugin, then makes a draft [release](https://github.com/CrunchyBuncher/FiveLoop/releases) with the zip attached. Tidy up the "What's new" list and press Publish.

If the tag and the version don't match, or a test fails, no release is made.
To try a build without releasing, run the **Release** workflow by hand from the Actions tab.

To add a platform, add an entry to the list in `.github/workflows/release.yml` and its install steps to `.github/release-notes.md`.

## License

Copyright (C) 2026 CrunchyBuncher. Licensed under the GNU Affero General Public License, version 3 (AGPLv3). See [LICENSE.md](LICENSE.md).
It comes with no warranty. If you share a built copy, you must also offer its source code under the same license.

Built with [JUCE](https://juce.com), used under the AGPLv3, and the Steinberg VST3 SDK that ships with it (MIT license).
VST is a trademark of Steinberg Media Technologies GmbH.

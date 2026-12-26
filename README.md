# Music Toolbox Arpeggiator

A MIDI plugin that arpeggiates the chords you play, with 16 note orders and 28 rhythms locked to your project's tempo. It is a VST3 plugin for Linux, macOS and Windows.

![The plugin window, with a chord held](screenshot.png)

Its companion, [**One Key Chords**](https://github.com/cdodd/one-key-chords), plays a whole chord from one key. Put it before the arpeggiator to arpeggiate chords with one finger.

## Install

Unzip the build for your system, copy `MusicToolboxArpeggiator.vst3` to your plugin folder, and rescan plugins in your DAW.

| System | Plugin folder |
|---|---|
| Linux (x86-64, glibc 2.34 or later, such as Ubuntu 22.04) | `~/.vst3` |
| macOS 10.15 or later (Apple silicon and Intel) | `~/Library/Audio/Plug-Ins/VST3` |
| Windows 10 or later (x64) | `C:\Program Files\Common Files\VST3` |

The builds are not signed with a developer certificate. If macOS blocks a downloaded copy, run:

```bash
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/MusicToolboxArpeggiator.vst3
```

## Set it up

The plugin sends notes, not sound, so its output has to reach an instrument. It appears in the list of instruments, and its audio output is silent.

- **If your DAW can chain plugins on a track:** put the arpeggiator before your instrument.
- **If it can't:** put it on its own track. On your instrument's track, choose the arpeggiator as the MIDI input.

The bass line comes out on its own MIDI channel, 2 unless you change it. Send that channel to a separate instrument, or set it to the same channel as the arpeggio.

## Controls

The roll shows the two bars being played, or a dimmed preview when no chord is held. Click the pattern or rhythm to choose from tiles, or use the arrows or the mouse wheel. The window can be resized.

| Control | What it does |
|---|---|
| Restart on key / Lock to bars | **Restart on key**: a chord played after silence (every key up for at least a 1/16 note) starts the rhythm from its first step. **Lock to bars**: while the project plays, the rhythm stays on its bar lines. |
| Latch | The chord keeps playing after you let go. The next chord you press replaces it. |
| Pattern | Which note plays next. |
| Rhythm | When notes play. |
| Speed | Plays the rhythm and pattern faster or slower. The bass still plays once a bar. |
| Note length | **Ring** holds each note until its key is struck again or the chord changes. |
| Bass line | Adds the root, the root and fifth, or the whole chord an octave down. |
| Swing | Each rhythm has its own swing. Moving the slider replaces it; **Use rhythm's own** or a double-click goes back. |
| Humanise | Varies timing and velocity slightly. |
| Seed | Changes the random patterns and the humanising. The same seed always gives the same result. |
| Lookahead | Delays the output, so that notes played slightly late still land on the beat. The DAW compensates for the delay on playback. Set it to 0 for the quickest response when playing live. |

Drag number boxes up or down, turn the mouse wheel over them, or click and type. Double-click Humanise to reset it. Every control except Lookahead can be automated. Controllers, pitch bend and pressure pass through, delayed like the notes. Program changes and SysEx do not.

## Build

You need CMake 3.16 or later and a C++17 compiler. On Linux you also need the X11 and OpenGL headers:

```bash
sudo apt install build-essential cmake git libgl-dev libx11-dev libxcursor-dev libxext-dev libxrandr-dev
```

The first configure downloads the plugin framework, [DPF](https://github.com/DISTRHO/DPF), at a pinned version, and fixes three faults in it (see `cmake/PatchDpf.cmake`). To use your own copy, add `-DDPF_DIR=path`; it is copied, not changed.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
```

```bash
cmake --build build --config Release --parallel
```

```bash
ctest --test-dir build --build-config Release --output-on-failure --parallel 4
```

The plugin is `build/bin/MusicToolboxArpeggiator.vst3`. For a macOS build that runs on both Apple silicon and Intel, add `"-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64"` to the first command. To build for Windows on Linux with MinGW-w64, add `-DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64.cmake`.

To zip a build into `dist/`:

```bash
cmake -DBUILD=build -DNAME=linux-x86_64 -P cmake/Package.cmake
```

### Automatic builds

`.github/workflows/build.yml` builds and tests all three systems on every push, and keeps the zipped plugins as artifacts. Pushing a tag such as `v1.0.0` also attaches them to a release. Set the same version in `CMakeLists.txt` first. GitHub only runs workflows from the top of a repository, so this folder has to be the root of its own repository.

## How it's organised

| Path | Contents |
|---|---|
| `src/Engine.*` | MIDI in, arpeggio out. Has no plugin or display code. |
| `src/Patterns.*`, `src/Rhythms.*` | The note orders and the rhythms. |
| `src/ChordNames.*` | Names the chord being played. |
| `src/ArpPlugin.*` | Connects the engine to the host: parameters, position, latency, MIDI. |
| `src/ArpUI.cpp` | The display, drawn on the GPU with NanoVG. |
| `src/DistrhoPluginInfo.h` | The plugin's name and IDs. |
| `shared/` | Code that both plugins use: the window and its controls, MIDI in and out, and the test host. |
| `cmake/Plugin.cmake` | How the plugin is built and tested. |
| `test/engine_test.cpp` | Patterns, rhythms, timing, latch, bass, and random playing that checks for stuck notes. |
| `test/plugin_test.cpp` | Loads the built plugin as a host does, then checks its notes, timing, latency, controllers and saved settings. |

### Shared code

This plugin and One Key Chords are built the same way, but each repository is complete on its own. `shared/`, `cmake/`, `resources/`, `LICENSE`, `.gitignore` and `.github/workflows/build.yml` are the same in both, so copy any change to the other one. To check that they match:

```bash
cmake -DOTHER=path/to/the/other/plugin -P cmake/CompareShared.cmake
```

## Disclaimer

This plugin was made using Claude Opus 5.6, an AI model from Anthropic.

## Licence

[MIT](LICENSE). `THIRD_PARTY_LICENSES.txt` lists the licences of the libraries and the font.

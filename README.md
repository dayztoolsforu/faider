# Faider (next)

The rebuild of Faider (the earlier version is [faider-legacy](https://github.com/dayztoolsforu/faider-legacy)): audio routing and mixing for
Windows. It's organised around channels with modifier stacks, a validated routing graph, control of
the devices it plays to, and integration with other software and plugin formats.

Version 0.1.0, not released yet ([CHANGELOG.md](CHANGELOG.md)). Status: [docs/PLAN.md](docs/PLAN.md).
Using it: [docs/MANUAL.md](docs/MANUAL.md). Writing an extension: [docs/SDK.md](docs/SDK.md).

## Run it

| Program | What |
|---|---|
| `build\FaiderConsole_artefacts\Release\Faider Console.exe` | The console: one page, sources to outputs with the routes drawn; tools (devices, plugins, MIDI, settings) in their own windows |
| `build\Release\faider.exe` | The same engine without a window, for the protocol (`--clock` runs without a device) |

Both answer the control protocol on `ws://127.0.0.1:7290` and OSC on `127.0.0.1:7291`, and keep the
session in `%APPDATA%\Faider-next\session.json`. Faider's modifiers are also built as plugins:
`build\Release\Faider.clap`, `build\vst3\Release\Faider.vst3`, `build\lv2\Release\Faider.lv2`. The Stream Deck
plugin is `plugins\streamdeck\dev.faider.sdPlugin`.

## Layout

| Folder | What |
|---|---|
| `sdk/include/faider/modifier.h` | The modifier API (C, MIT): built-ins, plugin hosts and extensions all implement it |
| `core/` | Routing graph and plans, plan hand-off to the audio thread, device control, modifier stacks |
| `tests/` | One program per area; each prints PASS/FAIL |

## Build and check

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

## The installer

```powershell
powershell -ExecutionPolicy Bypass -File tools\build-installer.ps1
```

This builds Release in `build\package`, checks it, and writes
`build\package\installer\Faider-next-<version>-Setup.exe` (Inno Setup 6). It installs the console
and `faider`, Faider as CLAP, VST3 and LV2 (in each format's standard folder), and the Stream Deck
plugin if Stream Deck is installed. It can install for everyone or for one user.

**ASIO** is left out of the installer unless `-WithAsio` is given. The Steinberg ASIO SDK
(`third_party/asiosdk*`, never committed) comes under Steinberg's own licence agreement, which is
not the AGPL. Check that agreement before you give anyone a build with ASIO in it. Local builds
include ASIO whenever the SDK is present; turn it off with `-DFAIDER_WITH_ASIO=OFF`.

## Licence

AGPLv3 (`LICENSE`), except `sdk/`, which is MIT (`sdk/LICENSE`) so extensions can use any licence.
`third_party/rnnoise` is RNNoise (BSD, `third_party/rnnoise/COPYING`).

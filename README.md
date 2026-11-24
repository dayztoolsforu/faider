# Faider (next)

The rebuild of [Faider](https://github.com/dayztoolsforu/faider): audio routing and mixing for
Windows. It's organised around channels with modifier stacks, a validated routing graph, control of
the devices it plays to, and integration with other software and plugin formats.

Status: milestones 1 to 8 of [docs/PLAN.md](docs/PLAN.md); the follow-ups still open are listed there.
Writing an extension: [docs/SDK.md](docs/SDK.md).

## Run it

| Program | What |
|---|---|
| `build\FaiderConsole_artefacts\Release\Faider Console.exe` | The console: mixer, sections, routing, devices, plugins |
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

## Licence

AGPLv3 (`LICENSE`), except `sdk/`, which is MIT (`sdk/LICENSE`) so extensions can use any licence.
`third_party/rnnoise` is RNNoise (BSD, `third_party/rnnoise/COPYING`).

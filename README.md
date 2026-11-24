# Faider (next)

The rebuild of [Faider](https://github.com/dayztoolsforu/faider): audio routing and mixing for
Windows. It's organised around channels with modifier stacks, a validated routing graph, control of
the devices it plays to, and integration with other software and plugin formats.

Status: milestones 1 and 2 of [docs/PLAN.md](docs/PLAN.md). That covers the core library, the
strip's sections as modifiers, and their checks. There is no app yet.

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

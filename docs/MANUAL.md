# Faider manual

Version 0.1.0 (not released yet). For Windows 10 and 11.

The interactive version, with setup guides for OBS, Discord, Stream Deck, MIDI, OSC apps, scripts
and DAWs, is `docs/index.html`, online at https://dayztoolsforu.github.io/faider/.

Faider routes and mixes the sound on a Windows PC: microphones, apps, files and pads in; headsets,
speakers, streams and recordings out. Everything in between is one routing graph that you can see,
change while it plays, and control from other software.

- [What's new since Faider 0.2](#whats-new-since-faider-02)
- [Getting started](#getting-started)
- [The desk](#the-desk)
- [Sources](#sources)
- [Sections](#sections)
- [Plugins](#plugins)
- [Scenes and recording](#scenes-and-recording)
- [Hotkeys, tray, mini mixer and overlay](#hotkeys-tray-mini-mixer-and-overlay)
- [Macros](#macros)
- [Mix and history](#mix-and-history)
- [Settings](#settings)
- [Control from other software](#control-from-other-software)
- [Faider in a DAW](#faider-in-a-daw)
- [Extensions](#extensions)
- [The faider program (no window)](#the-faider-program-no-window)
- [Files](#files)
- [Problems](#problems)

## What's new since Faider 0.2

Faider was rebuilt from scratch. What changed:

| | Faider 0.2 | Faider (next) |
|---|---|---|
| Routing | Fixed paths, set on a Routing page | A graph on the desk itself: any source into any channel, bus or output, as many inputs as wanted. Each edit is checked first: no loops, channel counts that fit. A batch of edits applies whole or not at all. |
| Processing | A fixed strip | A stack of sections per strip, in any order. Built-in sections, plugins and extensions are all the same kind of thing. |
| Plugins | VST3 | CLAP, VST3 and LV2, scanned in a separate process: a plugin that crashes is reported and Faider carries on. |
| Faider elsewhere | — | Every built-in section is also a CLAP, VST3 and LV2 plugin, for a DAW or any host of those formats. |
| Extensions | — | Third-party sections in plain C against an MIT-licensed interface (`sdk/`), checked in a separate process before they load. |
| Control | OSC, MIDI | One JSON command set for everything, over WebSocket and OSC, with an event for every change. OBS rules in both directions, Stream Deck, MIDI with learn. |
| Undo | — | Undo and redo for the graph, sections, parameters, faders, pans, mutes, names, colours and order. |
| Sidechain | — | Any node can key another's detectors (a gate or compressor driven by another sound). |
| Timing | — | Latency compensation on every path, so parallel routes stay in time. |
| Devices | Volume, mute | Volume, mute, Windows' default roles, format, on or off, each read back after it's set. One master clock; every other device kept in step by drift correction. |
| No window | — | `faider.exe`: the same engine and protocol, for a server or a streaming PC. |
| Sessions | XML | JSON: readable, and scriptable through the protocol. |

## Getting started

1. Run the installer. It installs Faider Console and `faider.exe`, and Faider as CLAP, VST3 and LV2
   plugins. If Stream Deck is installed, it installs the Stream Deck plugin too.
2. Start **Faider Console**. The audio runs on Windows' default playback device. Change it in
   Settings > Audio.
3. Build a first mix:
   - **Add source** > Microphone.
   - **Add channel**. Name it "Voice".
   - **Add output**, on your headset.
   - Click the source, then the channel: they're connected. Click the channel's output jack, then
     the output.
4. Speak: the meters move. Open **FX** on the channel to add sections.

Faider saves the mix within a second of each change and loads it when it starts. Settings > Mix
saves mixes by name, opens them, and goes back to any of the last 60 versions.

## The desk

One page, in the order the sound flows, from left to right:

| Column | What |
|---|---|
| Sources | Where sound comes from: a recording device, an app, Pads, Tape |
| Channels | A strip per sound: sections, pan, meter, fader, mute, record |
| Buses | Mixes of channels (or of sources, or of other buses) |
| Outputs | Devices that play the result, with a loudness reading |

**Routes.** Click a source or a strip's output jack, then the strip it should feed. Do the same
again to remove the route. The wires are drawn squared off, each on its own track above the strips.
Allowed:

- Source to channel, bus or output.
- Channel to bus or output.
- Bus to bus or output.

A route that would make a loop, or whose channel counts don't fit, is refused, and the status line
says why.

**Strips.** Each strip has its name, FX, pan, meter, fader (dB), and three keys: M (mute), S (solo)
and R (record). While any strip is soloed, the other channels and buses are cut, except those that
feed or are fed by a soloed one, so a soloed bus still hears its inputs. Outputs are never cut.
Solo isn't kept with the mix.

**Meters.** A stereo strip has two bars, left and right, measured after its pan, so panning shows. Each
is on a dB scale (0 to -60, with more room for the top 20 dB):
green below -18, yellow to -6, red above. A line holds the latest peak for 1.5 seconds. The light
over each bar comes on at 0 dBFS and stays on; the number below is the highest peak since. Click the
meter to clear both.

Right-click a strip for its menu:

| Item | What |
|---|---|
| Rename | Its name |
| Colour | Default, or one from the palette |
| Move left / Move right | Its place among its kind (or drag it) |
| Sidechain | Another node's sound drives this strip's detectors |
| Clear sidechain | Removes it |
| Duck under | This strip goes down while the one chosen sounds (over -40 dB), and comes back when it stops |
| Duck by | How far it goes down: -6, -12, -18 or -24 dB |
| Reset loudness | Outputs: integrated loudness starts again |
| In mini mixer | Shows this strip in the mini mixer |
| Switch off / on | Off: its sections stop (no CPU) and it's silent, drawn dim |
| Space after | A gap after this strip on the desk |
| Remove | Takes it out, with its routes |

**Undo.** Ctrl+Z undoes, and Ctrl+Y or Ctrl+Shift+Z redoes. Several quick moves of one control count as one step. Not undone: scene recalls,
recordings, players, device changes, and MIDI, OSC and OBS settings.

**Tools.** The Tools menu opens Settings at a page, and the mini mixer and the overlay.

**Simple and Pro.** The switch at the top left. Pro is the whole desk. Simple keeps the same desk
and wires, with less on each strip:

| Simple shows | What |
|---|---|
| On / Off | The strip on or muted |
| Volume | The fader, as a percentage of its travel |
| Playing / Silent / Off | What the strip or source is doing now |
| Wires | Lit while they carry sound, dim while they don't |

Sections, pan, recording, the Sections list, adding and routing are in Pro. Faider remembers the
mode.

## Sources

| Source | What |
|---|---|
| Microphone | Windows' default recording device, or a chosen one |
| A device | Any recording device, or any playback device's loopback |
| An app | One program's sound alone, such as Spotify or Discord. Add source lists the apps playing now, by name. A program that isn't running yet can be typed in. |
| Pads | 64 pads, each with a sound file, played from the desk, a hotkey or the protocol |
| Tape | A gapless playlist of any files Windows can play |

Pads and Tape open their controls from the source.

## Sections

A strip's **FX** button slides its sections out beside it. The strips to its right move over. Add
a section by dragging it from the Sections list onto a strip. Sections run from top to bottom;
Up and Down move them. Each has In/Out and its own meter.

Built in:

| Section | What |
|---|---|
| Trim | Input gain |
| Filters | High-pass and low-pass |
| Drive | Drive |
| Noise reduction | Steady background noise taken out (RNNoise) |
| Gate | Silence below a threshold |
| Compressor | Level control |
| EQ | Equaliser |
| De-esser | Softens sibilance |
| Auto-level | Keeps the level steady |
| Limiter | A ceiling the signal never goes past |
| Bus compressor | Glue for a mix |
| Robot, Echo, Radio, Pitch | Voice effects |
| Gain | Plain gain |

**Presets.** The sections' Preset menu sets one of three starting chains: BROADCAST, CALLS or
CLEAN.

**Keys.** A gate or compressor can listen to another node through its key (strip menu > Sidechain).
For music that simply dips while you talk, use strip menu > Duck under instead: it lowers the
strip without moving its fader.

**Latency.** Sections that delay the sound, such as a look-ahead limiter or a plugin, are
compensated on every path, so routes that meet again stay in time.

## Plugins

Faider hosts **CLAP, VST3 and LV2** plugins as sections.

- **Scan:** Settings > Plugins scans the standard folders and any you add. Each plugin is checked
  in a separate process, so one that crashes is listed as failed and doesn't take Faider with it.
- **Drag and drop:** drop a .vst3, .clap or .lv2 file from Explorer onto a strip. It's scanned and
  added.
- **Kept between runs:** at start, a plugin whose file has gone is dropped. A full scan drops
  plugins it no longer finds in the folders it scanned.
- **Plugin windows:** a plugin with its own interface appears in the sections as a placeholder
  with **Open window**. A plugin without one shows its parameters, as Faider's sections do.
- **Sessions** keep each plugin's state. A session that uses a plugin that has gone still loads,
  without that section, and says which ones it left out.

## Scenes and recording

**Scenes** keep faders, mutes, sections in or out, and parameters.

- **Save scene** names one.
- **Recall** brings it back, at once or as a glide of 1, 3 or 5 seconds. Switches and choices
  change at once; the rest glides.

**Recording.** A strip's record button writes its sound, after the fader, to a 32-bit float WAV in
`Music\Faider`, named after the strip and the time. Any number of strips can record at once.

## Hotkeys, tray, mini mixer and overlay

**Hotkeys** (Settings > Hotkeys) work system-wide, even while a game has focus.

1. **Add hotkey**.
2. Press the combination. It needs Ctrl or Alt, or must be F1 to F24. Esc cancels.
3. Choose what it does and what it acts on:

| Action | What |
|---|---|
| Mute | Each press switches the strip's mute |
| Hold to talk | The strip is live while the key is held |
| Hold to mute | The strip is muted while the key is held |
| Scene | Recalls a scene |
| Pad | Plays a pad |
| Macro | Runs a macro |
| Overlay | Shows or hides the overlay |
| Mini mixer | Shows or hides the mini mixer |

A combination another app already owns is marked **In use**. Removing a strip
removes its hotkeys.

**Tray icon.** Click it to show or hide the mini mixer. Its menu has Open, Mini mixer, Overlay and
Quit.

**Mini mixer.** A small window with a fader, meter and mute for each strip ticked *In mini mixer*,
or for the outputs if none are ticked. **Open** brings up the desk, and **Pin** keeps the mini
mixer on top.

**Overlay.** A panel that stays on top of games and other windows without taking the keyboard.
- Mic channels: each channel fed by a recording device, shown as LIVE or MUTED, with a light while
  you talk and its level.
- The first four scenes, as keys.

Drag the overlay where you want it; it reopens there.

## Macros

A macro is a list of steps run in turn: recall a scene, mute or unmute a strip, set a volume (%),
wait, play a pad, start or stop recording, or run another macro. Settings > Macros: **New** names
one; add its steps and what runs it.

| Runs it | |
|---|---|
| Run | The button on the page |
| A hotkey | Settings > Hotkeys, action Macro |
| OSC | `/faider/macro/<name>` |
| App starts / closes | A program (`Discord.exe`) starting or closing |
| Device connects / disconnects | A device whose name contains the text |
| Goes loud / silent | A strip or source loud (or silent) for that many seconds |
| Time | Every day at HH:MM |
| Scene recalled | A scene being recalled |

Removing a macro removes what runs it. Macros are kept with the mix.

## Mix and history

Settings > Mix:

| | |
|---|---|
| Save as | Keeps the mix as it is under a name |
| Saved | Mixes kept by name: Open, Remove |
| History | The last 60 versions: Restore |

Opening a mix or restoring a version keeps the mix you had as a version first, so you can always go
back.

## Settings

Tools > Settings. One window, a page for each:

| Page | What |
|---|---|
| General | Language (English and 12 others), and where the settings file is |
| Audio | What runs the audio, and the health of every open stream |
| Devices | Every playback and recording device |
| Plugins | Scan folders, the plugin list, failed plugins |
| MIDI | Mappings and learn |
| Hotkeys | System-wide keys |
| Automation | OSC (port, targets, what came in) and OBS (connection, rules) |
| Macros | Macros and what runs them |
| Mix | Save as, saved mixes, and the history of earlier versions |

**Audio.**

- **Clock:** what runs the audio. The choices are Windows' default playback device, a chosen
  playback device, an ASIO interface, or the built-in clock with its rate and block size. Every
  other device follows it, with drift correction.
- **ASIO:** its buffer size and the driver's own control panel.
- **Changes** take effect at the next start. **Restart now** applies them at once.
- **Fallback:** if the chosen clock can't start, Faider uses the default device, then the built-in
  clock, and says so.
- **Unplugged:** if the master device is unplugged, the built-in clock takes over until it's back.
- **Streams:** each open stream with its drift correction, underruns, overruns, resyncs and
  losses.
- **VB-CABLE:** its sample rate and latency, applied with an administrator's approval.

**Devices.** For each device: volume, mute, Windows' default roles (console, multimedia,
communications), format (sample rate, bit depth) and on/off. Each change is read back after it's
made, so the page shows what Windows actually did.

## Control from other software

### The protocol

Faider Console and `faider.exe` answer JSON commands on `ws://127.0.0.1:7290`. It's reachable from
this PC only; requests from web pages on other sites are refused. Every command is checked before
anything changes.

```json
{"cmd": "setFader", "node": 12, "db": -6, "id": 1}
{"ok": true, "id": 1}
```

```json
{"cmd": "apply", "edits": [
  {"op": "addNode", "id": 40, "kind": "channel", "name": "Game", "channels": 2},
  {"op": "connect", "from": 3, "to": 40},
  {"op": "connect", "from": 40, "to": 20}
]}
```

The `apply` example above applies in full or not at all.

Every change is sent to all clients as an event, such as `{"event":"fader","node":12,"db":-6}`. Other
events: `pan`, `mute`, `param`, `bypass`, `deviceMuted`, `devices`, `graph` and `hotkeys`.

| Area | Commands |
|---|---|
| Graph | `graph`, `apply` (addNode, removeNode, connect, disconnect, connectKey, disconnectKey, rename), `setColour`, `setOrder` |
| Strips | `setFader`, `setPan`, `setMute`, `setSolo`, `setActive`, `setSpacer`, `meters`, `loudnessReset` |
| Sections | `modifiers`, `stack`, `setStack`, `setParam`, `setBypassed` |
| History | `undo`, `redo`, `history` |
| Devices | `devices`, `setVolume`, `setMuted`, `setDefault`, `deviceFormats`, `setFormat`, `setEnabled`, `apps` |
| Sessions | `session`, `loadSession` |
| Scenes | `scenes`, `sceneSave`, `sceneRecall` (optional `glide`), `sceneDelete` |
| Recording | `record`, `recordStop`, `recordings` |
| Pads, Tape | `padLoad`, `padTrigger`, `padStop`, `pads`; `tapeAdd`, `tapeClear`, `tapePlay`, `tapePause`, `tapeNext`, `tape` |
| Hotkeys | `hotkeys`, `hotkeyAdd`, `hotkeySet`, `hotkeyRemove`, `hotkeyPress`, `hotkeyRelease` |
| Macros | `macros`, `macroSet`, `macroRemove`, `macroRun`, `triggers`, `triggerAdd`, `triggerRemove` |
| Ducking | `ducks`, `duckAdd` (key, target, db, hold, release), `duckRemove` |
| MIDI | `midiMappings`, `midiMap`, `midiUnmap`, `midiLearn`, `midiCancelLearn`, `midiDevices` |
| OSC | `oscTargets`, `oscTargetAdd`, `oscTargetRemove` |
| OBS | `obsConnect`, `obsStatus`, `obsRules`, `obsRuleAdd`, `obsRuleRemove` |
| Faider | `version` |

The full form of each command is in `control/include/faider/control/Controller.h`.

### OSC

OSC comes in on UDP port 7291 (Settings > Automation changes it, and shows the last messages in), from programs on this PC; tick **From other devices** there for a tablet or phone (the page shows this PC's address). Strips, sources and scenes are named in the address: case, spaces,
`_` and `-` don't matter (`Headset_mix` is "Headset mix"), and a node's id works too. Where a strip
and a source share a name, the strip is meant. Sections and pads count from 1.

| Address | Arguments |
|---|---|
| `/faider/strip/<strip>/fader` | dB |
| `/faider/strip/<strip>/volume` | 0 to 1, as Simple mode's % |
| `/faider/strip/<strip>/mute` | true or false |
| `/faider/strip/<strip>/solo` | true or false |
| `/faider/strip/<strip>/on` | true or false |
| `/faider/strip/<strip>/pan` | -1 to +1 |
| `/faider/strip/<strip>/record` | true starts (to `Music\Faider`), false stops |
| `/faider/strip/<strip>/section/<n>/in` | true or false |
| `/faider/strip/<strip>/section/<n>/<parameter>` | value |
| `/faider/scene/<scene>` | optional glide in seconds |
| `/faider/pad/<source>/<n>`, `/faider/pad/<source>/stop` | — |
| `/faider/tape/<source>/play`, `pause`, `next` | — |
| `/faider/route/<from>/<to>` | true connects, false disconnects |
| `/faider/macro/<macro>` | — |
| `/faider/undo`, `/faider/redo` | — |
| `/faider/cmd` | any protocol command, as JSON text |

Buttons on a tablet send 1 when pressed and 0 when let go. Scene, pad, tape, undo and redo act on
the press only.

By id:

| Address | Arguments |
|---|---|
| `/faider/fader` | node (int), dB (float) |
| `/faider/pan` | node, pan (-1 to +1) |
| `/faider/param` | node, slot, parameter, value |
| `/faider/bypass` | node, slot, true or false |
| `/faider/volume` | device id (string), volume (0 to 1) |
| `/faider/mute` | device id (string), true or false |

**Feedback.** Each OSC target (`oscTargetAdd`, host and port) gets every change: by id as before
(`/faider/fader`, `/faider/mute`, `/faider/param`, `/faider/bypass`), and by name on the same
addresses Faider takes, so a tablet's controls follow what's changed elsewhere:
`/faider/strip/<strip>/fader`, `/volume`, `/mute`, `/on`, `/pan`, `/section/<n>/in` and
`/section/<n>/<parameter>`.

| | |
|---|---|
| `/faider/sync` | Sends every strip's state to every target: send it when a surface starts |
| `"meters": 1-30` on `oscTargetAdd` | That many times a second: `/faider/strip/<strip>/level` (0 to 1) and `/activity` (`playing`, `silent`, `off`); sources as `/faider/source/<source>/...` |
### OBS

Faider connects to OBS 28 or later through obs-websocket 5, on port 4455 by default. Rules work in
both directions:

- **OBS to Faider:** when an OBS event matches, run a Faider command. For example, when OBS switches
  to the scene "Gaming", recall Faider's scene "Gaming".
- **Faider to OBS:** when a Faider event matches, make an OBS request. For example, when the mic
  channel is muted, mute the mic in OBS.

Settings > Automation connects to OBS and lists the rules, with forms for the two common ones:
an OBS scene recalls a Faider scene, and a strip's mute mutes an OBS input. Other rules are set
through the protocol (`obsRuleAdd`) and listed there too. The OBS password is used to connect and
never stored.

### Stream Deck

The Stream Deck plugin has three actions: **Set parameter**, **Toggle section** and **Mute
device**. A strip's node number is in its tooltip.

### MIDI

Settings > MIDI maps controls and notes to faders, pans, mutes, sections in or out, and parameters.
**Learn** takes the next control you move.

## Faider in a DAW

Each built-in section is also a stereo plugin: `Faider.clap`, `Faider.vst3` and `Faider.lv2`, installed
in each format's standard folder. Its parameters, latency and state work as in Faider.

## Extensions

An extension is a section written by someone else: a plain C library built against
`sdk/include/faider/modifier.h`. That interface is MIT-licensed, so an extension can use any licence.

- **Install:** put it in `%APPDATA%\Faider-next\Extensions`.
- **Checked first:** each one is checked in a separate process before Faider loads it.
- **Use:** it then appears in the Sections list like any other section.

How to write one: [SDK.md](SDK.md).

## The faider program (no window)

`faider.exe` runs the same engine and protocol without a window. Use it for a streaming PC, a
server, or scripts.

```
faider [--clock] [--master <device id>] [--port <ws>] [--osc <osc>] [--osc-network] [--session <file>] [--version]
```

| Option | What |
|---|---|
| `--clock` | Runs on the built-in clock, with no audio device |
| `--master` | The playback device that runs the audio |
| `--port`, `--osc` | Other ports than 7290 and 7291 |
| `--osc-network` | OSC from other devices too |
| `--session` | Another session file |
| `--version` | Prints the version |

## Files

| File | What |
|---|---|
| `%APPDATA%\Faider-next\session.json` | The mix, saved within a second of each change. One that won't load is kept as `session.bad-<time>.json`. |
| `%APPDATA%\Faider-next\history` | The last 60 versions: one every 2 minutes while it changes, and at start and exit |
| `%APPDATA%\Faider-next\mixes` | Mixes saved by name |
| `%APPDATA%\Faider-next\logs` | What happened, a file a day (the last 14): the start, errors, device changes, scenes, macros, recordings |
| `%APPDATA%\Faider-next\crashes` | A crash report (minidump) if Faider closes unexpectedly; the next start says so |
| `%APPDATA%\Faider-next\settings.json` | The console's own settings. A damaged file is set aside as `settings.bad.json`. |
| `%APPDATA%\Faider-next\plugins.json` | The plugins found |
| `%APPDATA%\Faider-next\Extensions` | Extensions |
| `Music\Faider` | Recordings |

## Problems

| Problem | What to do |
|---|---|
| A plugin is missing from the list | Scan again in Settings > Plugins, or drop its file onto a strip. |
| "Scanner missing" | Reinstall: faider-scan.exe has to be beside Faider Console. |
| A hotkey shows "In use" | Choose another combination, or close the app that owns it. |
| The audio started on the built-in clock | The chosen device couldn't start. The status line says why. Settings > Audio. |
| Crackles | Settings > Audio > Streams shows which stream has underruns. Try a larger block or ASIO buffer. |
| A session loaded without a section | Its plugin has gone. The status line names it. |
| Something went wrong earlier | The day's file in `logs` says what happened and when. |
| "Crashed last time" | Send the file from `crashes` with a description; it shows where Faider stopped. |

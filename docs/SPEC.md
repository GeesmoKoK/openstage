# OpenStage: rules and scope

Live-performance host for keyboards, guitar and voice. C++20, Qt 6 Widgets. Linux first; Windows and macOS from the same code.
It covers the functions and workflow of MainStage 5.0.1 and opens its `.concert`, `.patch` and layout files.

## Rules
- **Original identity.** Functions, parameters, arrangement of areas, shortcuts and files follow the reference. Everything
  drawn, written or heard is ours: name, icons, colours, control faces, textures, templates, presets, sounds, help texts.
  Never copy Apple artwork, screenshots, manual prose, sound content, template designs or trade dress; never trace them.
  Plug-in names are generic ("Compressor", "Tape Delay"), never Apple's product names. Look: "Backline", see src/ui/theme.h:
  flat ink-green panels, bone text, one brass accent, square corners, controls drawn as plain geometric line figures.
- Files from other people (~/Documents/openstage-samples) are for local tests only: never in the repository, tests skip without them.
- Unknown data in a concert is kept byte for byte. A file is never overwritten in place: write aside, then rename.
- Audio thread: no locks, allocation, file access or Qt.
- Smallest code that does the job; no speculative layers. Every module leaves a test in tests/<module>_test.cpp.
- `docs/PARITY.md` says honestly: tested / untested / missing. Never claim what was not run.

## Ownership
model (shared contract: src/model) · format: src/format · live engine: src/live, engine · UI: src/ui, src/main.cpp

## Functions
**Tree** Concert > Set > Patch (sets hold patches only). Each level owns channel strips, mappings, and optional overrides
(tempo, time signature, tuning, transpose, program change, bank, layout). Skip item, colours, icons, rename, drag, copy, duplicate,
new set from selection, import/export patch/set, sort of program numbers, move again.
**Modes** Layout (Ctrl+1), Edit (Ctrl+2), Perform in Window (Ctrl+3), Full Screen (Ctrl+4, Esc leaves).
Edit: toolbar on top; Patch List left; workspace centre top; Channel Strips right; inspector below the workspace.
Layout: screen-control inspector left; workspace centre; Screen Controls palette below. Ctrl+5/6/7 hide inspectors, strips, workspace.
Toolbar: mode buttons, CPU/memory/MIDI activity, tempo, transport, metronome, tuner, panic, master mute, record, master level.
**Channel strips** audio, software instrument, external instrument, aux, output, master, metronome. Setting, input, MIDI FX, instrument,
audio FX, 8 sends (pre / post fader / post pan), output, icon, pan (balance or stereo), fader, meter, mute, solo, colour, name. Long faders view.
Signal-flow strips can be shown. Reorder, bypass, copy of plug-ins. Alias strips share one instrument.
Inspector per strip: attributes (name, colour, icon, feedback protection, hardware bypass), MIDI input (device, channel, multitimbral, filters for
pitch bend/modulation/sustain/expression/aftertouch, controller transforms with graph, transpose, velocity scaling graphs, ignore tuning),
layer editor (low/high key, low/high floating split 0-12, velocity min/max with offsets, key-range override Off/Replace/Add),
expression settings (volume/pan/expression follow CC7/10/11).
**Screen controls** panel: MIDI activity, knob, directional knob, faders V/H, button, drum pad, level meters V/H, VU, parameter text, drawbar,
progress, waveform, selector, text, background, smart controls. Shelf: keyboard, mod/pitch wheel, sustain, foot pedal, foot switch. Groups.
Layout actions: align, distribute, group, lift/stamp, learn, aspect ratio, import/export layout, duplicate, delete, zoom.
**Mapping** Several per control, at concert/set/patch level with override. Destination = strip parameter, plug-in parameter, action, or all strips.
Range min/max, invert, graph, saved value, on patch change (setting / keep / reset to saved / match hardware), hardware move
(setting / jump / pickup / relative), velocity use, momentary. MIDI Thru automatic or off. Mapping browser and learn (Ctrl+L).
MIDI input transform at concert, set or patch level: block or remap a controller.
**Actions** current program, next/previous patch, ±10, next/previous set, set/concert/patch name, tuner, master tuning ±100 cents, master mute,
tap tempo, metronome, beat clock, beat count, MIDI display, panic, CPU, record, play/stop, play, stop, continue, reset/compare patch,
current time, smart tab, Link peers and quantum, all-strip octave up/down, show plug-in window, image page.
**Patch change** sounding notes finish in the old patch; its audio strips fade after the "silence previous" time; defer; instantly silence;
program change by channel/device/bank; send unused program changes.
**Playback** file, groups, snap (off/beat/bar/cycle/marker), sync, play from start / continue, cycle, fade, transpose, varispeed, markers, FLAC/WAV/AIFF/MP3.
**Loopback** record, overdub, replace, reverse, undo, clear, length in bars, sync on by default, fade, varispeed.
**Other** metronome, tuner, tempo (tap, MIDI clock, set/patch), recording to a file, MIDI message monitor (search, filter, pause, export),
MIDI FX (arpeggiator, chord trigger, modifier, note repeat, randomiser, scripter, transposer, velocity), settings (general, audio,
recording, MIDI, view, sampler), customisable shortcuts, templates, undo/redo, autosave.
**Shortcuts** (Cmd = Ctrl off macOS): new patch Alt+Ctrl+N, set Alt+Ctrl+S, import Ctrl+I, export Ctrl+E, previous/next patch Ctrl+Up/Down,
previous/next set Ctrl+Left/Right, audio strip Alt+Ctrl+A, instrument Alt+Ctrl+I, signal flow Alt+Ctrl+F, set from selection Alt+Shift+Ctrl+S,
(Meta is Control on a Mac; elsewhere Meta+ is Alt+Shift+, import layout is Alt+Ctrl+O, export Alt+Ctrl+E) panic Meta+P, tap Meta+T, mute Meta+M, record Meta+R, play Space, tuner Ctrl+T, settings Ctrl+Comma, assignments and mappings Shift+Ctrl+M, workspace Shift+Ctrl+W, MIDI monitor Alt+Ctrl+M,
group Shift+Ctrl+G, import layout Meta+Ctrl+O, export Meta+Shift+Ctrl+S. Full screen: arrows, P panic, M mute.

## File format (observed)
`X.concert/` (or the bundle's own root): `data.plist` (document), `base.plistZ` (zlib keyed archive), `workspace.layout/setupZ.layout` (zlib keyed
archive: HardwareSetup.controllerMapping = control -> MIDI assignment; plug-in views and models), `Concert.patch/data.plist` with `nodes`
(ordered child .patch names), `channels`, `patch.engineNode` (name, tempo, tuning, program change, mappings...), one `.cst` per strip.
A node with children, or with `expanded`/set icon, is a set. Details: docs/format.md.
`.cst`: OCuA container of length-delimited UCuA blocks; slot at 18-19, preset name 50-109, display name 156-167, role 187.
Reference plug-ins cannot run here: keep their data, show the slot's name, and offer our nearest processor as a substitute.

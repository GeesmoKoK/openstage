# Audit round 10: functions and interface against MainStage 5.0.1

Areas: mapping browser and graphs, channel strip menus, patch change, Playback and Loopback controls, recording; layout learn and undo
skimmed. Found by reading code; nothing was built and the findings were not reproduced in the running program. Guide pages are version 5.0
of the official MainStage User Guide.

Only one interface difference is reported: nothing else found was both real and worth a performer's time.

## Functions

### F1. A plug-in's bypass cannot be mapped, so no footswitch can turn an effect on or off
- Reference: a screen control can be mapped to the parameters of a plug-in
  (https://support.apple.com/guide/mainstage/map-to-channel-strip-and-plug-in-parameters-mstgf1477b4c/5.0/mac), and its concert files hold
  a separate kind of mapping for a plug-in's bypass, which ours reads (src/format/mapping.cpp:30). The text of the page is not in build/ref
  and did not load from the site, so the file format is the evidence.
- Ours: the engine drives such a mapping (src/live/live_engine.cpp:418, 503) and it is saved (src/format/mapping.cpp:69, 115), but nothing
  can create it. The browser lists only the processor's parameters (src/ui/mapping.cpp:41-47). The bypass tab of a slot and the On button
  of the plug-in window report no touch for Learn (src/ui/strips.cpp:73, src/ui/plugin_window.cpp:188).
- Reproduce: in a new concert, put a delay on a guitar strip, select a button on the stage and try to make it switch the delay.
- Repair: in the `plug` lambda add a "Bypass" entry with `paramId = format::kBypassParam`; let both bypass buttons call `Session::touch`;
  draw such a smart control as a toggle (src/ui/workspace.cpp:69). Add a `ui_test` check. About 10 lines.

### F2. A patch change cuts the release and effect tails of software instruments (open since round 9)
- Reference: the time after which the previous patch is silenced holds for audio and external instrument strips only, not for software
  instrument strips (https://support.apple.com/guide/mainstage/general-settings-mstgaa975f69/5.0/mac).
- Ours: every strip left behind is faded after `silencePreviousSec` (src/live/live_engine.cpp:909-913),
  8 seconds by default (src/live/live_engine.h:25).
- Reproduce: patch with a pad with a long release or a long reverb on its instrument strip, set the time to 1 s, play, release, change
  patch: the sound is cut after a second.
- Repair: at line 912 leave `StripType::Instrument` out of the age test (`e.kill` stays for "Silence the previous patch at once"), and a
  `live_test` check beside the one for audio strips. About 6 lines.

### F3. A loop cannot set the tempo of the concert
- Reference: Loopback's Action menu has a choice for Sync off: the first take is recorded freely, and ending it sets the loop length and
  the tempo from its duration and starts the clock
  (https://support.apple.com/guide/mainstage/loopback-action-pop-up-menu-mstg554dac5a/5.0/mac).
- Ours: Loopback only reads the tempo (src/live/loopback.cpp:85); it has no such parameter (lines 20-31) and no way to set the tempo or
  start the transport. A free take leaves tempo and clock as they were.
- Reproduce: stop the transport, switch Sync off, play a riff without a click into Loopback, press Record to close it, then switch on an
  arpeggiator or a synced delay: they run at the old tempo, not with the loop.
- Repair: a "Set tempo after first take" switch; `close` offers the tempo that makes the take a whole number of bars, nearest to the
  present one, through `LoopbackApi`; the engine takes it up, calls its `setTempo` and starts the transport. About 30 lines.

## Interface

### U1. The graph windows show no numbers
- Reference: while a point is dragged its input and output values are shown beside the pointer, and a double click allows typing them; a
  graph can also be made of steps (https://support.apple.com/guide/mainstage/work-with-graphs-mstg2b0537ff/5.0/mac).
- Ours: `CurveEdit` draws grid, line and points without any text (src/ui/editors.cpp:16-23); a double click adds or removes a point
  (line 31). The only ways to set a value are dragging by eye and six ready shapes (lines 48-51).
- Reproduce: open the velocity graph of a strip and try to put a point at velocity 100 with output 64.
- Repair: while a point is selected or dragged, write "in → out" beside it on a 0 to 127 scale (percent for a parameter graph), and move
  the selected point with the arrow keys by one unit. About 15 lines. Typing values and stepped graphs can wait.

## Outcome

All four were checked against the source and are true; F2 and F3 were also found in the guide. All four are repaired.

- **F1**: Bypass is listed first under every plug-in in the mapping browser, and both bypass buttons can be used for Learn.
- **F2**: software instruments ring on after a patch change until they are silent by themselves. The time limit still holds for strips with
  a Playback, a Loopback or a MIDI effect, since a backing track or a latched arpeggio would never end.
- **F3**: Loopback has "Set Tempo". With Sync off and no fixed length, the end of the first take sets the tempo that makes it a whole number
  of bars, nearest to the present tempo, and starts the clock with the loop.
- **U1**: the selected point of a graph shows its input and output, and both can be typed below the graph. The arrow keys move it by one
  unit, with Shift by ten. Graphs made of steps are still missing.

Found on the way: a script was switched off for good when one call took over 100 ms, which a busy computer can cause; the limit is 500 ms now.

Still open: recording takes outputs 1 and 2 only; Loopback has no monitoring only while recording; and the points left open in round 9.

# Audit round 11: functions and interface against MainStage 5.0.1

Areas: arpeggiator controls, layers, keyboard screen control, Playback, recording settings, Perform keys, new-concert dialogue and undo
skimmed. Found by reading code; nothing was built and the findings were not reproduced in the running program. Guide pages are version 5.0
of the official MainStage User Guide.

Only two interface differences are reported: nothing else found was both real and worth a performer's time.

## Functions

### F1. A bypassed layer in a concert plays anyway, and a layer cannot be bypassed
- Reference: each instrument layer has a checkbox that bypasses its MIDI input; the layer darkens and the instrument does not play
  (https://support.apple.com/guide/mainstage/bypass-a-layer-lgcp34a1d189/5.0/mac).
- Ours: the layer in a `.cst` is read key by key and `bypass` is not among them (src/format/cst.cpp:80-94), although ours writes that key,
  always false, into new strips (src/format/cst.cpp:182). The strip has no such field, and whether it takes notes depends on type, channel
  and device only (src/live/live_engine.cpp:636-639). The box has been open since round 5; the lost state on opening was not noted then.
  That the reference stores the box in this key is inferred from its name; no sample with a bypassed layer was looked for.
- Reproduce: in MainStage bypass one layer of a two-layer patch, save, open in OpenStage and play: both layers sound.
- Repair: `Strip::layerBypass`, read and written in cst.cpp (and src/format/extra.h), left out in `hears`, a checkbox on the Layer page and
  a dimmed row in the layer editor; a check in `format_test` and `live_test`. About 25 lines.

### F2. "Velocity feel" of the keyboard does nothing
- Reference: the keyboard screen control has a velocity sensitivity slider that changes how hard one must play to reach full velocity
  (https://support.apple.com/guide/mainstage/keyboard-screen-control-parameters-mstged5131fb/5.0/mac).
- Ours: the inspector offers it (src/ui/inspector.cpp:246) and it is kept in OpenStage's part of the file (src/format/extra.h:46), but
  nothing reads `velocitySensitivity` (src/model/concert.h:120): not the engine, not the screen. The layout file's `keyboardSensitivity` is
  not read either and new keyboards write a fixed 64 (src/format/layout_file.cpp:149, 282).
- Reproduce: select the keyboard of the stage, set Velocity feel to 100 %, play softly into an instrument: nothing changes.
- Repair: in the engine, bend the velocity of note-ons that come from a layout keyboard's device with a power curve of that value
  (`127 * (v/127)^(2^-s)`), for the strips and the on-screen typing alike; a `live_test` check. About 15 lines. The scale of the key in the
  layout file is not known, so leave it alone.

### F3. The arpeggiator has one Latch mode only (open since round 3)
- Reference: Latch has a menu of modes; besides starting anew there is Transpose (one key moves the latched pattern to that pitch), a gated
  form of it, Add (keys join the latched notes), Add only while held, and Through (play along over the latched pattern)
  (https://support.apple.com/guide/mainstage/arpeggiator-control-parameters-lgce2a327604/5.0/mac).
- Ours: one Latch switch (src/live/midi_fx.cpp:268); the next chord always replaces the notes (src/live/midi_fx.cpp:305-307).
- Reproduce: latch a chord, then press one key a fifth up to move the arpeggio: it collapses to that single note.
- Repair: a "Latch Mode" parameter, added after the step parameters so that saved ids stay, with Start anew, Transpose and Add in `press`,
  its names in src/ui/plugin_window.cpp:49, and a test. About 25 lines. The other three modes can wait.

## Interface

### U1. A screen control cannot show where the hardware stands
- Reference: a checkbox in the control's attributes makes it show the value of the assigned hardware control instead of the parameter's, for
  a pedal or for a control with several mappings
  (https://support.apple.com/guide/mainstage/set-screen-controls-show-hardware-mstg02e21cb5/5.0/mac).
- Ours: a control always draws `controlValue` (src/ui/workspace.cpp:60); there is no option in `ScreenControl` (src/model/concert.h) or in
  the layout inspector. The engine already knows the hardware position (src/live/live_engine.cpp:769).
- Reproduce: map a foot pedal to a volume with range 0.3 to 0.6 and move it: the drawing on the stage moves over that part only.
- Repair: a "Show the hardware value" box, kept in OpenStage's part of the file, an engine accessor for the raw value, used at
  workspace.cpp:60. About 15 lines.

### U2. The arrow keys do not move between channel strips (open since round 4)
- Reference: Left and Right select the strip beside the selected one
  (https://support.apple.com/guide/mainstage/channel-strips-edit-mode-keyboard-shortcuts-mstg2d261bd1/5.0/mac).
- Ours: src/ui/strips.cpp handles no arrow key; its keys are Return, Space, Delete and F2 (lines 120-123, 149).
- Reproduce: click a strip name and press Right: the selection stays.
- Repair: a `keyPressEvent` on the strips area that selects the strip before or after in the order shown; a `ui_test` check. About 12 lines.

## Outcome

All five were checked against the source and are true. All five are repaired.

- **F1**: "Plays" on the Layer page of a strip; a layer that is off is drawn dim in the layer editor and takes no notes. It is read from and
  written to the `bypass` key of the layer. That key is inferred from its name: no concert with a bypassed layer was at hand.
- **F2**: "Velocity feel" of a stage keyboard bends the velocity of its device, for the strips only, not for pads and other controls.
- **F3**: the arpeggiator has "Latch Mode": start anew, transpose, or add. The other modes of the reference are missing.
- **U1**: "Show the hardware value" on a control. Until the hardware has moved once, the parameter is shown.
- **U2**: with a strip's name in focus, which a click on the strip gives, Left and Right select the strip beside it.

Still open: Playback has no relative position in Play From, and no Count-in and Metronome buttons; the arpeggiator has no Clear or Delete
Last; layer properties cannot be copied; and the points left open in round 10.

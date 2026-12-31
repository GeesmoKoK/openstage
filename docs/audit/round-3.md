# Audit round 3: functions and interface against MainStage 5.0.1

Areas: Playback, Loopback, MIDI FX, graphs and controller transforms, Layout editing, concert level, MIDI pass-through, busses and sends,
mappings. Found by reading code; nothing was built and the findings were not reproduced in the running program. Guide pages are version 5.0
of the official MainStage User Guide.

## Functions

### F1. Mapping a pedal or wheel control takes it away from the instrument
- Reference: a screen control's MIDI Thru is Automatic by default for volume, pan, expression, sustain, modulation, pitch bend and
  aftertouch, and such messages reach the channel strips; most other controls default to not passing
  (https://support.apple.com/guide/mainstage/how-mainstage-passes-through-midi-messages-mstg38547ca4/5.0/mac). Mapping is not one of
  the conditions the page gives.
- Ours: src/live/live_engine.cpp:707, `taken |= !h.thruAuto || c.mapped`: any mapped control swallows its message, whatever its type.
  `taken` blocks it from the strips (line 757, and line 667 onwards). The option is worded that way too ("Pass on when it is not mapped",
  src/ui/inspector.cpp:247).
- Reproduce: put a sustain or mod wheel control on the stage, learn the pedal or wheel, map it to any parameter, play: the instrument no
  longer sustains or modulates.
- Repair: in `controls`, do not count `c.mapped` when the assignment is pitch bend, aftertouch or controller 1, 7, 10, 11 or 64:
  `taken |= !h.thruAuto || (c.mapped && !performance)`. About 3 lines and a `live_test` check. Not covered by this: the reference also
  blocks an unmapped ordinary knob by default, and ours passes it.

### F2. A send or an output to a bus gives no aux, so the signal is lost
- Reference: choosing a bus in a Send slot makes the matching aux appear at the concert level
  (https://support.apple.com/guide/mainstage/add-concert-wide-effects-mstg79ec4cc4/5.0/mac); the same for an Output slot set to a bus
  (https://support.apple.com/guide/mainstage/use-auxes-to-control-channel-strip-output-mstg7ad67acc/5.0/mac).
- Ours: "Add a send" only appends a bus number (src/ui/inspector.cpp:187) and the Output list only stores it (line 147). An aux is made
  only by the add dialog (src/ui/strips.cpp:275). The engine clears a bus that nobody reads (src/live/live_engine.cpp:963).
- Reproduce: new concert, set an instrument strip's Output to Bus 1: silence. Add a send to Bus 1 and raise it: nothing is added.
- Repair: a helper called from both places: if no aux with `input == bus` exists at the concert or on the path of the selected level, add
  one to the concert in the same `s_.edit`. About 12 lines.

### F3. A playing file cannot be looped by section, and markers cannot be made
- Reference: Cycle repeats the part between the current marker and the next one (the whole file without markers)
  (https://support.apple.com/guide/mainstage/playback-transport-and-function-buttons-mstg0546b4ee/5.0/mac). Markers are added, renamed
  and removed from the waveform's shortcut menu
  (https://support.apple.com/guide/mainstage/use-markers-with-the-playback-plug-in-mstg0f1453c6/5.0/mac).
- Ours: Cycle runs between two fixed times in seconds, `Cycle Start` and `Cycle End` (src/live/playback.cpp:180 and 203). Markers come
  only from the cues of a WAV file (`readCues`); nothing in src/ adds or edits one.
- Reproduce: load a WAV with song-section markers, turn Cycle on during the chorus: the whole file repeats. Load an MP3: there is no way
  to mark the chorus.
- Repair: first, when both cycle times are 0 and the file has markers, take the section around the playhead at the moment Cycle is turned
  on (about 10 lines). Marker editing, kept in the slot's state and offered by the waveform of U2, is a second step (about 40 lines).

## Interface

### U1. A channel strip has no Send or Output slot to click
- Reference: on the strip itself, click a Send slot and choose a bus
  (https://support.apple.com/guide/mainstage/add-concert-wide-effects-mstg79ec4cc4/5.0/mac), or click the Output slot and choose a bus
  (https://support.apple.com/guide/mainstage/use-auxes-to-control-channel-strip-output-mstg7ad67acc/5.0/mac).
- Ours: a strip shows a label and a knob only for sends that already exist (src/ui/strips.cpp:215-219), with no empty slot, and the
  output is a plain label (line 220). Both are changed in inspector tabs.
- Reproduce: look for a way to send a strip to a reverb bus from the Channel Strips area.
- Repair: the output label becomes a flat tool button with the same list as the inspector, and one empty "Send" button under the knobs
  lists the busses; the existing send label gets a menu to change bus or remove. Shares the helper of F2. About 30 lines.

### U2. The Playback and Loopback windows show no waveform or position, and their buttons need two clicks
- Reference: both windows have a waveform display with playhead and ruler, a row of transport buttons and a position and length display
  (https://support.apple.com/guide/mainstage/playback-interface-mstg93cd8d05/5.0/mac,
  https://support.apple.com/guide/mainstage/loopback-interface-mstg81137dcd/5.0/mac).
- Ours: they are the generic parameter window (src/ui/plugin_window.cpp:134 onwards, `PluginWindow::build`); plugin_window.cpp never draws a waveform or reads the
  position. Next Marker, Previous Marker, Return To Start and Clear are on/off parameters (src/live/playback.cpp:91-92,
  src/live/loopback.cpp:18), so they are latching buttons (plugin_window.cpp:125), while the plug-ins act only on the rise
  (playback.cpp:113, loopback.cpp:35).
- Reproduce: open a Playback with a marked file: no way to see where it is. Press Next Marker twice: it moves once, the second click only
  releases the button. The same for Loopback's Clear.
- Repair: in `paramWidget`, make those four momentary (set max, then min at once), about 4 lines. Then a waveform strip on top of the two
  windows with playhead, markers and time, reusing `filePeaks` and the painting of the Waveform screen control; click to locate. About
  35 lines for Playback; Loopback needs peaks from its buffer, so show only position and length there.

### U3. No table of assignments and mappings
- Reference: a tab above the workspace lists, for the selected patch, set or concert, every hardware assignment with its screen control
  and mapping, and marks the row of the control being moved
  (https://support.apple.com/guide/mainstage/overview-of-assignments-and-mappings-mstgd5eb2191/5.0/mac).
- Ours: mappings are seen one control at a time (`MappingPanel`, src/ui/inspector.cpp:196) and the hardware side only in Layout mode
  (line 242 onwards). The View menu (src/ui/main_window.cpp:112) has no such view.
- Reproduce: before a gig, try to find out what every knob does in one patch: each screen control has to be clicked in turn.
- Repair: a read-only window like the MIDI monitor: a `QTableWidget` with device and message, control name and
  `effectiveMappings(s_.nodePath(), uid)` names; double click selects the control; rebuilt on `selectionChanged`. About 40 lines.

## Outcome

All six were checked against the source and the guide text and are right. All six are repaired.

- **F1**: a pedal, wheel, volume, pan, expression or aftertouch message now also reaches the instruments when its control is mapped. Every
  other controller stops at its control, mapped or not, as in the guide: this also closes the difference that the finding left out. The
  inspector offers By its kind, Always and Never. `live_test` covers the four cases; an older check that expected the opposite was corrected.
- **F2**: choosing a bus for a send or an output adds a bus return to the concert, unless the strip already has one within reach. The bus
  and its return are one undo step.
- **F3**: with both cycle times at 0, Cycle repeats the section between markers that holds the playhead, and a jump to another marker
  changes the section. Markers can be added, renamed and removed from the menu of the waveform. They are kept in the concert, not in the
  audio file, and belong to that file only. Also added: Play From has Current marker, and without markers Next and Previous move by eight
  bars or 20 seconds.
- **U1**: a strip has a Send slot, a menu on every send (bus, position, mute, remove) and an Output slot.
- **U2**: both windows draw the waveform with playhead, markers, position and length; a click in Playback goes to that place. The buttons
  of the transport share one row. Next Marker, Previous Marker, Return To Start and Clear spring back in the plug-in itself, so a mapped
  screen button also acts on every press.
- **U3**: a tab beside the workspace (Shift+Ctrl+M) lists hardware, control, mapping and the level that sets it, and marks the row that
  receives MIDI. The MIDI monitor moved to Alt+Ctrl+M.

Also repaired from what was seen outside the six: Shift and drag moves a selected control along one axis. Our waveform shows the whole file
with a moving playhead, where the reference scrolls the file under a fixed one.

Repaired after the round: playbacks and loopbacks share 26 groups, start, stop, jump, cycle, fade, record, undo and reverse together, and
starting one group stops the others; both have a Fade button that can be taken back. A group of screen controls moves as one in the guide
too, so that note was not a difference.

Still open for a later round: more latch modes in the arpeggiator, creating an assignment from the table, and the Count-in and Metronome
buttons of Playback and Loopback.

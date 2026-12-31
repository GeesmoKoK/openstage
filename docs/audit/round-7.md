# Audit round 7: functions and interface against MainStage 5.0.1

Areas: layer editor, concert and set strips and their overlap, tempo across patches, patch change, saving of values, metronome,
arpeggiator, missing plug-ins, layout import, undo. Found by reading code; nothing was built and the findings were not reproduced in the
running program. Guide pages are version 5.0 of the official MainStage User Guide.

Only one interface difference is reported: nothing else found was both real and worth a performer's time.

## Functions

### F1. A patch strip cannot take keys back from a concert or set strip
- Reference: the override choice (Off, Replace, Add) is set on the patch's own strip, and is offered when the set or the concert has an
  instrument or external strip
  (https://support.apple.com/guide/mainstage/override-concert-and-set-level-key-ranges-mstg1499d5f5/5.0/mac).
- Ours: the box is shown only when the strip belongs to a set or the concert, `owner->kind != Node::Patch` (src/ui/inspector.cpp:179).
  The engine reads the value on the lower strip (src/live/live_engine.cpp:654-655), so on a concert strip it does nothing at all, and on a
  patch strip it can only come from a file (src/format/cst.cpp:87). The first entry, "Play both", is Off, where the level above wins.
- Reproduce: give the concert a bass strip up to B2 and a patch a full-range piano. Select the piano, Layer tab: no override box, and
  there is no way to make the piano sound below B2 in this one song.
- Repair: show the box on a patch or set strip when a level above has an instrument or external strip, and name the entries after what
  they do ("The level above keeps its keys", "This strip takes them", "Both play"). Add a `ui_test` check. About 5 lines.

### F2. A patch without its own tempo drops the running tempo back to the concert's
- Reference: the concert tempo is used when the concert is opened; after that the tempo stays until it is tapped, set, or a patch or set
  with its own tempo is chosen (https://support.apple.com/guide/mainstage/overview-of-tempo-mstg13000fe6/5.0/mac,
  https://support.apple.com/guide/mainstage/tempo-changes-during-performance-mstg912b74c2/5.0/mac).
- Ours: the concert always has a tempo (src/model/concert.cpp:117, src/format/concert_file.cpp:206), and `applyTempo` takes the deepest
  node that has one (src/live/live_engine.cpp:460-461). Going from a patch with its own tempo to one without applies the concert's again.
  Between two patches without one the tapped tempo stays, so the result depends on where you came from.
- Reproduce: concert 120, "Verse" with its own 92, "Chorus" without. Choose Verse, then Chorus: delays, arpeggios and playback jump
  to 120.
- Repair: apply the concert's tempo only after opening and when its value is edited; apply a set's or patch's tempo each time the path
  comes to own it. Add a `live_test` check. About 8 lines.

### F3. Saving does not keep the values that were changed on stage
- Reference: saving writes the changed values of mapped parameters of the current patch, and with "Keep current value" those of every
  patch that was changed (https://support.apple.com/guide/mainstage/how-saving-affects-parameter-values-mstg2ab24b77/5.0/mac).
- Ours: a screen control or hardware move changes only the running engine (`setNorm`, src/live/live_engine.cpp:493-517). `Session::save`
  captures VST3 states only (src/ui/session.cpp:72-84, 267-285). The move does not mark the concert as changed, so closing asks nothing.
  Only the separate command "Keep the controls' present values" writes `Mapping::saved` (src/ui/main_window.cpp:92), and that does not
  change the level or parameter that a reload starts from under "Keep" (src/live/live_engine.cpp:485).
- Reproduce: map a knob to a filter cutoff or a strip's volume, set it at soundcheck, save, open again: the old value is back.
- Repair: before writing, copy the live values of mapped targets (strip level, pan, mute, solo, sends, plug-in parameters) into the
  concert for the current patch, or for all touched patches under "Keep", and let a mapped move mark the concert as changed. About 35
  lines.

## Interface

### U1. The metronome has no channel strip, so its level cannot be reached while playing (open since round 5)
- Reference: a metronome strip can be shown in the Channel Strips area, with its level and output
  (https://support.apple.com/guide/mainstage/control-the-metronome-mstga52a0b66/5.0/mac).
- Ours: unless the file already carries one, the engine makes a hidden strip (src/live/live_engine.cpp:329-331) that is in no list: it has
  no column in the strips and no entry in the mapping browser (src/ui/mapping.cpp:35-36). Level and output are only in the Metronome tab
  of the concert inspector (src/ui/inspector.cpp:96-101).
- Reproduce: new concert, start the metronome, try to turn the click down from the strips or a fader of your controller: there is none.
- Repair: a "Show metronome strip" command that adds a `StripType::Metronome` strip to the concert with the present level and output.
  The engine, the strips and the mapping browser already handle such a strip. About 12 lines.

## Outcome

All four were checked against the source and are true. All four are repaired.

- **F1**: "Keys of a strip above" is on the Layer page of a strip when a set or the concert above it has an instrument or external strip:
  they stay with that strip, are taken by this one, or both play.
- **F2**: the concert's tempo counts when the concert is opened and when its value is edited. After that the tempo stays until it is tapped,
  set, or a set or patch with its own tempo is reached. An older test had expected the opposite and was corrected.
- **F3**: saving keeps what mapped controls changed: level, pan, mute, solo, sends and plug-in parameters; of all patches when controls keep
  their value, else of the present one. A mapped move marks the concert as changed, so closing asks. The transport of Playback and Loopback
  is left out, or a concert saved while playing would open playing. Changes made by plain controller 7 or 10 are not kept.
- **U1**: Concert > Metronome strip adds the clicks as a strip of the concert; its level can be mapped like any other.

Still open: the metronome does not restart the bar when it is switched on while the transport stands; a missing plug-in looks like a
healthy slot; and the points left open in round 6.

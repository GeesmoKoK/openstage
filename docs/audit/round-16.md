# Audit round 16: functions and interface against MainStage 5.0.1

Areas: undo with hosted plug-ins, recording, MIDI devices that drop out, notes, Loopback window. Found by reading code;
nothing was built and nothing was reproduced in the running program. Guide pages are version 5.0 of the official MainStage User Guide.

## Functions

### F1. Undo can roll back, and Remove can lose, what was set in a plug-in's own window
- Reference: the guide was not found to say what Undo does with settings made inside a plug-in window.
- Ours, roll back: every undo step keeps a whole copy of the concert, plug-in states as last read (src/ui/session.cpp:159). The state is
  read again by each save, timed copy, copy or delete (src/ui/session.cpp:306, :118), and the timed copy runs each minute
  (src/ui/session.cpp:49). Undo swaps the old copy in (src/ui/session.cpp:171) and the engine loads any state that differs into the plug-in
  (src/live/live_engine.cpp:227). So undoing an unrelated rename also puts every VST3 sound back to how it was at that step.
- Ours, loss: Remove, replacing a plug-in from the slot menu and Paste do not read the state first (src/ui/strips.cpp:63, :75, :80); the
  same for loading a sound into a strip (src/ui/library.cpp:230). Undo then brings the plug-in back as last saved, or at its defaults.
- Reproduce: rename a patch; change a sound in a VST3 window; wait a minute or press Ctrl+S; press Ctrl+Z: the old sound is back. Second:
  change a sound, at once choose Remove on the slot, then Undo: the change is gone for good.
- Repair: read the states before those four edits, and when a newly read state replaces an older one, replace the same older state of that
  slot in the undo and redo copies too, so that only edits made by OpenStage (preset, paste) are undone. About 25 lines.

### F2. A recording that stops being written (full disk, drive pulled out) still looks like it is running
- Reference: the guide gives size limits per file type
  (https://support.apple.com/guide/mainstage/record-your-performances-mstg79dbba37/5.0/mac) and was not found to speak of a full disk.
- Ours: the writer throws away how many frames were written and always reports success (engine/media/audio_file.cpp:302-323), and the
  recording thread does not look at it either (src/live/live_engine.cpp:1170). Only a file that cannot be created is reported
  (src/live/live_engine.cpp:1162, src/ui/main_window.cpp:154). The Record button stays lit to the end of the show.
- Reproduce: set the recording folder to a small drive (or a tmpfs of a few MB), record past its size: no message, the button stays lit.
- Repair: `write` returns false on a short write; the thread then sets the error text, drops `recOn`, and the banner shows it even though
  recording had started. About 15 lines.

### F3. A keyboard that drops out and is back within four seconds stays deaf; one that is pulled out leaves its notes sounding
- Reference: the guide was not found to mention either.
- Ours, deaf: ports are compared by name every 4 s (src/ui/session.cpp:399-413) and the ALSA client numbers are cut off the name
  (src/audio/rt_midi_driver.cpp:70). A replug between two looks leaves the name unchanged, so nothing is closed, and `openInput` returns at
  once because the old handle is still listed (src/audio/rt_midi_driver.cpp:21). That handle is no longer connected to the device.
- Ours, hanging: a port that has gone is only closed (src/ui/session.cpp:407). Its held notes and its sustain pedal are not released
  anywhere in src/live, so they sound until Panic.
- Reproduce (Linux): hold a chord and pull the USB cable: the chord stays. Pull and put back the cable within a second or two: no key plays.
- Repair: the driver tells whether an open input still has its sender (ALSA: a subscription query, or the port announcements) and reopens it
  if not; on a lost or reopened input the engine sends note off and pedal up for what that port holds. About 40 lines.

## Interface

### U1. The notes of a patch (lyrics, chords) cannot be shown on the stage
- Reference: a Parameter Text control mapped to the Current Notes action shows the notes of the patch in the layout
  (https://support.apple.com/guide/mainstage/add-text-notes-to-a-patch-lgcpd11e57d7/mac).
- Ours: notes are typed and saved (src/ui/inspector.cpp:116, src/format/extra.h:59) but nothing draws them. There is no such action
  (src/model/concert.h:73-77), and a text control shows only its own text or the text set per level (src/ui/workspace.cpp:48-65). The notes
  field even says that a text control on the stage can show them. So in Perform mode, lyrics written there are out of reach.
- Reproduce: type a line in the Notes of a patch, put a text control on the stage, perform: the line is nowhere.
- Repair: a "Current notes" action, listed with the others, whose text is that of the sounding patch; a text or parameter text control wraps
  it over several lines. Stored in OpenStage's part of the file. About 20 lines.

### U2. Loopback has no Snap To menu
- Reference: Loopback starts, stops and closes the first take at once, on the next beat, on the next bar, or after the set length
  (https://support.apple.com/guide/mainstage/loopback-sync-snap-play-parameters-mstge16229b7/mac). Listed as still open since round 14.
- Ours: with Sync on and the clock running it always waits for the bar, else it never waits (src/live/loopback.cpp:93). A player who wants
  to stay in time but punch in on the next beat cannot.
- Reproduce: Sync on, transport running, press Record on beat 2: recording starts only at the next bar, and no setting changes that.
- Repair: a "Snap To" choice (off, beat, bar, loop) used where `due` is computed; the default stays bar. About 12 lines.

### U3. A channel strip has no notes of its own
- Reference: each strip has a Notes field in its inspector
  (https://support.apple.com/guide/mainstage/add-text-notes-a-channel-strip-inspector-lgcp4532ddb4/mac).
- Ours: a strip holds no such text (src/model/concert.h:35-71); only concert, set and patch have a Notes tab (src/ui/inspector.cpp:116).
- Reproduce: select a strip and look for a place to write what its pedal or split is for.
- Repair: a text field on the strip, a Notes tab in its inspector, saved in OpenStage's part of the file. About 15 lines.

## Outcome

All six are true. F1 was reproduced with a test first; the others were confirmed in the source.

- **F1**: a sound set in a plug-in's own window is no step of undo and stays through Undo and Redo. Remove, replace, Paste, presets and loading
  a sound read it first, so that Undo brings it back. Tested with a stand-in; not with a commercial plug-in.
- **F2**: a recording that cannot be written any more stops, and the banner says so. Tested with a limit on the size of files.
- **F3**: a lost device lets go of its notes and its pedal, within four seconds. On Linux a USB device that was out for a moment is connected
  again by the MIDI library, which could do so but was not asked to. Not tried with a real keyboard. Still open: a chord held while the plug is
  out for less than four seconds may go on until Panic; on macOS and Windows a short interruption is not noticed.
- **U1**: the action "Notes of the patch", for a parameter text. The letters are as large as the text allows.
- **U2**: "Snap To" in Loopback: off, beat, bar (as before) or the end of the loop.
- **U3**: a Notes tab for strips.

Found on the way: on Windows a concert whose own backing track was open could probably not be saved, since a folder with an open file cannot
be renamed there. It is now replaced file by file in that case. Seen from a failed test on Windows, not from a user's report.

Still open: a WAV recording ends at 4 GB; the sign for feedback protection and the polyphonic click were not compared.

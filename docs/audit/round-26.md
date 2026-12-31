# Audit round 26

Areas: diff of round 25, undo, learning, closing and opening while something plays, external clock, tuner, splits and transposing, sleep.
Found by reading code; nothing was built or run.

## Functions

### F1. Undo of anything can throw back what was set in a plug-in's own window (brought in by round 25)
- Reference: the guide does not mention it. Undo should take back only the last step (the round 16 F1 and round 25 rule).
- Ours: `captureStates` now writes the present values into the open concert's `params` (src/ui/session.cpp:343), but the steps of undo and
  redo keep the old numbers; `newState` brings only their `state` up to date (src/ui/session.cpp:319-329). After the swap of a step
  (src/ui/session.cpp:171-173) the old number differs from what the engine holds and is sent to the plug-in
  (src/live/live_engine.cpp:244). `captureStates` runs inside Undo, at every autosave and on entering Perform.
- Reproduce: turn a VST3 parameter in our plug-in window; turn the same one in the plug-in's own window; move a strip's level; Undo.
  The level returns, and the parameter returns too, to the value of our window. The same happens to a parameter that a fader has moved
  since it was set in our window: Undo of something else makes it jump back.
- Repair: in `captureStates`, give each changed number also to the steps of undo and redo that held the old one, as `keepValues` does
  (src/live/live_engine.cpp:1362-1365). About 6 lines.

### F2. Closing OpenStage leaves external instruments sounding
- Reference: the guide does not mention it.
- Ours: the session takes the MIDI output away and closes it (src/ui/session.cpp:54-58) without sending a note off, pedal
  release or All Notes Off for what the strips hold; only queued MIDI files get one (`dropSending`). The window does not either
  (src/ui/main_window.cpp:294-295). Opening another concert does it right, since its strips are killed by the engine.
- Reproduce: an External Instrument strip with a latched arpeggio (or a held key, or the pedal down); close the window. The hardware
  keeps playing until it is switched off or gets a panic from elsewhere.
- Repair: before the output goes, run the engine's panic and drain what it sends (or send note off, 64 = 0 and 123 to every port and
  channel of the external strips). About 8 lines.

### F3. A Start from an external MIDI clock counts in, so OpenStage comes in one bar late
- Reference: the guide pages at hand do not say how a count-in and an external clock go together ("Overview of tempo in MainStage",
  https://support.apple.com/guide/mainstage/overview-of-tempo-mstg13000fe6/mac).
- Ours: a Start message gives the same command as our own Play (src/live/live_engine.cpp:807), which counts one bar in when "Count in
  one bar" is on (src/live/live_engine.cpp:1075). The other device does not wait. A Playback with Sync starts when the count ends
  (src/live/playback.cpp:179) and stays a bar behind; the metronome clicks over the first bar even if it is off.
  This was listed as "not checked" after round 24.
- Reproduce: tick "Count in one bar", follow the clock of a drum machine, press Start there with a synced Playback in the patch.
- Repair: a command of its own for the external Start, which plays at once. About 3 lines.

## Interface

None found that is worth a change.

## Outcome

All three are true and repaired, with a test each.

- **F1**: the steps of undo and redo take over what was set in the plug-in's own window or by a fader, so undoing something else leaves it alone.
- **F2**: at the end the engine runs its panic once more and sends what comes out before the MIDI ports close.
- **F3**: a Start from an external clock plays at once. Our own Play still counts in.

Repaired as well:

- Panic made the MIDI effects forget the notes that they had on. An arpeggiated note was then stopped by All Notes Off only, which not every
  instrument obeys. The effects now send the releases that were due.
- When several controls are learned in a row, a pedal or button that came up late was taken for the next control.
- The tuner lists as many inputs as the audio settings ask for, not eight at most.

Still open: closing a concert without changes asks nothing while it records or plays (the recording is closed properly).

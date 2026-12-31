# Audit round 24

Areas: diffs of rounds 15, 16 and 23, external strips, MIDI out, patch change, undo, autosave and saving, selector and text controls.
Found by reading code; nothing was built or run.

## Functions

### F1. Entering Perform, or a minute of editing, makes moved faders the patch's own values
- Reference: by default a mapped parameter returns to its saved value when a patch is selected; only saving keeps the present one
  ("How saving affects parameter values",
  https://support.apple.com/guide/mainstage/how-saving-affects-parameter-values-mstg2ab24b77/mac).
- Ours: the copy for a crash calls `captureAll` (src/ui/session.cpp:117-119), which writes what mapped controls changed into the open
  concert, not into the copy (src/ui/session.h:85, src/live/live_engine.cpp:1345-1356). The engine then takes these as the concert's values
  (src/live/live_engine.cpp:254), and "return on patch change" goes to them (src/live/live_engine.cpp:501-505) when the mapping has no saved
  value of its own. It runs every minute outside Perform (src/ui/session.cpp:49) and on entering Perform (src/ui/main_window.cpp:174).
- Reproduce: map a new fader to a strip's volume (0 dB), pull it down at soundcheck, enter Perform, go to another patch and back. The strip
  stays down, and a later Save keeps it so. Closing without saving is the only way back.
- Repair: autosave puts the values into a clone of the concert and writes that; the open concert and the engine are not touched.
  `keepValues` takes the tree to write into. About 20 lines. Copy, duplicate, export and "Save as a sound" go the same way (session.h:85).

### F2. A second after a patch change, the old patch silences the external instrument the new one plays
- Reference: the pages at hand say nothing of notes off sent to external instruments; a patch change must not cut what the new patch plays.
- Ours: the external strip left behind has no audio, so it counts as quiet after one second once no key of the old patch is down
  (src/live/live_engine.cpp:981). It then sends sustain off, and All Notes Off and All Sound Off on its port and channel
  (src/live/live_engine.cpp:1008-1019). The guard for a shared instrument covers plug-ins only, not two external strips on one port.
- Reproduce: two patches, each with an external strip to the same synth and channel (another program each). Change patch, hold a chord:
  after one second the synth goes silent and the pedal is released, while the keys are still down.
- Repair: in that block, leave out 64, 123 and 120 when a strip that is not a tail has the same port and channel; the note-offs for the old
  strip's own keys stay. Mark it in `link`, as `shared`. About 6 lines.

### F3. MIDI to external instruments leaves only when the window gets round to it
- Reference: external instruments are played live from the keyboard ("Use external MIDI instruments",
  https://support.apple.com/guide/mainstage/use-external-midi-instruments-mstg52ccce25/mac).
- Ours: the engine has a sending thread for this (src/live/live_engine.h:55, src/live/live_engine.cpp:1234-1238), but nothing calls
  `setMidiOutDirect`. All notes go out from `poll()` (src/live/live_engine.cpp:1483) on the window's 33 ms timer (src/ui/session.cpp:47).
  Notes are up to 33 ms late and unevenly spaced, and wait as long as the window is busy (loading sounds, the copy for a crash).
- Reproduce: play fast repeated notes or an arpeggio into an external synth; or play while a large patch is loaded ahead.
- Repair: `openMidi` hands `midi_->send` to `setMidiOutDirect`, and the destructor takes it back before `midi_.reset()` (session.cpp:56).
  `send` is already locked. About 4 lines.

## Interface

### U1. A selector that lists markers does not follow the playback
- Reference: a selector shows the current item ("Selector screen control parameters",
  https://support.apple.com/guide/mainstage/selector-screen-control-parameters-mstg65fecb51/mac; its text is not among the pages at hand).
- Ours: the current row is worked out from the position (src/ui/workspace.cpp:102-105), but the timer never redraws selectors
  (src/ui/workspace.cpp:127). It is drawn anew only on edits, a patch change or a change of selection (src/ui/workspace.cpp:16-18).
- Reproduce: map a selector to a Playback with markers, tick "Show markers of a playback", play: the highlight stays on the first section
  and a long list does not scroll.
- Repair: in `tick`, redraw a selector with `markers` when its current row changes. About 4 lines.

## Outcome

All four are true and repaired, with a test each.

- **F1**: the copy for a crash is made from a clone, which takes the values as they stand. The open concert keeps those that patches return to.
- **F2**: an external strip that is left sends no All Notes Off, All Sound Off or pedal release while a strip of the new patch plays the same
  port and channel.
- **F3**: MIDI for external instruments leaves on its own thread, within about a millisecond. Not tried with a real instrument.
- **U1**: a selector that lists markers follows the file.

Repaired as well:

- A mapped parameter of a VST3 plug-in went to the maker's default at a patch change, and so did not keep what the concert says. It now returns
  to its value in the concert, or to the last one that was saved. Tested with a stand-in and tried with one real plug-in (Dexed).
- A pitch wheel or aftertouch let go after a patch change left the earlier patch bent.
- An external instrument that is plugged in or switched on again gets its bank and program at once.
- A disk that reports an error only at the end of writing no longer costs the previous version of the concert.

Still open: copy, duplicate and export still write moved values into the open concert; an edited bank alone is sent only with the next patch
change; with Count-in on, the start of an external clock may count in as well (not checked).

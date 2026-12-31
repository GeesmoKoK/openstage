# Audit round 12: functions and interface against MainStage 5.0.1

Areas: saving, revert and recovery, recording, assignments table, layout learning, tuner, Playback, layers, settings. Found by reading code;
nothing was built and the findings were not reproduced in the running program. Guide pages are version 5.0 of the official MainStage User
Guide.

## Functions

### F1. Changed values stay after a patch change by default, and one choice of the setting does nothing
- Reference: by default, mapped parameters go back to their saved value when another patch is chosen; keeping the present value is the other
  choice, and with it saving replaces the saved values of the patches left behind
  (https://support.apple.com/guide/mainstage/how-saving-affects-parameter-values-mstg2ab24b77/5.0/mac,
  https://support.apple.com/guide/mainstage/general-settings-mstgaa975f69/5.0/mac).
- Ours: the default is Keep (src/live/live_engine.h:24, src/ui/session.cpp:377), so a save also writes what was changed in every patch
  (src/live/live_engine.cpp:1339). The setting offers four choices (src/ui/windows.cpp:130); the first, "Take the value of the patch", does
  the same as Keep on a patch change, since only Reset and Match do anything (src/live/live_engine.cpp:497-499). Reset needs a stored saved
  value (line 498): a level moved by a mapping without one stays, because the strip is only reloaded when the concert's value changes
  (src/live/live_engine.cpp:250).
- Reproduce: with fresh settings, map a knob to a level, turn it down, choose another patch and come back: it is still down. Save: the low
  level is now the patch.
- Repair: default to Reset; drop the first choice (map a stored 0 to Reset); on Reset without a saved value use the concert's value, as
  `resetControl` already does (src/live/live_engine.cpp:1306-1309). A `live_test` check. About 15 lines. Older tests may expect Keep.

### F2. Recording always takes outputs 1 and 2 (open since round 10)
- Reference: Recording settings choose which output is recorded
  (https://support.apple.com/guide/mainstage/recording-settings-lgcpb8964ed1/5.0/mac).
- Ours: the recorder is fed the first two hardware channels (src/live/live_engine.cpp:1013-1016); the Recording page has folder, resolution
  and count-in only (src/ui/windows.cpp:133-134).
- Reproduce: send the band mix to outputs 3 and 4, and a click to 1 and 2, and record: the file holds the click.
- Repair: a "Record output" list of pairs in the Recording page, kept in `LiveSettings`, used for `l` and `r` in the
  recorder. About 12 lines.

### F3. Play From has no position that follows the clock (open since round 3)
- Reference: besides start, present position and present marker, Play From can follow the MainStage clock, so that stopping and starting a
  backing track works like muting it and it stays in time
  (https://support.apple.com/guide/mainstage/playback-sync-snap-play-parameters-mstge93aad2f/5.0/mac).
- Ours: three choices (src/live/playback.cpp:89, 275).
- Reproduce: with the transport running, stop a backing track for four bars and start it again: it comes in from where it stopped or from
  the beginning, four bars late.
- Repair: a fourth choice that starts at the clock's time since bar one (beats of the transport at the file's tempo), and a check in
  `fx_test` or `live_test`. About 10 lines.

## Interface

### U1. The assignments table cannot assign or delete
- Reference: the table has a button that assigns hardware to the selected row and lets the mapping be changed there, and the Delete key
  removes a mapping or an assignment, all without leaving Edit mode
  (https://support.apple.com/guide/mainstage/create-and-delete-assignments-and-mappings-mstgff660d99/5.0/mac,
  https://support.apple.com/guide/mainstage/edit-assignments-and-mappings-mstgc96ccddb/5.0/mac).
- Ours: the table cannot be edited and a click only selects the control (src/ui/windows.cpp:92-94). Hardware is learned only in Layout mode
  (src/ui/inspector.cpp:252), and Delete in Edit mode does nothing with a control selected (src/ui/main_window.cpp:85).
- Reproduce: at the venue a fader turns out to send another controller number. In Edit mode there is no way to learn it again.
- Repair: an "Assign" button above the table that learns the next hardware movement for the selected row (the body of `armLearn`), and
  Delete on a row to remove its mapping, else its assignment. Controls without a place on the stage can be left out. About 35 lines.

### U2. The Playback window has no Count-in and Metronome buttons (open since round 3)
- Reference: both are among the transport buttons of Playback
  (https://support.apple.com/guide/mainstage/playback-transport-and-function-buttons-mstg0546b4ee/5.0/mac).
- Ours: the plug-in has no such parameters (src/live/playback.cpp:84-97). The metronome is in the toolbar; count-in is in Settings >
  Recording (src/ui/windows.cpp:134), which is hard to find for starting a song.
- Reproduce: open a Playback window and try to give the band a one-bar count before the track.
- Repair: two buttons in the transport row of the plug-in window that switch the program's metronome and count-in. About 15 lines.

### U3. No sign of which strip the tuner hears
- Reference: the strip that feeds the tuner carries a tuning-fork mark, and the order of the strips decides which it is
  (https://support.apple.com/guide/mainstage/tune-guitars-instruments-tuner-mstg4941117f/5.0/mac).
- Ours: the engine picks the strip (src/live/live_engine.cpp:338) and silences it (line 1006); nothing in src/ui/strips.cpp shows which.
- Reproduce: a patch with a voice microphone first and a guitar second: open the tuner and play. The needle does not move and the voice goes
  silent, with no hint why.
- Repair: an engine accessor for the tuned strip's id and a small mark at the top of that strip. About 12 lines.

## Outcome

All six were checked against the source and are true; F1 was also found in the guide. All six are repaired.

- **F1**: controls go back to their saved value on a new patch by default, or to what the concert says when the mapping has none. The choice
  that did nothing is gone. Whoever has changed any setting before keeps the old behaviour until it is changed under Settings > General.
- **F2**: "Record from" on the Recording page offers every pair of outputs.
- **F3**: "With the clock" in Play From. It starts at the clock's time since bar one, at the present tempo.
- **U1**: "Assign" and "Remove" above the table, and the Delete key on a row. A control with neither hardware nor mapping is still not listed.
- **U2**: "Count in" and "Metronome" among the transport buttons of Playback; they switch the program's own.
- **U3**: a tuning fork on the name of the strip that the tuner hears.

Also repaired, reported outside the file: a concert kept after a crash was deleted when "Later" was chosen and the program then closed
normally, and the next automatic save wrote over it. Each run now writes to a file of its own.

Still open: no sign on screen when feedback protection mutes; no setting for how often the concert is kept; the arpeggiator has no Clear or
Delete Last; layer properties cannot be copied.

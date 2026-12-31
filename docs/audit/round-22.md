# Audit round 22

Areas: sampler loading and missing files, plug-in window, Playback file and markers, saving and recovery, two instances, tuner, selector.
Found by reading code; nothing was built or run.

## Functions

### F1. Undo of "Load a file" leaves the file playing, but the concert no longer has it
- Reference: the Action menu of Playback has Remove File ("Use the Playback Action pop-up menu and File field",
  https://support.apple.com/guide/mainstage/playback-action-pop-menu-file-field-mstg35827cbb/mac).
- Ours: an empty file name is never applied to the running plug-in: the old audio stays loaded (src/live/live_engine.cpp:235-242). The
  document becomes empty through Undo of the first load, or through a preset or Paste settings that was made with no file
  (src/ui/plugin_window.cpp:303). The window then says "No file" while the song still plays. There is also no command to remove a file.
- Reproduce: add Playback, load a song, Undo. Play: it sounds. Save, close, open: silent, with no warning. The same with the sampler.
- Repair: when the file becomes empty, drop the instance in syncInst's caller so that a fresh one is made; add "Remove file" beside
  "Load a file...". About 8 lines.

### F2. An SFZ with missing samples loads without a word, and those keys are silent
- Reference: the guide does not mention it.
- Ours: a region whose sample cannot be read is left out (engine/dsp/src/sampler.cpp:32, :45) and loading succeeds while one region is
  left (:56). Only a failed load sets the flag behind the banner (src/live/live_engine.cpp:236-238). Names are taken as written, so a
  library made on Windows or macOS with other upper and lower case loses samples on Linux.
- Reproduce: rename one sample of a working SFZ and open the concert: some notes or velocities do nothing and no message says so.
- Repair: count the regions that were dropped and set the same flag (the instrument still plays); try the name without regard to case.
  About 15 lines.

### F3. A second copy of the program can be started on the same concert
- Reference: the guide does not mention it. On macOS the system keeps one copy of an app running.
- Ours: nothing stops a second process (src/main.cpp:7-22; desktop entry in packaging/linux, Exec=openstage %f). Opening a concert from the
  file manager while OpenStage runs starts another one: both answer the keyboard (doubled sound), and the last Save wins without a word.
  The second one also takes the first one's copy for a crash as left over and offers to bring it back or throw it away
  (src/ui/session.cpp:123-129, src/main.cpp:33).
- Reproduce: open a concert, change it, wait a minute, open the same concert from the file manager.
- Repair: a lock and a local socket in main: the second start hands its file to the first and ends. About 30 lines.

## Interface

### U1. An exact value cannot be typed in a plug-in window
- Reference: values can be entered in number fields ("Adjust plug-in parameters",
  https://support.apple.com/guide/mainstage/adjust-plug-in-parameters-mstg3402c933/mac).
- Ours: each parameter is a knob or fader over a plain label (src/ui/plugin_window.cpp, PluginWindow::paramWidget); double click resets
  (src/ui/look.cpp:188). Hitting "File Tempo" 93 on a 0 to 400 knob, which a backing track needs to follow the tempo, takes careful
  dragging, and it is not read from the file (src/live/playback.cpp:93, :263).
- Reproduce: open Playback and try to set File Tempo to exactly 93.
- Repair: a click on the value opens a number field. About 15 lines.

### U2. A click on a marker's name goes to the clicked point, not to the marker
- Reference: a click on a marker in the marker bar goes to that marker ("Use the Playback waveform display",
  https://support.apple.com/guide/mainstage/use-the-playback-waveform-display-mstg263b9c61/mac).
- Ours: the names are drawn under the waveform (src/ui/plugin_window.cpp:131) but every click only uses its x position (:135, :151), so a
  click on the middle of "Chorus" starts in the middle of the chorus.
- Reproduce: two markers, click the middle of the second name.
- Repair: a click in the row of names goes to the start of that marker. About 4 lines.

## Outcome

All five are true and repaired, with a test each.

- **F1**: when the document has no file any more, the plug-in is made anew without one, so what is heard is what is saved. "Remove file" stands
  beside "Load a file...".
- **F2**: names of samples are found whatever their upper and lower case, also when the concert is saved. The banner names instruments that play
  without some of their samples.
- **F3**: a second start hands its concert to the running copy and ends. If that one does not answer within four seconds, the user is asked.
  `--another` starts a second copy on purpose. Tried with two real processes on Linux only, also after a copy that was killed.
- **U1**: a click on a value, or Return on its knob, opens a number field. Escape leaves it.
- **U2**: a click on the name of a marker goes to its start.

Still open: Playback does not read the tempo of a file; a VST3 plug-in that crashes while the last concert loads can do so at every start; SFZ
#include and #define; opening a concert from the Finder does nothing on macOS; the lists above in rounds 18 to 21.

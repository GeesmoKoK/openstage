# Audit round 5: functions and interface against MainStage 5.0.1

Areas: audio device and settings, alias strips, Loopback, Playback, perform and full screen, startup, concert inspector, metronome,
recording, saving. Found by reading code; nothing was built and the findings were not reproduced in the running program. Guide pages are
version 5.0 of the official MainStage User Guide.

## Functions

### F1. A lost audio interface means silence, with no message and no way back by itself
- Reference: a setting says what happens when a device is plugged in while the program runs; the choices are an alert with buttons to
  use it (the default), using it at once, or nothing (https://support.apple.com/guide/mainstage/audio-settings-mstg3a9453e0/5.0/mac).
- Ours: the driver notices the loss and calls `audioDeviceStopped` (src/audio/rt_audio_driver.cpp:243-253), but `LiveEngine::Impl`
  (src/live/live_engine.cpp:180) does not override the empty default (engine/include/sonora/audio_driver.h:41). `poll` goes on rendering
  into a scratch buffer (live_engine.cpp:1323-1326), so meters, clock and patches look alive. Audio is opened only at start
  (src/main.cpp:31) and by Settings > Audio > Apply (src/ui/windows.cpp:148).
- Reproduce: play, pull the USB cable of the interface, plug it back: silence, nothing on screen. Only Apply brings the sound back.
- Repair: set a flag in `audioDeviceStopped`; `poll` reports it once; the window shows a warning that is also visible in full screen and
  tries `openAudio` every 2 s until the chosen device is back. About 25 lines. Check the same for a MIDI output: only inputs are closed
  when a port goes (src/ui/session.cpp:313), and the cached output (src/audio/rt_midi_driver.cpp) is probably not reopened.

### F2. A heavy instrument cannot be shared with another patch by a command
- Reference: copy a strip, pick another patch or set, then Paste as Alias; the alias plays the same instrument, so it is loaded once
  (https://support.apple.com/guide/mainstage/create-an-alias-of-a-channel-strip-mstgf9584718/5.0/mac).
- Ours: an alias is made only by "Share the instrument of the selected strip" in Add strips (src/ui/strips.cpp:315), which adds to the
  level being shown. Choosing another patch clears the strip selection (src/ui/session.cpp:178), so the box is greyed there. Paste makes
  a full second copy (strips.cpp:330). The only way is to make an alias in the first patch, copy it, paste it elsewhere and delete it.
- Reproduce: copy a sampler strip in patch A, go to patch B: only a plain paste, which loads the samples again.
- Repair: "Paste as alias" in the Edit menu: paste the clip with `aliasOf` set to the copied strip (or to what that one already shares)
  and an empty instrument. About 15 lines. Deleting the patch that holds the original should also be handled: today only deleting the
  strip does it (strips.cpp `removeSelected`).

### F3. A Loopback cannot act when its patch is chosen, and its loop cannot be kept
- Reference: the Action menu can clear, play, record, or clear and record when the patch is selected or when the clock starts, and can
  export the loop to a file and import one (https://support.apple.com/guide/mainstage/loopback-action-pop-up-menu-mstg554dac5a/5.0/mac).
- Ours: no parameter or menu for any of these (src/live/loopback.cpp:15-27); a new selection only drops pending group commands
  (loopback.cpp:52). No export, import or saved audio, so the loop is gone when the program closes. Playback has "Play On Select"
  (src/live/playback.cpp:92).
- Reproduce: record a loop, move to the next song and back: the old loop is still there and must be cleared by hand; quit: it is lost.
- Repair: an "On Select" parameter (nothing, clear, play, record, clear and record) read where a new selection is seen, about 15 lines;
  "Export loop" and "Import loop" in the plug-in window through `LoopbackApi`, about 40 lines.

## Interface

### U1. The screen can blank or lock in the middle of a performance
- Reference: a View setting keeps the screen saver off in Perform mode
  (https://support.apple.com/guide/mainstage/view-settings-mstgad6d1ffe/5.0/mac).
- Ours: nothing in src/ holds off the screen saver or display sleep; `setMode` (src/ui/main_window.cpp:152-160) only goes full screen.
  MIDI from a keyboard usually does not count as user activity, so the desktop sees an idle computer.
- Reproduce: set a short screen blank time, enter full screen, play only the MIDI keyboard and wait.
- Repair: while in either Perform mode, inhibit: `org.freedesktop.ScreenSaver.Inhibit` over D-Bus on Linux, `SetThreadExecutionState` on
  Windows, a power assertion on macOS; a tick box on the View page. About 30 lines.

### U2. Dropouts are counted but never shown
- Reference: a setting shows a message when the audio engine overloads
  (https://support.apple.com/guide/mainstage/audio-settings-mstg3a9453e0/5.0/mac).
- Ours: the driver counts them (src/audio/rt_audio_driver.cpp:182 and 216), but nothing reads `xrunCount`. The toolbar shows only the
  processor load, refreshed about twice a second (src/ui/main_window.cpp:136-140), which hides short peaks.
- Reproduce: choose a 32-sample buffer and load several instruments: the sound crackles and the program says nothing.
- Repair: in `refreshBar`, when the count grows, colour the load label as a warning and show the count; click to reset. About 10 lines.

### U3. The program cannot start straight into Perform
- Reference: the startup action can open the last concert in the mode it was closed in, or directly in Perform
  (https://support.apple.com/guide/mainstage/general-settings-mstgaa975f69/5.0/mac).
- Ours: three choices, none with a mode (src/ui/windows.cpp:129, src/main.cpp:34), and the window always starts in Edit
  (src/ui/main_window.cpp:58). Only the `--mode` command line option does it.
- Reproduce: choose "Open the last concert", leave in full screen, start again: Edit mode. After a crash on stage this costs extra steps.
- Repair: a fourth choice, "Open the last concert to perform", that calls `setMode(FullMode)` once it is open. About 8 lines.

## Outcome

All six were checked against the source and are true. All six are repaired.

- **F1**: a banner, also in full screen, says that there is no sound and why. The session tries to open the chosen device about every three
  seconds until it is back, without asking first. MIDI outputs that go away are closed, so that they open afresh. Tested with a stand-in
  device, never with a real interface being unplugged.
- **F2**: Edit > Paste as alias (Shift+Ctrl+V). When the strip or the patch with the original is deleted, the first strip that shares the
  instrument takes it over and the others follow it; before, deleting the original left them silent.
- **F3**: Loopback has On Select and On Clock Start: nothing, clear, play, record, clear and record. "Export loop" and "Import loop" are in
  its window; a loop lasts three minutes at most. The loop is not stored in the concert.
- **U1**: the screen stays on in both Perform modes, with a setting on the View page. The desktop call was accepted on Linux (GNOME); the
  Windows and macOS code is only compiled.
- **U2**: the processor display shows the number of dropouts for ten seconds after each one. A block that takes longer to compute than to
  play counts as well, since some audio systems do not report dropouts. The toolbar is hidden in full screen, and so is this.
- **U3**: Settings > General has "Open the last concert in full screen".

Also repaired from what was seen outside the six: nothing is saved by itself while performing (it is saved once on entering), and a
recording that cannot be created says so.

Still open: one latch mode in the arpeggiator, the metronome strip, a bypass box for layers, a warning for a missing Playback file, and the
points left open in rounds 3 and 4.

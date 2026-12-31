# Audit round 8: functions and interface against MainStage 5.0.1

Areas: MIDI clock and tempo, metronome, patch change, missing plug-ins and hardware, multiple keyboards, undo, shortcuts, slot menus.
Found by reading code; nothing was built and the findings were not reproduced in the running program. Guide pages are version 5.0 of the
official MainStage User Guide.

## Functions

### F1. Incoming MIDI clock cannot be ignored
- Reference: following an external clock is a choice of the concert; only with it selected does the incoming clock set the tempo
  (https://support.apple.com/guide/mainstage/tempo-changes-during-performance-mstg912b74c2/5.0/mac,
  https://support.apple.com/guide/mainstage/get-the-tempo-from-an-external-midi-clock-mstga6bb0cb5/5.0/mac).
- Ours: the engine always follows clock, start, continue and stop from any device (src/live/live_engine.cpp:772-787, `clockIn{true}` at
  line 195). `setMidiClockIn` exists (line 1369, src/live/live_engine.h:52) but nothing in src/ calls it, and no setting shows it. The
  only way out is to switch the whole device off (src/ui/windows.cpp:152-160), which loses its keys too.
- Reproduce: connect a keyboard or drum machine that sends clock, choose a patch with its own tempo: the tempo goes back to the
  device's at once, and its Stop button stops the backing track.
- Repair: a tick box "Follow MIDI clock" on the MIDI page of Settings, stored, and passed to `setMidiClockIn` in
  `Session::loadSettings`. About 6 lines.

### F2. Starting the metronome does not start the clock, so the bar begins anywhere (open since round 7)
- Reference: starting the metronome also starts the clock when it is not running
  (https://support.apple.com/guide/mainstage/control-the-metronome-mstga52a0b66/5.0/mac).
- Ours: the button only flips `metroOn` (src/live/live_engine.cpp:576). The beat position runs on while the transport stands
  (line 1015), and the click takes bar and beat from it (lines 866-874).
- Reproduce: stop the transport, switch the metronome on to count the band in: the first click may be beat 3, and the accent comes
  when it comes.
- Repair: in `rtAction`, when the metronome goes on and the transport stands, also set `cmd = 1`. One or two lines and a `live_test`
  check.

### F3. A deferred patch change waits for the sustain pedal
- Reference: a deferred change happens once the last note of the old patch is released or sustained. Clicks on the patch selector and
  the arrow keys are not deferred (https://support.apple.com/guide/mainstage/defer-patch-changes-mstge338fd69/5.0/mac).
- Ours: the wait counts notes held by the pedal too, `st.nHeld + st.pedalNotes` (src/live/live_engine.cpp:976, read at lines 483 and
  1414). Every way of choosing a patch is deferred, also from the list and the arrows (line 483).
- Reproduce: tick "Start only after the held notes end" on the next patch, hold the pedal, play a chord, let go of the keys, send the
  program change: nothing changes until the pedal comes up. With legato pedalling the new sound never arrives in time.
- Repair: count only `st.nHeld` in the sum of line 976; the old strips already ring on under the pedal as tails. 1 line and a
  `live_test` check. Letting clicks and arrows through at once is a second, smaller point (a flag on `selectPatch`, about 6 lines).

## Interface

### U1. A VST3 plug-in that is missing looks healthy and is silent (open since round 7)
- Reference: the guide in build/ref has no page on this; no address is claimed. A slot that cannot play must not look like one that does,
  as ours already does for foreign plug-ins (src/ui/strips.cpp:57-59).
- Ours: the factory makes a `Vst3Processor` for any id (src/audio/vst3_processor.cpp:13-14); when the plug-in is not installed or does
  not load it only fills `error_` (lines 32-35) and passes audio (line 48). Nothing outside that class reads `error()`. The slot is
  drawn green with its name, and no warning is listed on opening.
- Reproduce: open a concert with a VST3 instrument on a computer without that plug-in: the patch is silent, the strip looks normal.
- Repair: a `LiveEngine::slotError(strip, slot)` that returns `error()`; `SlotButton::paintEvent` uses the foreign look and a tool tip
  with the text; the banner names the plug-ins missing in the concert. About 20 lines.

### U2. No sign that no keyboard is connected
- Reference: a MIDI setting shows a warning when no MIDI device is connected
  (https://support.apple.com/guide/mainstage/midi-settings-mstg62695207/5.0/mac).
- Ours: only the settings list says so (src/ui/windows.cpp:154). The warning banner covers lost audio and failed recording only
  (src/ui/main_window.cpp:151-152). A strip or control tied to one device by name (src/ui/inspector.cpp:162) just stays dead.
- Reproduce: open a concert, or go full screen, with the keyboard's cable out: nothing says why the keys do nothing.
- Repair: one more case in the banner of `refreshBar`: no MIDI input at all, or a device named by the current layout or strips that is
  not in `midiInputs()`; not when headless. About 10 lines.

## Outcome

All five were checked against the source, F1 to F3 also against the guide. They are true and repaired.

- **F1**: Settings > MIDI has "Follow MIDI clock, start and stop from devices", on by default. It belongs to the computer, not the concert.
- **F2**: switching the metronome on while the transport stands starts the transport from bar one. With Count-in on, the count comes first.
- **F3**: a deferred change waits for held keys only, not for the pedal. A patch chosen by hand, in the list or with the arrows, comes at
  once; program changes and mapped buttons are still deferred.
- **U1**: a slot whose VST3 plug-in is not installed or did not load has the look of a foreign one, and its tool tip says why.
- **U2**: the banner says for 15 seconds what the live patch lacks: plug-ins, a device it names, or any MIDI device at all when it has
  instruments. Settings > MIDI can switch the part about devices off, as in MainStage.

Still open: strips sent to outputs beyond the number set in Settings are dropped without a word; repeating the program change of the present
patch does not reload it; Ctrl+W; and the points left open in round 6.

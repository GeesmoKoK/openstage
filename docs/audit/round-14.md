# Audit round 14: functions and interface against MainStage 5.0.1

Areas: Loopback controls, controller transforms, mapping inspector and graphs, patch list, strip menus, metronome, sound library, external
strips. Found by reading code; nothing was built and the findings were not reproduced in the running program. Guide pages are version 5.0 of
the official MainStage User Guide.

## Functions

### F1. Stopping a loop waits for the next bar and then takes the whole Fade Out time
- Reference: Play/Stop stops at once while Loopback plays or records, without waiting for the snap value. Fade Out is a button of its own
  (https://support.apple.com/guide/mainstage/loopback-transport-and-function-controls-mstgccdf559b/5.0/mac).
- Ours: with Sync on (the default, src/live/loopback.cpp:25) and the transport running, every command waits for the bar line, stop included
  (loopback.cpp:89-90, 150). The stop then fades over the "Fade Out" time, up to 20 s (loopback.cpp:92, 124; range at line 26).
- Reproduce: start the clock, record a loop, set Fade Out to 10 s, then switch Play off: the loop goes on to the bar line and fades for 10 s.
- Repair: do not quantize `pStop` when a loop exists (`due = 0`), and let `stopping_` use the short ramp (`up`); only Fade keeps the long one.
  About 3 lines. The check at tests/fx_test.cpp:141 still holds.

### F2. A loop that was stopped cannot come back in time with what kept running
- Reference: Play From can be Relative Position: after stop and start the loop sounds as if it had never stopped, so loops can be muted and
  unmuted while they stay together (https://support.apple.com/guide/mainstage/loopback-sync-snap-play-parameters-mstge16229b7/5.0/mac).
- Ours: Play From is the start or where it stopped (src/live/loopback.cpp:28, src/ui/plugin_window.cpp:49). Both lose the place. Playback
  has "With the clock", Loopback does not.
- Reproduce: record a two bar loop against the metronome, stop it, start it one bar later: it starts at its beginning or where it stopped,
  one bar out of step.
- Repair: a third value that keeps a position counter running while stopped (advance it by the block length, modulo the loop length) and
  starts from it. About 12 lines.

### F3. An external instrument gets no system exclusive data and no MIDI file (open since round 13)
- Reference: an external strip can let system exclusive data through to the instrument, and can send a standard MIDI file, again at each
  patch change (https://support.apple.com/guide/mainstage/use-external-midi-instruments-mstg52ccce25/5.0/mac).
- Ours: every message from F0 up is used for the clock and the monitor and goes no further (src/live/live_engine.cpp:805). A strip can only
  send program and bank (live_engine.cpp:321). Nothing in src/ reads a .mid file.
- Reproduce: play a controller that sends a system exclusive message into a patch with an external strip: nothing reaches its MIDI output.
- Repair: pass whole system exclusive messages from the driver to the chosen port of external strips (they do not fit the three-byte events,
  about 40 lines); a MIDI file per strip, sent on patch change, about 80 lines.

## Interface

### U1. The Loopback window has no Count in and no Metronome button
- Reference: both are among Loopback's transport and function buttons
  (https://support.apple.com/guide/mainstage/loopback-transport-and-function-controls-mstgccdf559b/5.0/mac).
- Ours: the two buttons are added for Playback only (src/ui/plugin_window.cpp:256).
- Reproduce: open a Loopback to record a first take: the metronome has to be found in the main toolbar, and count-in in the Playback window.
- Repair: test `player` instead of `id_ == "osg.playback"` on that line. 1 line.

### U2. The Loopback display counts no bars
- Reference: the ruler over the waveform shows bars and beats
  (https://support.apple.com/guide/mainstage/loopback-waveform-display-mstg8be009d0/5.0/mac).
- Ours: a bar length is set only for a file (src/ui/plugin_window.cpp:126), so a loop gets a ruler in minutes and seconds and no "Bar x of
  y", although its length is chosen in bars (src/live/loopback.cpp:22).
- Reproduce: record a four bar loop with the clock running and open the window: there is no way to see which bar is playing.
- Repair: give `LoopbackApi` the bar length in seconds (0 with Sync off) from the tempo that loopback.cpp:88 already reads, and use it there.
  About 6 lines.

## Outcome

All five were checked against the source and are true; F3 was also found in the guide. All five are repaired.

- **F1**: Play stops a loop at once, with a ramp of a few milliseconds; only Fade takes the time of Fade Out. While the first take is being
  recorded with Sync on, stopping still waits for the bar, since a loop cut elsewhere would never be in time.
- **F2**: "As if never stopped" in Play From. The place also moves on while another patch is played.
- **F3**: "Pass system exclusive data" and "Send MIDI file" on the MIDI output page of an external strip. The first is read from and written
  to the key of the reference (`Channel_filterSysEx`), and is off by default, as there. Files of type 0 and 1 are sent at their own tempo, one
  after the other. The file of a patch is sent each time the patch is chosen; that of a set or of the concert only when it is entered. The
  file's name is kept in OpenStage's part of the concert: the key of the reference is not known. Not tried with a real instrument.
- **U1**: "Count in" and "Metronome" in the Loopback window too.
- **U2**: bars in the ruler and "Bar x of y" for a loop while Sync is on.

Still open: Loopback has no snap to the beat or to the loop; no sign on screen when feedback protection mutes; the arpeggiator has no Clear or
Delete Last; layer properties cannot be copied.

After a security review: a MIDI file that the user did not choose on this computer is held back until the user agrees, since a concert from
somebody else could change what an instrument has stored. Files are known by their content. At most 16 MB wait to be sent.
The answer holds only for the files that were shown, by their content.

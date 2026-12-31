# Audit round 6: functions and interface against MainStage 5.0.1

Areas: arpeggiator, Play Surface, actions and mapping modes, layer editor, inspectors, program numbers, Playback leftovers, external
instruments, project assets. Found by reading code; nothing was built and the findings were not reproduced in the running program. Guide
pages are version 5.0 of the official MainStage User Guide.

## Functions

### F1. The arpeggio goes on after Latch is switched off
- Reference: Latch is what lets an arpeggio run with no key held
  (https://support.apple.com/guide/mainstage/arpeggiator-control-parameters-lgce2a327604/5.0/mac), so without it no key means no arpeggio.
- Ours: released keys are only removed by `Arp::drop` (src/live/midi_fx.cpp:310), which is called on a key release or a pedal message
  (line 288). Turning Latch off calls nothing, and `steps` (line 316) keeps playing what is stored.
- Reproduce: Latch on, play a chord, let go, switch Latch off (window or mapped button): it keeps playing until another key is played
  and released, or panic.
- Repair: call `drop()` once per block in `Arp::run` before the events (it does nothing while Latch or the pedal holds), and a check in
  tests/fx_test.cpp. About 3 lines.

### F2. A button cannot step a value up or down
- Reference: a mapping has a Range Mode; besides the standard one, Increase Value and Decrease Value make each press move one step
  (https://support.apple.com/guide/mainstage/screen-controls-display-pdf-document-pages-lgcpa2b06f4d/5.0/mac).
- Ours: a mapping has a range and a graph only (src/model/concert.h:78-92), and `apply` sets the value the control is at
  (src/live/live_engine.cpp:563). Assignment modes (concert.h:104) have positions, relative encoders and on/off, nothing that steps from
  a button. Only patches, sets, octaves and PDF pages have their own step actions.
- Reproduce: with two footswitches, try to raise and lower the tempo, a transposition or an organ speed in steps: each switch can only
  set a fixed value.
- Repair: a `step` field in `Mapping` (none, up, down), kept in OpenStage's part of the file, a combo in the mapping form, and in
  `apply`, on a press, the present value plus or minus one step, held inside the range. About 35 lines.

### F3. A control cannot change the program of an external instrument (open since round 4)
- Reference: a knob or button is mapped to Program Change of an external instrument strip, to switch its sounds during a patch
  (https://support.apple.com/guide/mainstage/use-external-midi-instruments-mstg52ccce25/5.0/mac).
- Ours: a strip offers Controller 0-127 only (src/ui/mapping.cpp:40; `StripParam`, src/model/concert.h:76). A program is sent when the
  patch is chosen, so a second sound of a pedal or synth needs a second patch.
- Reproduce: add an external strip for a multi-effects pedal and look for a way to change its preset from a footswitch mid-song.
- Repair: a `StripParam::Program` listed next to the controllers, sent as 0xC0 (with the strip's bank) when the value changes.
  About 20 lines.

## Interface

### U1. The audio input and output of an external instrument cannot be chosen
- Reference: an external instrument strip has its MIDI output and also the audio input the instrument comes back on, and an output
  (https://support.apple.com/guide/mainstage/use-external-midi-instruments-mstg52ccce25/5.0/mac).
- Ours: the engine takes the strip's `input` (src/live/live_engine.cpp:854), but no widget sets it: the inspector shows Input only for
  audio and aux strips (src/ui/inspector.cpp:146) and leaves Output out for external ones (line 147); the strip's input slot lists MIDI
  ports (src/ui/strips.cpp:225) and its output slot is left out (line 245). A new external strip stays on inputs 1-2 and outputs 1-2.
- Reproduce: connect a synth to inputs 3-4 and add an external strip: it cannot be heard, and whatever is on inputs 1-2 (a microphone)
  comes through instead.
- Repair: show Input channel, Stereo input, Output and Stereo output for external strips in the inspector, the audio inputs in the
  input menu, and the output slot. About 10 lines.

### U2. Two patches can have the same program number with no sign of it
- Reference: the inspector writes "Duplicate" in red beside a program number that another patch already uses
  (https://support.apple.com/guide/mainstage/set-program-change-and-bank-numbers-mstg0d2360b6/5.0/mac).
- Ours: no check in the list (src/ui/patch_list.cpp:63) or the inspector (src/ui/inspector.cpp:67). Duplicate and paste copy the number
  (patch_list.cpp:147, src/model/concert.cpp:32), and the footswitch keeps choosing the first patch that has it.
- Reproduce: number the patches, duplicate "Verse", turn the copy into "Chorus", send its program number: "Verse" is chosen.
- Repair: give copies no number (as Combine already does) and draw a number used twice in the warning colour, with the word in the
  inspector. About 12 lines.

### U3. A playing file shows no bars, and no time at all on the stage
- Reference: the ruler over the waveform counts time, or bars and beats when Sync is on, as do the position and length fields
  (https://support.apple.com/guide/mainstage/use-the-playback-waveform-display-mstg263b9c61/5.0/mac,
  https://support.apple.com/guide/mainstage/playback-information-display-mstgd6d4c543/5.0/mac).
- Ours: the ruler is 32 unlabelled ticks (src/ui/controls.cpp:204); the plug-in window writes minutes and seconds only
  (src/ui/plugin_window.cpp:131 and 147). In full screen nothing says where the backing track is, except the playhead line.
- Reproduce: play a synced file and try to tell which bar it is in, or how long is left, from the Waveform control.
- Repair: give `ControlView` the length in seconds and the bar length (0 when not synced) and label the ruler with bars or m:ss, plus
  the time left at its right end. About 25 lines.

## Outcome

All six were checked against the source and are true. All six are repaired.

- **F1**: the arpeggio ends as soon as Latch goes off with no key held.
- **F2**: "Each press" in the mapping form: sets the value, one step up, one step down, or one step up and then from the start, with the
  size of a step. It works for strips, plug-in parameters, tempo and tuning, and stays inside the range. It is kept in OpenStage's part of
  the file, so MainStage would see an ordinary mapping.
- **F3**: Program is listed with the external strips. The range is written in program numbers, the bank of the strip is sent first, and with
  "Each press" a footswitch walks through the sounds. A program that is edited in the inspector is now sent at once too. How MainStage
  stores such a mapping is not known, so it is not read from or written to its part of the file.
- **U1**: external strips have input channel (or none), stereo input and output in the inspector, "Comes back on" in the menu of the port
  slot, and an output slot.
- **U2**: a number used twice is drawn in the warning colour, and the inspector says by which patch. A copy takes no number that is in use.
- **U3**: the ruler counts bars when Sync is on, else minutes and seconds, and shows the time left at its right end, on the stage too. The
  plug-in window also says which bar is playing.

Still open: Play Surface, one latch mode and no ties, chord steps or keyboard split in the arpeggiator, a MIDI file on patch change, a
bypass box for layers, copying layer ranges, arrow keys between strips, and multi-output instruments.

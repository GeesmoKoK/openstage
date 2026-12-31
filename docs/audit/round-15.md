# Audit round 15: functions and interface against MainStage 5.0.1

Areas: saving and reopening with files, sound library and presets, plug-in window, patch list, inspectors, mapping panel, undo, concert
settings, metronome, hosted plug-in editing. Found by reading code; nothing was built and the findings were not reproduced in the running
program. Guide pages are version 5.0 of the official MainStage User Guide.

## Functions

### F1. Changes made in a plug-in's own window do not mark the concert as changed, and can be lost without a question
- Reference: saving the concert keeps the settings of what it uses; the ordinary rule is that unsaved work is asked about
  (https://support.apple.com/guide/mainstage/save-concerts-mstg61cfce7f/5.0/mac).
- Ours: the hosted plug-in notes an edit in its own window (src/plughost/vst3_plugin.cpp:176) and passes it on through `takeEdited`
  (src/audio/vst3_processor.cpp:101), which nothing calls. A concert counts as changed only through undo steps or mapped controls
  (src/ui/session.h:37, src/ui/session.cpp:47). So closing does not ask (src/ui/main_window.cpp:279) and the timed recovery copy is not
  written (session.cpp `autosave`, which returns when not changed).
- Reproduce: open a saved concert, change a sound in a VST3 plug-in's own window, close the program: no question, and the change is gone.
- Repair: on the tick, ask every hosted processor `takeEdited()` and set `moved_`; needs a small call on the engine. About 8 lines.

### F2. A sampler with an SFZ instrument is silent after the concert is saved and opened again
- Reference: a concert can be saved together with what its plug-ins use, samples included, so that it can be copied or moved
  (https://support.apple.com/guide/mainstage/save-concerts-mstg61cfce7f/5.0/mac).
- Ours: saving copies only the named file into the concert's `media` folder and points the slot at the copy
  (src/format/concert_file.cpp:441-451). An SFZ file finds its samples beside itself (engine/dsp/src/sampler.cpp:31, 42), and they are not
  copied. Regions whose sample is missing are dropped and a file with no region left does not load (sampler.cpp:44, 55). Patch export uses
  the same code (concert_file.cpp:580).
- Reproduce: load an .sfz with its samples in a folder into the sampler, save the concert, open it again: nothing sounds and nothing says
  why. The concert now names `media/<name>.sfz`, so the way back to the original is gone too.
- Repair: when the file is an .sfz, also copy the files its `sample=` lines name, keeping their relative places under `media/<name>/`. About
  30 lines and a test.

### F3. A backing track that goes away is dropped from the concert, together with the copy the concert had made
- Reference: the files a concert uses can be saved with it, so that it stands on its own
  (https://support.apple.com/guide/mainstage/save-concerts-mstg61cfce7f/5.0/mac). The local pages do not say how a missing file is reported.
- Ours: saving copies a file into the concert but the open document keeps the outside path (src/ui/session.cpp:83-95,
  src/format/concert_file.cpp:444-451). The next save leaves the old `media` folder behind (concert_file.cpp:557); if the outside file is
  gone by then, only its full path is written (concert_file.cpp:444). On reading, such a path counts as outside the concert and is cleared
  (concert_file.cpp:431-433), so the following save forgets the name too. This holds for Playback and sampler files, pictures and the MIDI
  file of a strip (concert_file.cpp:407-413). No warning names a missing file (src/ui/session.cpp `missing`, from line 418).
- Reproduce: load a song from a USB stick into Playback, save, pull the stick, save again, reopen: the slot says "No file".
- Repair: after a save, point the open document at the copies inside the concert; name missing files in the warning about plug-ins and
  devices; on reading, keep (do not clear) an audio, MIDI or picture path so that it works when the drive is back. About 25 lines and a
  test.

## Interface

### U1. Layer properties cannot be copied from one strip to another (open since round 11)
- Reference: the strip inspector copies and pastes key range, floating range and velocity range
  (https://support.apple.com/guide/mainstage/copy-and-paste-layer-properties-mstg07c67561/5.0/mac).
- Ours: the Layer page only has the fields (src/ui/inspector.cpp:180-186); the strip menu copies whole strips (src/ui/strips.cpp:169).
- Reproduce: set a split on one strip and try to give a second strip the same range: each value has to be typed again.
- Repair: "Copy layer" and "Paste layer" on the Layer page for `keyLow`, `keyHigh`, `floatLow`, `floatHigh`, `velLow`, `velHigh`. About 12
  lines.

### U2. A plug-in's settings cannot be copied to another plug-in, and a saved preset cannot be deleted
- Reference: the settings menu of a plug-in window has Copy, Paste and Delete besides Save and Reset
  (https://support.apple.com/guide/mainstage/use-plug-in-settings-mstg2f4f584d/5.0/mac).
- Ours: the menu has Save preset, Default settings and, for VST3, Import (src/ui/plugin_window.cpp:195-197).
- Reproduce: shape an equaliser and try to give a second one the same values: save a preset, which then stays in the list for good.
- Repair: copy and paste of the slot's parameters, state and file between windows of the same plug-in, and Delete preset. About 20 lines.

### U3. The arpeggiator has no Clear and no Delete Last (open since round 11)
- Reference: both are buttons: Clear empties the latched notes without leaving Latch, Delete Last takes back the last one
  (https://support.apple.com/guide/mainstage/arpeggiator-control-parameters-lgce2a327604/5.0/mac).
- Ours: there is Latch and Latch Mode, no button for either (src/live/midi_fx.cpp:267-270).
- Reproduce: latch a chord in Add mode and play one wrong note: only switching Latch off removes it, and the whole chord goes with it.
- Repair: two press-only parameters on the arpeggiator. About 10 lines.

## Outcome

All six were checked against the source and are true. All six are repaired; F2 and F3 have tests that save, remove the originals and reopen.

- **F1**: an edit in a plug-in's own window marks the concert as changed, so closing asks and the copy for a crash is written. Tested with a
  stand-in; not with a commercial plug-in.
- **F2**: an SFZ instrument is copied with its samples, in their places. Samples of an SFZ that already lies in a concert are only taken from
  that concert, so that somebody else's concert cannot collect files. A large library makes the save slow the first time.
- **F3**: a file that has gone away is taken from the concert's own last copy, and a file that has not changed is not copied again. A file
  that goes away before the first save is still lost, with a warning on opening.
- **U1**: "Copy layer" and "Paste layer" on the Layer page.
- **U2**: Copy settings, Paste settings and Delete preset in the preset menu of a plug-in window.
- **U3**: Clear and Delete Last in the arpeggiator.

Also repaired: the copy kept for a crash no longer copies all audio each minute; it names the files where they are.

Still open: Loopback has no snap to the beat or to the loop; no sign on screen when feedback protection mutes; the "Polyphonic click" option of
the reference's metronome was not compared.

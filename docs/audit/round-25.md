# Audit round 25

Areas: hosted VST3 plug-ins, their windows and presets, diffs of rounds 15 and 24, recording, metronome, clock, tap, tuner, closing.
Found by reading code; nothing was built or run.

## Functions

### F1. A change that a VST3 plug-in reports without moving a parameter is lost on closing, without a question
- Reference: the pages at hand do not say when a concert counts as changed; a sound chosen in a plug-in must not be lost silently.
- Ours: the host marks an edit only on `performEdit` (src/plughost/vst3_plugin.cpp:170-178). `restartComponent` only stores its flags
  (src/plughost/vst3_plugin.cpp:180), and `serviceRestart`, which would apply them (src/audio/vst3_processor.cpp:108-115), is never called.
  The handler has no `IComponentHandler2` (src/plughost/vst3_plugin.cpp:127, 181-187), so `setDirty` cannot arrive either. These are the
  two ways a plug-in tells that it loaded a file or a preset of its own. `dirty()` (src/ui/session.h:37) stays false: closing asks nothing
  (src/ui/main_window.cpp:294-295) and no copy for a crash is written (src/ui/session.cpp:117-118).
- Also from the same cause: the cached values stay those of the old preset (src/plughost/vst3_plugin.cpp:370-378), so a mapped value that
  equals the old one is not sent at a patch change; a changed latency or controller assignment is never applied.
- Reproduce: in a saved concert, load a sample or a preset in the window of a plug-in that reports it this way; close the program.
- Repair: add `IComponentHandler2::setDirty`; let `takeEdited` call `serviceRestart` and count `kParamValuesChanged` as an edit; clear both
  marks after a state is loaded by the host, so that opening a concert does not mark it. About 25 lines.

### F2. A crash or a power cut during recording leaves a file that says it is empty
- Reference: recording takes the whole output of a concert into a file ("Record the audio output of a concert",
  https://support.apple.com/guide/mainstage/record-the-audio-output-of-a-concert-mstg1e3d46bd/mac); the guide does not mention crashes.
- Ours: the writer puts the lengths into the WAV header only when it is closed (engine/media/audio_file.cpp:322-325, `drwav_uninit`), and the
  recording thread writes samples without ever refreshing them (src/live/live_engine.cpp:1185-1195). Plug-ins run inside the program.
- Reproduce: record, then kill the process: the file holds the audio, but its header gives a data length of zero.
- Repair: every few seconds the writer thread writes the present RIFF and data lengths and flushes; a `checkpoint()` in `WavWriter`.
  About 20 lines.

### F3. An imported .vstpreset is not put into the concert until it is saved
- Reference: choosing a setting changes the plug-in's sound, and it can be saved with it ("Use plug-in settings",
  https://support.apple.com/guide/mainstage/use-plug-in-settings-mstg2f4f584d/mac).
- Ours: `openPresetFile` loads the file into the running plug-in, clears `params` and sets the name, but leaves the slot's `state`
  (src/ui/plugin_window.cpp:326). The engine sees no new state (src/live/live_engine.cpp:231-235). So Undo does not take the preset back,
  a repeated program change loads the old sound over it (src/live/live_engine.cpp:1143-1150), and mapped parameters return at a patch
  change to their values from before the import.
- Reproduce: map a fader to a VST3 parameter, import a preset, change patch and back: that parameter has the value of the old sound.
- Repair: inside the edit put the file's bytes into `y->state` (`setState` already reads this format); the engine then loads it and forgets
  the old values. About 2 lines.

## Interface

### U1. "Save preset" with a name that exists replaces that preset without a question
- Reference: the guide tells saving over the present setting apart from saving under a new name ("Use plug-in settings",
  https://support.apple.com/guide/mainstage/use-plug-in-settings-mstg2f4f584d/mac). It does not describe the dialog.
- Ours: one command, an empty name field (src/ui/plugin_window.cpp:212), and `savePreset` overwrites whatever has that name
  (src/ui/plugin_window.cpp:308-313). There is no copy to go back to, and no Undo.
- Reproduce: save the preset "Lead", change the sound, save again typing "Lead" by mistake: the first one is gone.
- Repair: ask before replacing an existing file. About 6 lines.

## Outcome

All four are true and repaired, with a test each. The tests now use a real VST3 plug-in, the small one that is built for them.

- **F1**: what a plug-in announces is done within a tick: new values, another latency, other controller assignments. New values and `setDirty`
  count as a change of the concert, except in the two seconds after it was given its state, since many report just that.
- **F2**: about every two seconds the header of the recording is brought up to date. A file whose program was killed keeps all but the end.
- **F3**: an imported preset is part of the step: Undo takes it back and mapped parameters return to it.
- **U1**: saving over a preset asks first, whatever the upper and lower case.

Repaired as well, found on the way:

- Undo of a VST3 parameter that was turned in our window went to the maker's default instead of the value before.
- That parameter was then kept apart from the plug-in's own state and came back over what was set later in the plug-in's own window.
- "Default settings" of a VST3 plug-in could not be undone.
- MIDI clock from two devices was mixed and gave a wrong tempo. One leads until it is silent for a second.

Still open: recordings are WAV only and end at 4 GB; no user default for a plug-in.

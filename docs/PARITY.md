# What works, what was not tried, what is missing

Reference: the functions of MainStage 5.0.1. The look, icons, sounds, templates and texts of OpenStage are its own and are not compared.

## Tested automatically (offline, without a sound card)
- Concert files: seven real concerts open, all their mappings resolve, and saving without changes leaves every data file identical.
  Edits, patch and layout export and import, damaged files.
- Sound: levels, pan, sends, solo, key ranges and floating splits, patch changes with held notes, deferred changes, program changes,
  screen controls and learn, clock, tuning, recording, tuner, alias strips.
- Playback, Loopback, arpeggiator, chord trigger, transposer, velocity, note repeat, randomiser, modifier, script.

- Interface, with a real window drawn off screen: patch list, playing on the stage, layout and learn, strips, inspectors, files, undo,
  crash recovery, a window for every built-in processor.

- Audit rounds: `docs/audit`. Rounds 1 to 21 are closed; the comparison is not finished.

## Not tried
- A real sound card or MIDI device, and VST3 plug-ins inside the live engine.
- The sound of the real concerts, and opening in MainStage a file written by OpenStage.
- Windows and macOS by hand; a visible desktop; plug-in editors; plug-in presets; loading files into the sampler and Playback from
  the interface; learning a mapping by touch; the curve editor; drag and drop by hand; import and export of shortcuts.

## Missing or partial
- Apple's instruments, effects and sound library do not run here: their data is kept in the file and a substitute of ours is offered.
  Concerts that use them do not sound the same.
- From concert files: ranges in a plug-in's own units (read as the full range), three action numbers, looper and preset-name mappings,
  tunings other than equal, icons, folder colours. They are kept, with a warning.
- Only stored in OpenStage's own part of the file: mappings to pan, mute and solo, most actions, layouts per set.
- Ableton Link; instruments with several outputs; multitimbral input; markers of AIFF files.
- Latency compensation through auxes; scale tuning for VST3, external and SF2 instruments.
- No graph for the note curve of a strip. Conversion warnings are a tab of the concert inspector, not a list of their own.
- Output strips without a hardware output.

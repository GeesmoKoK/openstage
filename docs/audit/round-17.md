# Audit round 17

Areas: aliases in export and copy, undo, patch loading, strips of the levels above, feedback protection, selecting by typing.
Found by reading code; nothing was built or run.

## Functions

### F1. A patch with an alias is exported, saved as a sound or copied to another concert without its instrument
- Reference: an alias plays the instrument of another strip and is meant for sharing big samplers between patches ("Create an alias of a
  channel strip in MainStage", https://support.apple.com/guide/mainstage/create-an-alias-of-a-channel-strip-mstgf9584718/mac).
  The guide was not found to say what an export of such a patch holds.
- Ours: the alias strip has no instrument of its own, only the uid of the owner (src/ui/strips.cpp:358). Export, the clipboard and "Save as
  a sound" copy just the node or strip (src/ui/patch_list.cpp:152, 193; src/ui/library.cpp:235). In a concert without the owner the engine
  finds nothing (src/live/live_engine.cpp:295): the strip is silent and no warning is shown.
- Reproduce: in patch A make an instrument strip, copy it, Paste as alias in patch B. Export B, open a new concert, import: B is silent.
- Repair: when a node or strip leaves the concert and the owner does not go with it, give the copy the owner's instrument and clear
  `aliasOf`. One helper used by export, copy and save as a sound (paste must still share inside the same concert). About 20 lines.

### F2. Undo of an unrelated edit throws levels, mutes and sends back after a save or autosave
- Reference: Undo takes back the last command; the guide does not say that it moves faders that hardware has set.
- Ours: saving and the autosave each minute write what mapped controls changed into the concert, outside the undo steps
  (src/ui/session.cpp:87, 118; src/live/live_engine.cpp:1334). Older undo copies keep the old values. Undo swaps such a copy in
  (src/ui/session.cpp:167), the value now differs, and the engine applies it (src/live/live_engine.cpp:252). The same holds for mute,
  pan, sends and parameters of built-in processors. Entering Perform also autosaves, and Undo works there.
- Reproduce: map a hardware fader to a strip. Rename a patch. Pull the fader down. Save. Press Undo: the rename goes and the strip jumps
  back to its old level, possibly very loud, or silent if it was the other way round.
- Repair: after `keepValues`, carry each changed value into the undo and redo copies that held the old one, as `newState` already does for
  plug-in sounds. About 30 lines.

### F3. A patch further away is loaded only when it is chosen
- Reference: the guide pages read do not say when patches load; they give the number of patches as limited by memory only ("Add and rename
  patches in MainStage", https://support.apple.com/guide/mainstage/add-and-rename-patches-mstg9da503fa/mac).
- Ours: only the present patch and, ahead of time, the next two and the one before are loaded (src/live/live_engine.cpp:480-483). Any other
  patch creates its plug-ins and reads its samples at the moment of the change, on the thread of the window (src/live/live_engine.cpp:262
  onwards). Until then the old patch goes on playing, the window stands still and program changes wait.
- Reproduce: a concert with a large SFZ or SF2 in the tenth patch. Open it, press that patch or send its program number: a long wait.
- Repair: after the neighbours, queue every other strip of the concert too, nearest first; one strip per poll as now. Loading is still on
  the window's thread, so do it before going on stage (or show progress). About 10 lines; more to load off that thread.

## Interface

### U1. With Signal flow on, the Master and other strips of the set or concert can be dragged into a patch
- Reference: only audio, instrument and external strips can be moved; the Metronome and signal flow strips cannot ("Reorganize channel
  strips in MainStage", https://support.apple.com/guide/mainstage/reorganize-channel-strips-lgcp29d55fb6/mac).
- Ours: every strip has a draggable name (src/ui/strips.cpp:270) and `moveStrip` takes it to the level of the target whatever its type or
  level (src/ui/strips.cpp:362). A concert piano dropped on a patch strip now belongs to that patch and is silent in all others.
- Reproduce: give the concert a pad strip, select a patch, show Signal flow, drag the pad onto a patch strip, choose another patch.
- Repair: return from `moveStrip` when the two strips have different owners, or for types after Instrument. About 3 lines.

### U2. Nothing on screen says that feedback protection has muted a strip (open since round 12)
- Reference: feedback protection is a setting of audio and external strips ("Add a channel strip in MainStage",
  https://support.apple.com/guide/mainstage/add-a-channel-strip-mstg0b05d146/mac). The page on its alert is not in the local guide.
- Ours: the engine closes the strip and `feedbackMuted` is read only by a test (src/live/live_engine.cpp:1385; tests/live_test.cpp:381).
  The singer or player is silent, the fader and Mute look normal.
- Reproduce: an audio strip with a loud steady tone at its input: the sound stops, nothing changes on screen.
- Repair: show it in the warning banner of the main window (with the strip's name) and on the strip; also in full screen. About 15 lines.

### U3. Selecting by typing plays every patch that matches on the way
- Reference: the patch is selected once enough letters identify it ("Select patches in MainStage by typing",
  https://support.apple.com/guide/mainstage/select-patches-by-typing-mstge22ada72/mac).
- Ours: each letter selects the first name that starts with what was typed so far (src/ui/patch_list.cpp:137-142), and selecting a patch
  plays it (src/ui/session.cpp:199), with its program changes and MIDI files. Digits do the same: 12 passes through 1.
- Reproduce: patches "Strings", "Strat clean"; on stage press F, then "stra": "Strings" sounds first, for "s", "st" and "str".
- Repair: select by letters only when one name matches, or on Enter; for digits wait until no longer number is possible. About 8 lines.

## Outcome

All six are true and repaired. The test for F2 fails without the repair.

- **F1**: a patch or strip that leaves its concert takes the shared instrument along, by export, as a sound or by the clipboard; several aliases
  of the same instrument go on sharing it. Inside the concert a paste still shares.
- **F2**: levels, pan, mutes, sends and parameters that mapped controls changed are no steps of undo. An edit of the same value is undone as before.
- **F3**: all patches are loaded one strip at a time after the concert is opened, the nearest first; before, the nearest came last. Still on the
  thread of the window: with very large samples it stands still for a moment while they load, and all of them stay in memory. Not measured with
  a large library; the built-in instruments took 12 ms at most.
- **U1**: strips change places only on their own level, and the Master stays where it is.
- **U2**: the banner names the strips that feedback protection has closed, also in full screen.
- **U3**: a patch is chosen by typing when only one name matches, or the first of them with Enter. A number that may go on waits 0.7 s.

Also added: "Sound together" for the clicks of the metronome (the reference: "Play multiple metronome sounds simultaneously",
part of its metronome settings).

In round 16 the saving on Windows while a track is open was only presumed to be repaired; the test for it now passes on Windows.

Still open: a patch that sends to a bus of the concert may arrive in another concert without the return (not checked).

A security review after round 17: an SFZ in an imported patch could name audio files elsewhere on the disk, which the next save copied into the
concert. Samples are now taken only from the concert or patch that the SFZ came with. An SFZ that lies in no bundle is trusted, as its owner chose it.

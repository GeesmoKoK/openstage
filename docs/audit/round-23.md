# Audit round 23

Areas: VST3 scanning and loading, Playback cycle and markers, keys for the next patch and set, shortcut sets, set inspector.
Found by reading code; nothing was built or run.

## Functions

### F1. After "Look for VST3 plug-ins" the open concert stays silent where it lacked them
- Reference: the guide pages at hand do not cover plug-in scanning.
- Ours: a slot gets one processor, which looks its plug-in up once, in prepare (src/audio/vst3_processor.cpp:28-35). The engine keeps that
  processor as long as the slot has the same id (src/live/live_engine.cpp:270-279) and calls prepare again only when rate or block size
  change (src/live/live_engine.cpp:645). Nothing listens to the end of a scan except the count in Settings (src/ui/windows.cpp:165).
  The only scan is the one behind that button, so on a new computer every concert starts this way.
- Reproduce: with an empty plug-in cache open a concert that uses a VST3 instrument, then Settings, "Look for VST3 plug-ins". The plug-in is
  found, but the strip stays silent and the slot and banner still say it is not installed, until the concert is opened again.
- Repair: on `PluginScanner::finished` the engine drops the VST3 instances that have no plug-in and rebuilds, so new ones are made with the
  kept state. About 15 lines.

### F2. With cycle times set, a jump past Cycle End lands somewhere else
- Reference: markers are used to move about in the file while it plays ("Use the Playback waveform display",
  https://support.apple.com/guide/mainstage/use-the-playback-waveform-display-mstg263b9c61/mac;
  the pages at hand do not say what Cycle does to such a jump).
- Ours: the reader takes one cycle length off whenever the position is at or past the end, not only when it crosses it
  (src/live/playback.cpp:303). After a jump beyond Cycle End it drops a length per sample until it is below the end again. With Cycle Start
  10 s and End 20 s, "Next Marker" to 65 s sounds from about 15 s. A click on the ruler does the same.
- Reproduce: set both cycle times, turn Cycle on, play, press Next Marker towards a marker after Cycle End.
- Repair: wrap only when the step crosses the end; a file that was entered past the cycle must then end like one without a cycle
  (src/live/playback.cpp:332). About 4 lines.

### F3. Assigning a key while the built-in set is chosen writes over "My shortcuts"
- Reference: the guide pages at hand do not say how edited command sets are kept.
- Ours: with the built-in set in use, `assign` switches to the name "My shortcuts" and stores the present keys, which are the built-in ones
  plus the new one (src/ui/shortcuts.cpp:50-55). An existing file of that name is replaced without a word.
- Reproduce: change several keys (they go to "My shortcuts"), choose the set OpenStage, change one key, choose "My shortcuts" again: the
  earlier changes are gone.
- Repair: when the file exists, take the next free name ("My shortcuts 2"). About 3 lines.

## Interface

### U1. From a skipped patch, the arrow and set keys jump to the start of the concert
- Reference: the arrow keys with Command pass over skipped patches and sets to the next one that is not skipped; a skipped one can still
  be chosen by clicking it ("Select patches and sets in the MainStage Patch List",
  https://support.apple.com/guide/mainstage/select-patches-and-sets-in-the-patch-list-mstg63e078ed/mac).
- Ours: `PatchList::step` looks for the live patch among those not skipped and, when it is not there, takes the first patch of the concert
  (src/ui/patch_list.cpp:192). `stepSet` does the same with the first set when the live set or loose patch is skipped
  (src/ui/patch_list.cpp:195-196). Both Perform keys and Ctrl+arrows use them (src/ui/main_window.cpp:117 and :220). A mapped pedal goes
  through the engine, which handles this case (src/live/live_engine.cpp:1090-1098).
- Reproduce: skip the fifth patch of eight, click it, press Down: the first patch sounds instead of the sixth.
- Repair: find the live patch among all patches and take the next one that is not skipped, as the engine does. About 8 lines.

### U2. A set offers a program number that no program change ever reaches
- Reference: the pages about program change numbers are not among those at hand.
- Ours: the inspector shows "Has a program number", "Program" and "Has a bank" for sets as well as patches (src/ui/inspector.cpp:72), and
  the second column of the patch list can be edited for a set (src/ui/patch_list.cpp:70).
  The engine, typed numbers and "Number all patches" look at patches only
  (src/live/live_engine.cpp:359 and :1135, src/ui/patch_list.cpp:152 and :172).
- Reproduce: give a set program 10 and send program change 10: nothing happens, though the list shows the number.
- Repair: offer the number for patches only; or, if it is wanted for sets, let it choose the set's first patch. About 4 lines.

## Outcome

All five are true and repaired, with a test each.

- **F1**: when a scan ends, plug-ins that were missing are made again with the settings the concert kept. Tried with one real plug-in (Dexed).
- **F2**: a jump to or beyond the end of the cycle plays on from there and ends like any file; going back before the end takes up the cycle again.
- **F3**: a new set of keys never takes the name of another one; the same for "Duplicate" and "Import".
- **U1**: Up, Down and the set keys go to the nearest patch or set that is not skipped, also from a skipped one.
- **U2**: the guide says that program changes select patches, not sets ("Select patches using program change messages"). Sets no longer offer a number.

Round 22 did not compile on macOS (`onDisk` in the sampler); repaired here. Its test also crashed now and then under load, because it kept a
pointer to a part of a window that had been drawn again; the program itself was not at fault.

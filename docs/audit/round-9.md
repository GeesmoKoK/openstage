# Audit round 9: functions and interface against MainStage 5.0.1

Areas: export, copy and duplicate, audio settings and outputs, program changes, settings pages, patch list, multiple selection, layers,
concert inspector. Found by reading code; nothing was built and the findings were not reproduced in the running program. Guide pages are
version 5.0 of the official MainStage User Guide.

## Functions

### F1. Export, copy and duplicate leave behind what was just changed with the controls
- Reference: exporting a patch makes the present parameter values its saved values
  (https://support.apple.com/guide/mainstage/edit-the-saved-value-for-a-mapped-parameter-mstg73de0111/5.0/mac).
- Ours: a mapped control changes only the running engine until `LiveEngine::keepValues` writes it into the concert
  (src/live/live_engine.cpp:1295), and only save and autosave call that (src/ui/session.cpp:77, 101). Export, copy, duplicate and combine
  call `captureStates` alone (src/ui/patch_list.cpp:56, 125, 150, 152, 189), as does copying a strip (src/ui/strips.cpp:332). Autosave
  runs each 60 s outside Perform (src/ui/session.cpp:39-40), so the result depends on the moment.
- Reproduce: map a knob to a strip's volume or a built-in filter, turn it, at once press Ctrl+D or Ctrl+E: the copy has the old value.
- Repair: call `s_.engine.keepValues()` beside `captureStates()` in those places (best as one `Session::captureAll`), and check that with
  "Go back to the saved value" the copy gets the values without changing what the original reloads. About 10 lines and a `ui_test` check.

### F2. Outputs 3 and up are silent until a number in Settings is raised (open since round 8)
- Reference: the audio settings choose a device only; there is no channel count to set
  (https://support.apple.com/guide/mainstage/audio-settings-mstg3a9453e0/5.0/mac).
- Ours: "Output channels" is 2 by default (src/ui/session.cpp:292, src/ui/windows.cpp:145). The strip menus always offer 16 pairs
  (src/ui/strips.cpp:249, src/ui/inspector.cpp:151), and a strip on a pair beyond the count is dropped without a word
  (src/live/live_engine.cpp:923). Inputs behave the same (line 892).
- Reproduce: with an 8-output interface, send a click or backing track to Output 3-4: the meter moves and nothing is heard.
- Repair: make the default for both counts 64; the driver already limits it to what the device has (src/audio/rt_audio_driver.cpp:188).
  Mark the pairs the device does not have in the two menus. About 8 lines.

### F3. Sending the present patch's program change again does not reload it (open since round 8)
- Reference: a MIDI setting makes the program change of the already selected patch bring it back to its saved state
  (https://support.apple.com/guide/mainstage/midi-settings-mstg62695207/5.0/mac).
- Ours: `select` returns at once for the present patch (src/live/live_engine.cpp:482), and Settings has no such choice.
- Reproduce: choose a patch by footswitch, move its mapped faders and mutes, press the same footswitch: everything stays as moved.
- Repair: a tick box on the MIDI page; when on, `selectProgram` for the present patch restores it as `compareTo(true)` does
  (line 1107) and drops the kept values. About 20 lines and a `live_test` check.

## Interface

### U1. Several selected patches cannot be edited together
- Reference: with several patches selected, the inspector offers the settings they share and applies them to all
  (https://support.apple.com/guide/mainstage/select-patches-and-sets-in-the-patch-list-mstg63e078ed/5.0/mac).
- Ours: the list allows the selection, and colour, skip and clearing numbers use it (src/ui/patch_list.cpp:161-163), but the inspector
  reads and writes the current node only (src/ui/inspector.cpp:62). Its title names one patch.
- Reproduce: select ten patches, tick "Silence the previous patch at once" or set a transposition: only one patch changes.
- Repair: when more than one patch is selected, title the page "Multiple selection" and let the `Form<Node>` setters of the shared
  fields apply to every selected patch in the same `s_.edit`. About 25 lines.

### U2. Exporting with several patches selected writes only one
- Reference: the export command writes a patch, a set, or the selected patches as a set, according to the selection
  (https://support.apple.com/guide/mainstage/patches-and-sets-edit-mode-keyboard-shortcuts-mstg67f95a34/5.0/mac).
- Ours: `exportFile` writes `s_.node()` alone (src/ui/patch_list.cpp:189); the dialog is named after that one patch
  (src/ui/main_window.cpp:75). Nothing says the others were left out.
- Reproduce: select the five patches of a song, press Ctrl+E, import the file elsewhere: one patch arrives.
- Repair: with two or more patches selected, clone them into a temporary set node and write that with `writePatch`. About 10 lines.

### U3. Stepping to another patch drops the selected screen control
- Reference: the next and previous patch keys keep the selected screen control, so that it can be compared across patches
  (https://support.apple.com/guide/mainstage/select-patches-and-sets-in-the-patch-list-mstg63e078ed/5.0/mac).
- Ours: `PatchList::step` and `stepSet` go through `selectNode` (src/ui/patch_list.cpp:182), which moves the focus to the patch
  (src/ui/session.cpp:179). The mapping pages give way to the patch pages.
- Reproduce: click a knob, read its mapping, press Ctrl+Down: the inspector now shows the patch; the knob must be clicked again.
- Repair: in `step` and `stepSet`, if the focus was on a control, call `selectControls` again with the same list. About 4 lines.

## Outcome

All six were checked against the source and are true; F3, U1 and U3 were also found in the guide. All six are repaired.

- **F1**: copying, duplicating, combining, exporting and saving a sound first take over what mapped controls changed.
- **F2**: OpenStage now opens as many inputs and outputs as the strips of the concert use; the numbers in Settings are the least. A fixed 64
  was not chosen, since some Linux devices offer channels that lead nowhere. The banner names channels that the device does not have.
  Tried with the stand-in driver only, not with an interface of more than two outputs.
- **F3**: Settings > MIDI has "A program change of the present patch brings it back as saved", off by default.
- **U1**: with several patches selected the inspector is titled "Multiple selection" and its fields change all of them in one step that can
  be undone. Name, program, bank, own layout, layers and notes belong to one patch and are not shown then.
- **U2**: exporting several selected patches writes them as one set.
- **U3**: the keys for the next and previous patch or set keep the selected screen control where the layout still has it.

Found on the way and repaired: a program number typed in the list was one too low when programs are counted from 0.

Still open: fading the previous patch also shortens software instruments; the actions for Link peers and quantum do nothing; busses of one
patch only; Ctrl+W; and the points left open in round 6.

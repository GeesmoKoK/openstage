# Audit round 20

Areas: opening damaged concerts, saving, autosave, export of several patches, layout import and editor, mappings, layers.
Found by reading code; nothing was built or run.

## Functions

### F1. A damaged openstage.json is ignored without a word, and Save then destroys what it held
- Reference: the guide does not mention it (the file is ours).
- Ours: a file that cannot be read or parsed counts as absent (src/format/concert_file.cpp:416-420) and `applyExtra` returns with no warning
  (src/format/concert_file.cpp:425). That file holds our own processors (src/format/cst.cpp:100), some controls and hardware codes, several
  kinds of mappings, layouts per set and the paths of files copied into `Media`. Save does not carry the old file or `Media` over
  (src/format/concert_file.cpp:601), writes only what the model still refers to, and removes the old folder (:557). So backing tracks and
  samples that only this file named are deleted from the concert.
- Reproduce: copy a concert that uses built-in instruments and a Playback file, cut openstage.json in half, open it: no warning, strips
  are empty. Save: the settings and `Media` are gone. A broken copy to a USB stick or a sync tool can do this.
- Repair: tell "not there" from "there but unreadable". In the second case warn in a message box at once, and on save keep the old file as
  openstage-damaged.json together with `Media`. About 20 lines.

### F2. Exporting several patches leaves the bus returns of their sets behind
- Reference: patches and sets can be moved between concerts ("Share patches and sets between concerts",
  https://support.apple.com/guide/mainstage/share-patches-and-sets-between-concerts-mstg2a08bb83/mac; page not in the local reference).
- Ours: with two or more selected, the patches are cloned into a new set (src/ui/patch_list.cpp:200-204). `standalone` looks for returns
  along the path of that new set, which is not in the concert, so it sees the concert level only (src/model/concert.cpp:175, 191). Returns
  of the source sets are lost, even when all patches come from one set. A selected set exported with a patch is flattened too, and loses
  all of its own strips (src/ui/patch_list.cpp:203).
- Reproduce: give a set a reverb on bus 1, let two of its patches send to it, select both, export, import into another concert: dry.
  A strip whose output is that bus is silent.
- Repair: call `lendReturns` for each clone while it still has its own id, and move the lent returns to the new set, one per bus (when two
  sets use the same bus differently, leave them in their patches). About 8 lines.

### F3. Importing a layout with other control names cuts off all mappings silently (open since round 19)
- Reference: a layout can be exported and imported ("Export and import layouts",
  https://support.apple.com/guide/mainstage/export-and-import-layouts-mstg58510f67/mac; page not in the local reference).
- Ours: only a control with the same name and type keeps its id (src/ui/layout_ops.cpp:74-77). Mappings and per-level looks of all others
  stay under ids that no control has, and nothing says so.
- Reproduce: map "Knob 1" to a filter, export a layout whose knobs are called otherwise, import it: the knobs do nothing.
- Repair: give the remaining controls the ids of unmatched old ones of the same type, in order, and say how many mapped controls are left
  without a place. About 15 lines.

## Interface

### U1. A single control of a group cannot be dragged or resized
- Reference: one control of a group is moved or resized alone by holding Command while dragging ("Group screen controls",
  https://support.apple.com/guide/mainstage/group-screen-controls-mstg92999392/mac).
- Ours: in Layout mode a click on a member always takes the whole group (src/ui/workspace.cpp:210); Ctrl only adds or removes the group.
  The number fields change the clicked one only (src/ui/inspector.cpp:253), but the handles and dragging need Ungroup first.
- Reproduce: group four knobs and try to drag one of them.
- Repair: a Ctrl+press that then drags takes that member alone. About 6 lines.

### U2. "Remove the mapping" does nothing for a mapping that comes from a level above
- Reference: a control can be freed of its mapping by choosing None ("Remove screen control mappings",
  https://support.apple.com/guide/mainstage/remove-screen-control-mappings-mstg4866f372/mac).
- Ours: the panel says that a change here makes the mapping this level's own (src/ui/mapping.cpp:93), but the minus button acts only on the
  level's own list (src/ui/mapping.cpp:83, 88) and is not disabled. The browser has no "None" either (src/ui/mapping.cpp:37).
- Reproduce: map a knob at concert level, select a patch, select the knob, press minus: nothing happens.
- Repair: copy the inherited list to this level before erasing from it. About 3 lines.

### U3. A copied screen control cannot be pasted once it is deleted or another layout is shown
- Reference: a screen control is copied and pasted with the usual commands ("Copy and paste screen controls",
  https://support.apple.com/guide/mainstage/copy-and-paste-screen-controls-mstgbbe53830/mac).
- Ours: Copy keeps only the ids (src/ui/main_window.cpp:85); Paste looks them up in the layout now shown (src/ui/main_window.cpp:87). After
  Delete, in a patch with its own layout, or in another concert, nothing happens and nothing is said.
- Reproduce: Layout mode, copy a knob, delete it, paste.
- Repair: keep copies of the controls and pass them to `layout::add`, as dragging a group does. About 6 lines.

## Outcome

All six are true and repaired, with a test each.

- **F1**: a damaged or missing openstage.json is told in a message when the concert is opened. Saving keeps the remains in the concert, as
  openstage-damaged.json and Media-damaged. Nothing repairs them; a backup is the better way.
- **F2**: each exported patch takes its returns along, and a selected set is exported whole. Combine does the same for patches of different
  sets. Found by the test: pasting or importing a set and then a patch put the patch into that set; now it goes after it.
- **F3**: controls take over the mappings of those with the same name, then of the next one of the same type. A message says how many mapped
  controls found no place.
- **U1**: Ctrl and drag moves one control without its group. It is selected alone afterwards, so its handles resize only this one.
- **U2**: minus also works on a mapping from a level above: this level then has its own list without it.
- **U3**: the clipboard holds the controls themselves, so they can be pasted after Delete, in other patches and in other concerts. Cut works in
  Layout mode too. A pasted control keeps its hardware if no other control uses it, but not its mappings.

Still open: one damaged patch file keeps the whole concert from opening; a damaged file in an imported patch is not told; the relation of
several mappings on one control (offset, scale, pivot); a control cannot be dragged into a group; the lists above in rounds 18 and 19.

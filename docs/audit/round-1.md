# Audit round 1: functions and interface against MainStage 5.0.1

Found by reading code; nothing was built or run. "Guide" lines refer to the text of the official manual.

## Functions

### F1. No way back to the saved concert
- Reference: a File menu command reloads the last saved file, dropping all later changes (guide 6601-6609).
- Ours: the File menu (src/ui/main_window.cpp:103-104) has no such command, and no "revert" exists in src/ui.
- Reproduce: open a saved concert, change a few patches, look for a way back other than undoing step by step.
- Repair: action `revert` after `saveAs`, enabled when the concert has a path; confirm if dirty, then `openConcert(s_.path())`
  (`Session::open`, src/ui/session.cpp:62, already discards recovery and adopts the file). About 8 lines.

### F2. Several patches cannot be combined into one
- Reference: select patches and create one new patch holding all their channel strips (guide 2462-2481).
- Ours: the patch list menu (src/ui/patch_list.cpp:148-156) offers new set from the selection, copy, duplicate; no combine.
- Reproduce: Ctrl-click a piano patch and a pad patch, right click; no way to get a layered patch except copying strips one by one.
- Repair: `PatchList::combine()`: `captureStates()`, clone every strip of each selected patch (`cloneStrip(*st, true)`)
  into a fresh patch, `insert()` it; menu entry, enabled for two or more patches. Mappings need not travel. About 15 lines.

### F3. Solo cannot be moved exclusively from strip to strip
- Reference: a modified click (Option) on an unsoloed strip solos it and unsolos the others (guide 3385-3388).
- Ours: src/ui/strips.cpp:219 toggles only the clicked strip and reads no modifier.
- Reproduce: solo strip 1, Alt-click solo on strip 2; both stay soloed.
- Repair: if `QApplication::keyboardModifiers() & Qt::AltModifier` and turning on, clear `solo` on all other strips in one
  `s_.edit` before setting this one. About 8 lines.

## Interface

### U1. Typing a program number does not select the patch
- Reference: with the patch list in selection mode, typing a number selects that patch (guide 2316-2323).
- Ours: no digit handling in PatchList or in `MainWindow::eventFilter` (src/ui/main_window.cpp:154-163). The tree's own
  type-ahead searches names, not the number column.
- Reproduce: give patches numbers, click the list, type 12; also try in full screen.
- Repair: collect digits (about 1 s timeout) from key presses on the tree and, in perform modes, on the stage; select the
  patch with `hasProgram && program + 1 == n`. About 20 lines.

### U2. Modifier-drag does not copy patches or screen controls
- Reference: Option-drag duplicates a patch in the list (guide 2376-2378) and a screen control in Layout mode (guide 7698-7706).
- Ours: src/ui/patch_list.cpp:30-35 always moves; src/ui/workspace.cpp:210-218 starts a move whatever the modifier.
  (Plug-in slots already copy with Ctrl-drag, src/ui/strips.cpp:113.)
- Reproduce: Alt-drag a patch onto another set, or Alt-drag a knob in Layout: the original moves.
- Repair: list: in `dropEvent`, if Alt or Ctrl is held, emit a flag and insert clones at the target instead of taking the
  originals. Stage: in the Layout branch of `mousePressEvent`, when Alt is held on a selected control, call
  `layout::duplicate(s_)` before recording `startRects_`. About 20 lines together.

### U3. No peak level readout on channel strips
- Reference: each strip shows the highest level reached, as a readout above the meter (guide 2963).
- Ours: src/ui/strips.cpp:213 shows only the fader gain; the meter's hold line falls by itself (src/ui/look.cpp:215),
  so a clip during a song leaves no trace.
- Reproduce: play a loud chord, look at the strip a few seconds later.
- Repair: keep the maximum of `meters()` (src/ui/strips.cpp:238) per strip in `Live`, show it in dB in a small clickable
  label (warning colour above 0 dB); click resets. About 15 lines.

## Outcome (2026-12-24)
All six were checked in the code and were right. All are repaired. `ui_test round1` covers the program number, combining patches, copying a
patch and a control by dragging, and that the level readout and the revert command exist. Not covered by a test: soloing only one strip with
Alt, and the question that Revert asks.

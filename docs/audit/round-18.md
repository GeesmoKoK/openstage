# Audit round 18

Areas: patch import and export with busses, the patch library, graph windows, layout import, Playback and Loopback groups.
Found by reading code; nothing was built or run.

## Functions

### F1. A patch that goes through a bus arrives in another concert without the return and is silent
- Reference: choosing a bus on a send puts the matching aux at the concert level ("Add concert-wide effects in MainStage",
  https://support.apple.com/guide/mainstage/add-concert-wide-effects-mstg79ec4cc4/mac). The local pages do not say what an import does.
- Ours: the return is added to the concert root (src/ui/strips.cpp:201-208) and only when a bus is chosen by hand. Export and "Save
  patch" copy the node without the auxes above it (src/model/concert.cpp:172). Import and paste add no return
  (src/ui/patch_list.cpp:102-112), nor does pasting a strip (src/ui/strips.cpp:354-360). A strip whose output is a bus writes into a
  buffer that no aux reads (src/live/live_engine.cpp:944, 913), and the stage banner does not look for it
  (src/ui/session.cpp `missing`). Round 17 left this open as not checked.
- Reproduce: in a patch set the output of the instrument strip to Bus 1. Export the patch, make a new concert, import it: no sound, no
  message. With only a send, the patch plays dry: the reverb is gone.
- Repair: when nodes or strips arrive (import, library, paste), call `addReturn` for every bus they use, in the same undo step. This
  brings the sound back. To bring the effects too, let `standalone` carry the auxes it uses and add them only where the bus has none.
  About 10 lines, 30 with the effects, and a test.

### F2. Loading a library sound over a patch silences aliases of its strips elsewhere
- Reference: an alias plays the instrument of another strip, from any patch or set ("Create an alias of a channel strip in MainStage",
  https://support.apple.com/guide/mainstage/create-an-alias-of-a-channel-strip-mstgf9584718/mac).
- Ours: Load (and double click) on a library sound replaces all strips of the selected patch (src/ui/library.cpp:212-218). Delete
  hands a shared instrument to the next alias first (`keepShared`, src/ui/patch_list.cpp:164, src/ui/strips.cpp:347); this path does
  not. It also lacks the `captureStates` that `loadStrip` has (library.cpp:227), so a sound set in a VST3 window since the last save
  or autosave does not come back with Undo.
- Reproduce: copy the instrument strip of patch A, Paste as alias in patch B. Select A and double click a sound in the library. B is
  silent. With a VST3 instrument in A, change its sound in its window, load a library sound and Undo: the change is gone.
- Repair: `s_.captureStates()` before the edit, and `keepShared(s_.root(), gone)` inside it before the strips are replaced. 2 lines
  and a test.

### F3. A graph window that stays open writes into the mapping of whatever is selected now
- Reference: a graph belongs to the parameter mapping it was opened for ("Work with graphs in MainStage",
  https://support.apple.com/guide/mainstage/work-with-graphs-mstg2b0537ff/mac).
- Ours: the graph window is not modal and belongs to the main window, so it survives a change of selection
  (src/ui/editors.cpp:58-66, 71). Its setter goes through `MappingPanel::change`, which uses the control, row and patch of this moment
  (src/ui/mapping.cpp:105-108, 130).
- Reproduce: map two knobs. Open Graph for the first, leave it open, click the second knob, then drag a point in the window. The
  second knob gets the graph of the first. After choosing another patch instead, that patch gets its own copy of the mapping.
- Repair: bind the setter to the node, control and row present when the window opens (look them up by uid, do nothing when gone), or
  close the window when the selection changes. About 10 lines.

## Interface

### U1. A parameter of Playback or Loopback cannot be changed for the whole group at once
- Reference: Shift while editing a parameter changes it in every member of the group; members need the same Sync or they drift
  ("Use the Playback group functions in MainStage",
  https://support.apple.com/guide/mainstage/use-the-playback-group-functions-mstgb642bc21/mac, and the same for Loopback,
  https://support.apple.com/guide/mainstage/use-the-loopback-group-functions-mstg033327f1/mac).
- Ours: knobs and lists of the plug-in window set this strip only (src/ui/plugin_window.cpp:172, 180); no modifier is read there.
  Groups share transport commands only (src/live/group.h).
- Reproduce: put two Playback strips in group A, hold Shift and change Snap or Sync in one: the other keeps its value.
- Repair: with Shift held, set the same parameter on every slot of the same plug-in whose Group matches, in one undo step. About 20
  lines.

## Outcome

All four are true and repaired, with a test each.

- **F1**: a patch takes the bus returns it plays through along, with their effects, also when one goes on to another. Where the new concert has
  a return for that bus, its own is used; else the one that came is added to the concert. A pasted strip gets an empty return if there is none.
- **F2**: loading a sound over a patch hands a shared instrument on, as deleting does, and reads the plug-ins first.
- **F3**: a graph window goes on editing the mapping it was opened for, and does nothing once that is gone or has another target.
- **U1**: with Shift, a parameter of Playback or Loopback changes in the whole group, in one step of undo. Shift also makes knobs finer, as before.

Also: the banner names audio, instrument and impulse files that are missing or cannot be played.

Still open: an alias shares only the instrument of its original, not its strip settings; 26 groups instead of 100; transposition of a patch ends
at 48 semitones; busses of one patch only.

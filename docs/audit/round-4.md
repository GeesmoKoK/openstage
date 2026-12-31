# Audit round 4: functions and interface against MainStage 5.0.1

Areas: MIDI FX, Sounds, screen control parameters and actions, Play Surface, external instruments, Settings, keyboard shortcut tables.
Found by reading code; nothing was built and the findings were not reproduced in the running program. Guide pages are version 5.0 of the
official MainStage User Guide.

## Functions

### F1. "A chord per key" has no way to enter the chords
- Reference: Chord Trigger has a Single and a Multi mode. Learn stores a chord for the single mode, or one for each trigger key, from the
  plug-in's keyboards or a MIDI keyboard; Clear removes them
  (https://support.apple.com/guide/mainstage/use-chord-trigger-lgce9d7955e9/5.0/mac). The text of this page is not in build/ref; this was
  checked with a web search of Apple's guides.
- Ours: the mode is offered (src/ui/plugin_window.cpp:48) and the engine can hold a chord per key (src/live/processors.h:29,
  src/live/midi_fx.cpp:122 and 156), but only tests/fx_test.cpp:57 calls `setChord`. Every key starts with just itself (midi_fx.cpp:129).
- Reproduce: add Chord Trigger to an instrument, set Mode to "A chord per key", play: single notes, and nothing on screen changes that.
- Repair: in the plug-in window, for `ChordApi`: a Learn button (play the trigger key, then the chord, press again) and a Clear button,
  storing offsets with `setChord` and the slot state in one `s_.edit`. In single mode Learn can fill Note 1-8. About 40 lines.

### F2. A sound cannot be loaded into, or saved from, one channel strip
- Reference: the library offers settings for the selected channel strip and replaces only that strip, with a name search
  (https://support.apple.com/guide/mainstage/change-a-channel-strip-setting-mstg2ce2983b/5.0/mac).
- Ours: the Sounds tab replaces all strips of the patch (src/ui/library.cpp:190, line 211) or adds a patch. The strip menu only copies,
  pastes, duplicates and deletes (src/ui/strips.cpp:159-160). Presets are per plug-in (src/ui/plugin_window.cpp:245).
- Reproduce: in a patch with a piano and a pad, try to swap only the pad for another ready sound: Load removes the piano too.
- Repair: "Load into the selected strip" in the Sounds tab: take instrument, MIDI FX, audio FX and name from the first strip of the chosen
  sound and keep uid, key range, level and routing. For your own settings, list one-strip patches saved from the strip menu. About 30 lines.

### F3. PDF pages cannot be shown, and the Image page action does nothing
- Reference: a multipage PDF (scores, lyrics) is put in a Background control, and buttons or keys turn or pick its pages through actions
  (https://support.apple.com/guide/mainstage/screen-controls-display-pdf-document-pages-lgcpa2b06f4d/5.0/mac).
- Ours: both picture choosers accept only png, jpg and webp (src/ui/inspector.cpp:208 and 242). "Image page" is offered in the mapping
  list (src/ui/mapping.cpp:32) and the engine passes it on (src/live/live_engine.cpp:1061), but the only receiver handles the tuner and
  the plug-in window (src/ui/main_window.cpp:57).
- Reproduce: try to choose a PDF for a Background; map a button to Image page and press it: nothing happens.
- Repair: add the Qt PDF module, render page n of a .pdf in the Background case of the workspace, keep the page number per control, and
  step or set it on `ImagePage`. About 40 lines plus the dependency. Without PDF, the action should not be listed.

## Interface

### U1. The computer keyboard cannot play notes
- Reference: the keyboard Play Surface plays software instruments from the computer keyboard, with Z and X for the octave and Tab for
  sustain (https://support.apple.com/guide/mainstage/use-the-keyboard-play-surface-lgcpb7b17cfa/5.0/mac).
- Ours: notes come from MIDI or from clicking a keyboard control on the stage (src/ui/workspace.cpp:157). Key handlers move or nudge
  controls (workspace.cpp:291) and, in Perform, pick patches (src/ui/main_window.cpp:171). No play window exists.
- Reproduce: without a MIDI keyboard, try to play a chord into a patch: only one note at a time, with the mouse.
- Repair: a "Musical typing" toggle that, while on, turns the two letter rows into notes sent like a stage keyboard, Z and X shifting
  octaves and Tab holding sustain. About 40 lines; the on-screen surface and chord strips can wait.

### U2. Middle C and program numbers cannot be shown the way the hardware counts them
- Reference: MIDI settings choose whether middle C is shown as C3 or C4 and whether programs run 0-127 or 1-128
  (https://support.apple.com/guide/mainstage/midi-settings-mstg62695207/5.0/mac).
- Ours: middle C is always C3 (src/ui/look.cpp:162) and patch programs are always 1-128 (src/ui/inspector.cpp:67). The MIDI page of
  Settings only lists devices (src/ui/windows.cpp:152).
- Reproduce: use a keyboard that calls middle C "C4": split points and the monitor read an octave apart from the keyboard.
- Repair: two combos on the MIDI page; `noteName` and the program fields and list column add the offset. About 20 lines.

### U3. An external instrument strip cannot be set to receive no keys
- Reference: the strip's Keyboard menu has None, so an external device gets the patch's program change but none of your playing
  (https://support.apple.com/guide/mainstage/use-external-midi-instruments-mstg52ccce25/5.0/mac).
- Ours: the list starts at "All keyboards" and then names devices and stage keyboards only (src/ui/inspector.cpp:158).
- Reproduce: add an external strip to change the program of a pedal or synth, then play the software piano of the same patch: the external
  device gets the notes too.
- Repair: a "None" entry stored as a reserved device name that `hears` never matches; program change on selection is unaffected.
  About 6 lines.

## Outcome

All six were checked against the source. F2, F3, U1, U2 and U3 also against the guide text; for F1 the source was enough: a mode without any
way to fill it. All six are repaired.

- **F1**: Learn a chord in the window of the plug-in: play the key that starts it, then the notes, then press the button again. In the other
  mode it fills Note 1 to 8. Clear empties them; both can be undone, and the window lists the chords.
- **F2**: "Load into strip" gives the selected strip the plug-ins of a sound and leaves keys, level, output and the other strips alone.
  "Save strip as a sound" in the menu of a strip puts it under My patches.
- **F3**: a background accepts a PDF. "Next page", "Previous page" and "Page of the PDF" turn it from any control, and a list mapped to the
  page shows a table of contents. All PDFs on the stage turn together, where the guide numbers them. Needs the Qt PDF module: the packages
  have it, a build without it shows pictures only. The page test runs only where the module is present.
- **U1**: View > Musical typing (Ctrl+K). The notes go to the keyboard of the stage. Fields for text keep their letters.
- **U2**: Settings > MIDI has how middle C is written and whether programs start at 0 or 1.
- **U3**: the Keyboard list has None.

Also repaired from what was seen outside the six: Cut (Ctrl+X) for strips and patches, V shows or hides the plug-in window, and the action
for pages of smart controls, which nothing received, is no longer offered.

Still open for a later round: the on-screen play window, arrow keys between strips, copying layer ranges, program changes from a control,
a MIDI file on patch change, an autosave interval, and the points left open in round 3.

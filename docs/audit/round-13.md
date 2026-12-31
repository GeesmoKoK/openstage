# Audit round 13: functions and interface against MainStage 5.0.1

Areas: keyboard shortcuts, Perform mode, Playback files, external instruments, view settings. Found by reading code; nothing was built and
the findings were not reproduced in the running program. Guide pages are version 5.0 of the official MainStage User Guide.

## Functions

### F1. An audio file cannot be dragged into OpenStage
- Reference: an audio file can be dragged onto the Playback waveform, onto the slot that holds Playback, or between two strips, which makes
  a new strip with Playback and that file; several files make several strips
  (https://support.apple.com/guide/mainstage/playback-action-pop-menu-file-field-mstg35827cbb/5.0/mac,
  https://support.apple.com/guide/mainstage/add-an-audio-file-to-the-playback-plug-in-mstgeb766613/5.0/mac).
- Ours: the only way is "Load a file..." in the plug-in window (src/ui/plugin_window.cpp:202-205). Nothing accepts a file from outside:
  slots take only other slots (src/ui/strips.cpp:49, 125-129), strip columns only other strips (src/ui/strips.cpp:172), the stage only new
  controls (src/ui/workspace.cpp:319-320), the plug-in window nothing.
- Reproduce: drag a WAV from the file manager onto a Playback slot or its waveform: the pointer refuses it.
- Repair: accept one local audio file on a Playback slot and on the plug-in window (the body of `loadFile`), and on the free room of the
  strip area add an instrument strip with Playback per file. About 35 lines.

## Interface

### U1. On Linux and Windows the performance shortcuts use the Super or Windows key, which the desktop takes
- Reference: Panic, Tap Tempo, Master Mute and Record are Control with P, T, M and R
  (https://support.apple.com/guide/mainstage/actions-keyboard-shortcuts-mstg12031eec/5.0/mac). The Control key of a Mac is free for them.
- Ours: they are written as `Meta+` for every system (src/ui/main_window.cpp:114-115; also Metronome, Compare at line 96 and the two layout
  commands at line 76). Outside macOS Qt's Meta is Super or the Windows key, and nothing in src/ changes it. GNOME gives Super+P to "switch
  monitor" and Super+M to the message list (checked with gsettings on this computer); Windows uses Win+P, M, R, T, K for itself.
- Reproduce: in Edit mode on GNOME, hold a note and press Super+P: the display mode switcher opens and the note goes on.
- Repair: in `add` (src/ui/main_window.cpp:66), outside macOS, use `Alt+Shift+` for `Meta+` (none of P, T, M, R, K, C is taken with it) and
  `Alt+Ctrl+O` and `Alt+Ctrl+E` for the layout commands; change docs/SPEC.md:55-56. About 5 lines.

### U2. Full screen has no button that leaves it
- Reference: besides Esc and the mode shortcuts, a circled X in the upper left corner closes Perform in Full Screen
  (https://support.apple.com/guide/mainstage/use-perform-mode-mstg83736df9/5.0/mac).
- Ours: toolbar, menu bar and help line are hidden (src/ui/main_window.cpp:179) and the stage in Perform mode offers no control of its own
  (src/ui/workspace.cpp:302-308). Leaving takes a key (src/ui/main_window.cpp:209).
- Reproduce: on a touch screen, or with the computer keyboard out of reach and only a mouse, enter full screen: there is no way back.
- Repair: a small round close button laid over the top left corner of the window, shown in full screen only, that does what Esc does.
  About 8 lines.

## Outcome

All three were checked against the source and are true. All three are repaired.

- **F1**: audio files can be dropped on a Playback slot, on the window of a plug-in that loads one, and on the strip area, where each file
  makes a strip with Playback. Dropping always adds at the end, not between two strips.
- **U1**: outside macOS, Panic, Tap, Master mute, Record, Metronome and Compare are Alt+Shift with P, T, M, R, K and C; import and export of a
  layout are Alt+Ctrl+O and Alt+Ctrl+E. Shortcuts that somebody has chosen stay as they are.
- **U2**: a round button in the top left corner leaves full screen.

Still open: External strips cannot send a MIDI file and system exclusive messages are not passed through; and the points left open in round 12.

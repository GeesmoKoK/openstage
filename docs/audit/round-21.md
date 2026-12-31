# Audit round 21

Areas: MIDI effects, patch and set changes, tempo, program changes, key and velocity ranges, perform mode, screen controls, recording, the
diffs of rounds 19 and 20. Found by reading code; nothing was built or run.

## Functions

### F1. Switching the arpeggiator or Note Repeat while a key or the pedal is down leaves notes hanging
- Reference: a stopped arpeggiator passes the notes through ("Arpeggiator control parameters",
  https://support.apple.com/guide/mainstage/arpeggiator-control-parameters-lgce2a327604/mac). Nothing there says that notes may hang.
- Ours: with Run off, note and pedal messages go on to the instrument (src/live/midi_fx.cpp:288). With Run on again, the arpeggiator keeps
  note-offs and controller 64 for itself (src/live/midi_fx.cpp:292-293), so what went through before is never released. Note Repeat has the
  same fault: with Thru switched from on to off, the note-off of a held note is dropped (src/live/midi_fx.cpp:189).
- Reproduce: map a footswitch to the arpeggiator's Run. With Run off hold a chord, switch Run on, let go: the chord sounds until Panic.
  The same with the sustain pedal, and with Note Repeat's Thru.
- Repair: remember which keys (and the pedal) were passed through, and pass their release through too, whatever the switch says now.
  About 8 lines. The Chord effect has a smaller form of this when its key range is changed under a held key (src/live/midi_fx.cpp:150).

### F2. The Delete key removes the live patch while performing
- Reference: the keys of Perform in Full Screen only choose patches and sets, panic, mute and leave ("Perform in Full Screen keyboard
  shortcuts", https://support.apple.com/guide/mainstage/perform-in-full-screen-keyboard-shortcuts-mstg3c2c03c2/mac). The patch list keys are
  listed as Edit mode keys ("Patches and sets (Edit mode) keyboard shortcuts",
  https://support.apple.com/guide/mainstage/patches-and-sets-edit-mode-keyboard-shortcuts-mstg67f95a34/mac).
- Ours: Delete is a window-wide shortcut in every mode (src/ui/main_window.cpp:71-72, 89); setMode does not switch it off
  (src/ui/main_window.cpp:170-178). After a patch is chosen the focus is on it (src/ui/session.cpp:202), so the patch is removed at once, with
  no question, and another one sounds (src/ui/patch_list.cpp:161-167). If a strip had the focus before, the strip is removed. Paste,
  Duplicate and Cut work the same way.
- Reproduce: go to Perform full screen, choose a patch, press Delete. The menu with Undo is hidden there.
- Repair: in the two Perform modes disable delete, cut, paste, duplicate and the other editing actions. About 4 lines.

### F3. A recording goes on in the same file after the sample rate changes, and plays back too fast or too slow
- Reference: the guide does not mention it.
- Ours: the WAV file gets the sample rate of the moment Record is pressed (src/live/live_engine.cpp:1171). Opening a device again
  (src/live/live_engine.cpp:1196) neither stops nor restarts the recording; only the processors are prepared for the new rate (:638-645).
  Since round 19 a lost device is replaced by itself, and the other one may not do the same rate (src/audio/rt_audio_driver.cpp:118-122).
- Reproduce: record at 48 kHz, then choose 44.1 kHz under Settings, Audio, or lose an interface whose stand-in only does 44.1 kHz.
  Everything after that moment has the wrong speed and pitch in the file.
- Repair: when a device opens with another rate during a recording, close the file and start a new one. About 4 lines.

## Interface

### U1. The MIDI activity control lights for any device, whatever device it is set to
- Reference: the control shows activity of the device and channel chosen for it, with its own velocity sensitivity ("MIDI activity screen
  control parameters", https://support.apple.com/guide/mainstage/midi-activity-screen-control-parameters-mstg6cbd8538/mac). It can also serve
  as a small keyboard without keys.
- Ours: it lights on the time of the last channel message from anywhere (src/ui/workspace.cpp:68, src/live/live_engine.cpp:820). The inspector
  still offers device and channel for it, which change nothing in the light. It is also not offered as the keyboard of a strip
  (src/ui/inspector.cpp:165), and its velocity feel is not used (src/live/live_engine.cpp:338).
- Reproduce: two keyboards, one activity control set to each: both blink, whichever is played, so neither shows that a cable is out.
- Repair: keep the time of the last note per port and channel and read the one of the control; offer these controls in the strip's Keyboard
  list. About 15 lines.

## Outcome

All four are true and repaired, with a test each. The tests of F1 fail without the repair.

- **F1**: a release goes the way of its key, whatever the switch says by then. The same for the pedal, for Note Repeat and for the range of the
  Chord effect. Also: a pedal let go while Run was off no longer holds the next arpeggio.
- **F2**: in both Perform modes the commands that add, remove, paste, rename or renumber patches and strips are off. Undo stays.
- **F3**: a recording goes on in a new file when the sample rate changes.
- **U1**: the light follows its own device and channel, has the velocity feel, and is offered as the keyboard of a strip.

Still open: no Learn for the first key of a keyboard control; its layers show strips that this keyboard does not play; Learn for a key range
stays armed after a change of mode; the lists above in rounds 18 to 20.

# Audit round 2: functions and interface against MainStage 5.0.1

Found by reading code; nothing was built and the findings were not reproduced in the running program. Guide pages are version 5.0 of the
official MainStage User Guide.

## Functions

### F1. The tuner does not silence anything
- Reference: the tuner hears the first audio strip of the patch, and that strip is not heard while tuning
  
  (https://support.apple.com/guide/mainstage/tune-guitars-instruments-tuner-mstg4941117f/5.0/mac).
- Ours: the window says the outputs are silent (src/ui/windows.cpp:36, and the action's help, src/ui/main_window.cpp:98), but the
  engine only mutes on `muted` (src/live/live_engine.cpp:962). `tunerA` is only used to copy the input into the tuner (line 971).
  The input is chosen by hand (Input 1-8, windows.cpp:36), not taken from the patch.
- Reproduce: patch with an audio strip on input 1, open the tuner, play: the sound still reaches the outputs.
- Repair: line 962, `muted || tunerA ? 0.f : 1.f` (1 line), plus a test that renders with `setTuner(true, 0)` and finds silence.
  Closer to the reference, later: zero only the strips fed by that input, and default the input to the patch's first audio strip.

### F2. A key range cannot be learned from the keyboard
- Reference: the Layer Editor has a Learn button beside Low Key and High Key; press it, then the key
  (https://support.apple.com/guide/mainstage/define-the-key-range-mstgf449352f/5.0/mac).
- Ours: two note spin boxes (src/ui/inspector.cpp:159) and dragging in the Layers tab; no learn for them. `LiveEngine::learn`
  (src/live/live_engine.cpp:1262) is used for mappings and hardware only.
- Reproduce: select an instrument strip, Layer tab: a split point can only be typed or dragged.
- Repair: a Learn toggle beside each of the two boxes that arms `s_.engine.learn`, takes the first note-on, sets `keyLow` or
  `keyHigh` in one `s_.edit`, and disarms (as `MainWindow::armLearn`, main_window.cpp). About 20 lines.

### F3. A patch cannot be picked by typing its name in Perform
- Reference: in Perform, type F and then the first letters of the name; Return cancels
  (https://support.apple.com/guide/mainstage/select-patches-by-typing-mstge22ada72/5.0/mac).
- Ours: the stage key handler only collects digits (src/ui/main_window.cpp:166, `PatchList::typeNumber`,
  src/ui/patch_list.cpp:130); other letters do nothing apart from P and M (line 167).
- Reproduce: full screen, type F then the start of a patch name.
- Repair: in the same handler, F starts a name buffer (before P and M are looked at); each letter selects the first patch whose
  name starts with the buffer; Return, Escape or a pause of about 2 s ends it. About 20 lines.

## Interface

### U1. Solo does not show which strips it silences
- Reference: while a strip is soloed, the Mute buttons of the other strips flash
  (https://support.apple.com/guide/mainstage/mute-and-solo-channel-strips-mstg5c555d72/5.0/mac).
- Ours: Mute shows only the strip's own flag (src/ui/strips.cpp:242), although the engine silences every other strip
  (src/live/live_engine.cpp:957). A solo left on at set or concert level gives silent strips that look normal.
- Reproduce: two instrument strips, solo one; the other looks unchanged.
- Repair: in `StripsView::refresh`, find whether any audio, instrument or external strip on `s_.livePath()` is soloed, and mark
  the Mute button of each silenced one (a dynamic property with a dim mute colour in the style; flashing is not needed).
  About 12 lines.

### U2. The plug-in menu has no search
- Reference: the plug-in menu of a slot has a search field on top
  (https://support.apple.com/guide/mainstage/search-for-plug-ins-in-a-channel-strip-lgcpf1ef1313/5.0/mac).
- Ours: `SlotButton::fillMenu` (src/ui/strips.cpp:76-91) builds only nested menus, by category and, for VST3, by maker.
- Reproduce: with many VST3 plug-ins scanned, click an empty slot and look for one by name.
- Repair: a `QLineEdit` in a `QWidgetAction` at the top of the menu; while it has text, hide the submenus and list the matching
  processors and VST3 plug-ins flat, Return taking the first. About 30 lines.

### U3. No previous and next preset in the plug-in window
- Reference: arrows beside the settings menu step to the previous or next setting
  (https://support.apple.com/guide/mainstage/use-plug-in-settings-mstg2f4f584d/5.0/mac).
- Ours: the header has only the drop-down and a folder menu (src/ui/plugin_window.cpp:140-146).
- Reproduce: open a plug-in window with several saved presets and try them one after another: each needs opening the list.
- Repair: two tool buttons around `preset_` that move the index within 1..count-1 and call `loadPreset`. About 6 lines.

## Outcome (2026-12-31)
All six were right. F1 was repaired differently from the proposal: the guide says that only the strip the tuner hears goes silent and that
the others go on, so the tuner now follows the first audio strip of the patch (or a chosen input) and silences just that. In U1 the mute
buttons blink, as in the reference. Tests: `live_test` (tuner), `ui_test round2` (the other five).

Also repaired from the open list of round 1: captions on buttons whose file says that they have none, and unreadable captions in low
buttons. The overlapping pedals of one real concert are not a fault: its file puts them in the same place.

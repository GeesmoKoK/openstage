# Audit round 19

Areas: audio device loss and return, audio settings, patch import and export, code of rounds 17 and 18, layout editor, mappings.
Found by reading code; nothing was built or run.

## Functions

### F1. An audio input that is away when the device opens is never opened again
- Reference: the input and output devices are chosen in the audio settings, and a device plugged in while the program runs can be taken
  into use ("Audio settings in MainStage",
  https://support.apple.com/guide/mainstage/audio-settings-mstg3a9453e0/mac).
- Ours: if the chosen input is not there, or the duplex stream does not open, the driver opens the output alone and only notes a warning
  (src/audio/rt_audio_driver.cpp:114, 128-135). The session takes that as success (src/ui/session.cpp:356-358), and `watchAudio` does
  nothing while the stream runs (src/ui/session.cpp:362-365): the channels asked for do not count as missing. The banner can only say
  that the device does not have "input 1".
- Reproduce: choose a separate input (guitar or microphone interface), unplug it, start OpenStage, plug it in. The audio strips stay
  silent until Apply in Settings > Audio. The same can follow a pulled interface when its output is back a moment before its input.
- Repair: while running with `inputChannels() == 0` although some were asked for and an input is chosen, look every few seconds whether
  it is listed again and reopen then. About 8 lines.

### F2. With "System default", a pulled interface moves the sound elsewhere without a word
- Reference: a hot-plug setting can alert, take the device into use, or do nothing ("Audio settings in
  MainStage", same address as in F1).
- Ours: with no device chosen, the retry after a loss opens whatever is the default then (src/audio/rt_audio_driver.cpp:101-108,
  src/ui/session.cpp:366-367). That succeeds, so the "No sound" banner goes away after about a second (src/ui/session.cpp:358). Nothing
  says that the sound now leaves by the laptop speakers, and it does not go back when the interface returns.
- Reproduce: leave Output at "System default", play through a USB interface, pull it, plug it in again. On ALSA, CoreAudio and WASAPI
  the sound stays where the retry put it. A sound server may move the stream by itself; not tried.
- Repair: remember the name of the device that opened; after a loss, keep a line in the banner that names the device now in use, and
  reopen when the first one is listed again. About 15 lines.

### F3. A change of sample rate empties every loop, without a question
- Reference: the guide does not mention it (the sample rate is a setting, page as in F1).
- Ours: a new rate prepares all processors again (src/live/live_engine.cpp:639-642). Loopback then allocates new buffers and sets the
  loop to empty (src/live/loopback.cpp:36-39). A loop is not stored in the concert, so it is gone. This happens on Apply with another
  rate, and by itself when a reopened device does not offer the rate (src/audio/rt_audio_driver.cpp:118-123, as in F2).
- Reproduce: record a loop, change the sample rate in Settings > Audio, Apply: the loop is empty.
- Repair: in `onPrepare`, keep `audio()` and the old rate before allocating, resample linearly and give it to `setAudio`. About 10 lines
  and a test.

## Interface

### U1. The audio page shows "System default" for a chosen device that is away, and Apply forgets the device
- Reference: the device menus of the audio settings name the device that was chosen (page as in F1). The guide does not say what they
  show while it is unplugged.
- Ours: the menus list only the devices present; a saved one that is not there falls back to the first entry, "System default"
  (src/ui/windows.cpp:157). Apply stores what the menus show (src/ui/windows.cpp:161).
- Reproduce: choose an interface, quit, unplug it, start, open Settings > Audio, change only the buffer and press Apply. The saved
  interface is replaced by the default, and plugging it in again changes nothing.
- Repair: add the saved device to each menu as "name (not connected)" when it is not listed. About 4 lines.

## Outcome

All four are true and repaired. The tests pull a simulated device out and put it back; no real interface has been unplugged yet.

- **F1**: while a wanted input is away, the list of devices is read every 3 seconds, and the input is opened when it appears. A device that is
  listed but cannot be opened is not tried again and again, as each try would break up the sound. The banner names the missing input.
- **F2**: when the default device is lost, the sound still moves to another one, but the banner says so for as long as it lasts, and the sound
  returns with the device. Apply in the audio settings means: stay here. Not covered: a system such as PulseAudio may move the stream itself,
  without telling the program.
- **F3**: a loop is converted to the new sample rate and stands still afterwards. The first take of a loop that is just being recorded is lost.
- **U1**: a chosen device that is away stays in the menu as "not connected", and Apply keeps it.

Still open: a layout with other control names leaves mappings unreachable without a word; several patches exported from different sets may leave
the bus returns of those sets behind (not checked); the list above in round 18.

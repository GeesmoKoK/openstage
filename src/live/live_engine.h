// Live engine: plays the concert. Every call is from the control thread; audio runs in the driver's callback.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "model/concert.h"
#include "sonora/audio_driver.h"
#include "sonora/processor.h"

namespace osg {

// Fader position 0..1 <-> gain, for volume and sends: 90/127 = 0 dB, 1 = +6 dB. Mappings and saved values use the position.
inline float posToGain(float v) { return (v * 127 / 90) * (v * 127 / 90); }
inline float gainToPos(float g) { return std::min(1.f, std::sqrt(std::max(0.f, g)) * 90 / 127); }

struct MidiIn { std::string port; uint8_t status = 0, d1 = 0, d2 = 0; };
struct ControlValue { std::string control; float value; };   // normalized 0..1, hardware side
struct LiveSettings {
  OnPatch onPatch = OnPatch::Reset; HwMove hwMove = HwMove::Jump;
  double silencePreviousSec = 8; double tuningCents = 0; bool countIn = false; std::string recordDir; int recordBits = 24, recordOut = 0 /* pair of outputs, 0 = 1 and 2 */;
  bool reload = false;               // the program change of the present patch brings it back as saved
  int programBase = 1;               // how the first program is written
};
struct TunerReading { bool valid = false; float hz = 0, cents = 0; int note = 0; };
struct PlaybackInfo { bool valid = false; double position = 0, length = 0, bar = 0 /* seconds of the file, 0 = not in time with the concert */; std::vector<std::pair<std::string, double>> markers; std::string file; };

class LiveEngine {
 public:
  LiveEngine(); ~LiveEngine();
  // ---- device ----
  bool openAudio(const std::string& driver, const sonora::AudioDeviceConfig&, std::string* error);  // "null" works without hardware
  void closeAudio();
  sonora::IAudioDriver* driver() const;
  void prepareOffline(double sampleRate, int maxBlock);                      // tests: then call render()
  void render(const float* const* in, int nIn, float* const* out, int nOut, int frames);
  // ---- concert ----
  void pluginsFound();                                   // after a scan: plug-ins that were missing are looked for again
  void setConcert(ConcertDoc*);            // not owned; call changed() after editing it
  void changed();                          // structure or values changed: rebuilds what differs, keeps sounding instances
  void selectPatch(const std::string& uid, bool now = false);  // honours defer (unless now) and instant silence
  std::string currentPatch() const;
  std::string pendingPatch() const;        // deferred
  LiveSettings& settings();
  // ---- MIDI: any thread ----
  void midi(const MidiIn&);
  void release(const std::string& port);                                 // the device is gone: what it holds is let go
  void captured(const std::string& strip, int slot, const Bytes& state);  // read from the plug-in just now: must not be loaded into it again
  void captured(const std::string& strip, int slot, const std::map<int, float>& params);
  void settled(const std::string& strip, int slot, int param, float v);   // set by hand: a mapped parameter returns to this
  void midi(const MidiIn&, int64_t timeNs);   // steady clock; offline: from the start of the next render()
  // MIDI for external instruments within a millisecond, on a thread of its own instead of from poll(). nullptr = back to midiOut.
  void setMidiOutDirect(std::function<void(const std::string& port, const uint8_t*, size_t)>);
  void setMidiClockIn(bool on);            // follow incoming clock, start and stop; on by default
  std::function<void(const std::string& port, const uint8_t*, size_t)> midiOut;   // called from poll()
  // ---- screen controls ----
  void setControl(const std::string& control, float value, float velocity = 1);  // user moved it on screen
  float hardwareValue(const std::string& uid) const;                            // where the hardware of a control stands; -1 = not moved yet
  float controlValue(const std::string& control) const;
  std::string controlText(const std::string& control) const;                     // value as text ("-6.0 dB", patch name...)
  std::string controlTarget(const std::string& control) const;                   // parameter name
  void resetControl(const std::string& control);                                 // to the saved value
  bool takeMoved();                                                              // a mapped control changed something since the last call
  void letGo();                                          // the end: closes the audio device and stops what external instruments still play
  void resendPrograms(const std::string& port);          // an external instrument is back: bank and program once more
  void keepValues(const std::vector<Node*>& before = {}, Node* into = nullptr);   // into: a copy of the concert; this one and the engine stay as they are
                                                                                                                     // what mapped controls changed -> concert, before saving
  void saveControls();                                                           // current values -> Mapping::saved
  void perform(Action, float value = 1);                                         // on/off actions: > 0 switches over, 0 = off
  // Learn: the next hardware message, instead of being played. Called from poll().
  void learn(std::function<void(const Assignment&, const MidiIn&)>);
  // ---- strips ----
  std::shared_ptr<sonora::Processor> processor(const std::string& strip, int slot) const;  // slot as in Mapping
  void setStripGain(const std::string&, float gain); void setStripPan(const std::string&, float pan);
  float stripGain(const std::string&) const; float stripPan(const std::string&) const;   // as they are now (CC 7, mappings)
  int fileMissing(const std::string& strip, int slot) const;                    // 1 = its file could not be loaded, 2 = it plays without some samples
  bool feedbackMuted(const std::string&) const;                                  // feedback protection has closed this strip
  void stripMeter(const std::string&, float peak[2]) const;
  bool midiActive(const std::string& device, int channel) const;                 // something came in just now; "" and 0 = any
  std::vector<int> heldNotes(const std::string& keyboard) const;                 // "" = any
  // ---- transport, clock ----
  double tempo() const; void setTempo(double); bool playing() const; double beats() const;
  bool metronomeOn() const; bool masterMute() const; bool recording() const; std::string recordFile() const; std::string lastError() const;
  bool compareOn() const; float cpu() const; void masterMeter(float peak[2]) const;
  void setTuner(bool on, int input = -1);   // -1 = the first audio strip of the patch. What it hears is silent meanwhile.
  std::string tunedStrip() const;           // what the tuner hears, "" = nothing
  bool tunerOn() const; TunerReading tuner() const;
  PlaybackInfo playback(const std::string& strip, int slot) const;
  // Call about 30 times a second: delivers learn, midiOut, patch changes from MIDI, controls that moved.
  void poll();
  std::function<void(const std::string& patch)> onPatchChanged;
  std::function<void(const ControlValue&)> onControl;
  std::function<void(const MidiIn&, bool used)> onMidi;                          // for the monitor
  std::function<void(Action, float)> onUiAction;                                 // tuner window, plug-in window, smart tab
 private:
  struct Impl; std::unique_ptr<Impl> d;
};

}  // namespace osg

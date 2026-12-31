// What the osg.* processors offer beyond parameters. dynamic_cast a sonora::Processor* to these. Control thread.
#pragma once
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "sonora/processor.h"

namespace osg {

struct PlaybackApi {                  // osg.playback; files are set through Slot::file (sonora::dsp::SampleLoadable)
  virtual ~PlaybackApi() = default;
  virtual double position() const = 0;                                    // seconds in the file
  virtual double length() const = 0;
  virtual bool isPlaying() const = 0;
  virtual double barSeconds() const = 0;                                  // of the file; 0 = Sync is off
  virtual std::vector<std::pair<std::string, double>> markers() const = 0;  // name, seconds
  virtual std::string filePath() const = 0;
  virtual void locate(double seconds) = 0;
  virtual void setMarkers(std::vector<std::pair<std::string, double>>) = 0;  // instead of those in the file; kept in the state
};
struct LoopbackApi {                  // osg.loopback
  virtual ~LoopbackApi() = default;
  enum State { Empty, Armed, Recording, Playing, Overdubbing, Stopped };
  virtual State state() const = 0;
  virtual double position() const = 0;                                    // seconds in the loop
  virtual double length() const = 0;
  virtual double barSeconds() const = 0;                                 // 0 = Sync is off
  virtual std::vector<float> peaks() const = 0;                           // of the whole loop, evenly spaced
  virtual double rate() const = 0;
  virtual double takeTempo() = 0;                                        // tempo of a free first take that has just ended, once; else 0
  virtual std::vector<float> audio() const = 0;                          // left, right, ...; empty while it is being recorded
  virtual void setAudio(const std::vector<float>&) = 0;                  // replaces the loop, which then stands still
};
bool saveLoop(const LoopbackApi&, const std::string& file, int bits, std::string* error);
bool loadLoop(LoopbackApi&, const std::string& file, std::string* error);
struct ChordApi {                     // osg.chord in Multi mode: every key has its own chord
  virtual ~ChordApi() = default;
  virtual void setChord(int key, const std::vector<int>& offsets) = 0;    // semitones from the key, at most 8; empty = key silent
  virtual std::vector<int> chord(int key) const = 0;
};
struct ScriptApi {                    // osg.script; the text is also Slot::state (plain UTF-8)
  virtual ~ScriptApi() = default;
  virtual void setScript(const std::string& js) = 0;                      // compiles in the background
  virtual std::string script() const = 0;
  virtual bool compiling() const = 0;
  virtual std::string error() const = 0;                                  // "" = running well
  virtual std::string takeLog() = 0;                                      // what Trace() wrote since the last call
};
struct EditedAware {                  // has a window of its own that changes it
  virtual ~EditedAware() = default;
  virtual bool serviceRestart() { return false; }                        // does what it asked for since the last call; true = another latency
  virtual bool absent() const { return false; }   // looked for once and not found on this computer
  virtual bool takeEdited() = 0;                                         // since the last call
  virtual bool ownsState() const = 0;                                    // false: it is not running, the concert keeps what it has
};
struct OfflineAware {                 // waits for its own worker instead of dropping out
  virtual ~OfflineAware() = default;
  virtual void setOffline(bool) = 0;
};

std::unique_ptr<sonora::Processor> makePlayback();
std::unique_ptr<sonora::Processor> makeLoopback();
std::unique_ptr<sonora::Processor> makeScript();
std::unique_ptr<sonora::Processor> makeArp();
std::unique_ptr<sonora::Processor> makeChord();
std::unique_ptr<sonora::Processor> makeTranspose();
std::unique_ptr<sonora::Processor> makeVelocity();
std::unique_ptr<sonora::Processor> makeNoteRepeat();
std::unique_ptr<sonora::Processor> makeRandom();
std::unique_ptr<sonora::Processor> makeModifier();

}  // namespace osg

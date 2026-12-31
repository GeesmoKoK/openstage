// The open concert with its engine: files, undo, selection, MIDI ports. Every window works through this class.
#pragma once
#include <QElapsedTimer>
#include <QMimeData>
#include <QObject>
#include <QSettings>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <deque>
#include <optional>
#include "live/live_engine.h"
#include "model/concert.h"

namespace osg::ui {

inline QString q(const std::string& s) { return QString::fromStdString(s); }
QStringList audioFiles(const QMimeData*);               // the local audio files that are being dragged
QString dataDir(const QString& sub = {});             // per-user data folder, created

class Session : public QObject {
  Q_OBJECT
 public:
  enum Focus { OnNode, OnStrip, OnControl };
  explicit Session(QObject* parent = nullptr);
  ~Session() override;
  LiveEngine engine;

  ConcertDoc& doc() { return *doc_; }
  Node& root() { return *doc_->root; }
  // ---- files ----
  void create(const QString& templateName);
  bool open(const QString& path, QString* error);
  bool save(const QString& path, QString* error);     // "" = where it is
  QString path() const { return q(doc_->path); }
  QString title() const;
  bool dirty() const { return moved_ || int(undo_.size()) != savedDepth_; }
  QStringList recent() const;
  void autosave();
  struct Recovery { QString file, original; };
  std::optional<Recovery> recoverable() const;        // left by a session that did not end well
  bool recover(QString* error);
  void discardRecovery();
  // ---- undo ----
  // With a key, repeated edits with the same key become one step and views only refresh values (tweaked()); keys that start with '#' never expire.
  void edit(const QString& name, const std::function<void()>& change, const QString& key = {});
  void undo(); void redo();
  QString undoName() const { return undo_.empty() ? QString() : undo_.back().name; }
  QString redoName() const { return redo_.empty() ? QString() : redo_.back().name; }
  // ---- selection ----
  Focus focus() const { return focus_; }
  Node& node();                                       // selected concert, set or patch
  std::vector<Node*> nodePath();                         // root..node()
  std::vector<Node*> livePath();                      // root..sounding patch
  Strip* strip() { return findStrip(root(), strip_); }
  const QStringList& controls() const { return controls_; }
  void selectNode(const std::string& uid);            // a patch also starts to sound
  void selectStrip(const std::string& uid);
  void selectControls(const QStringList&);
  Node* layoutOwner();                                // level whose layout is on screen
  Layout& layout() { return layoutOwner()->layout; }
  // MIDI files that came with somebody else's concert are held back until the user agrees; known by their content.
  struct HeldMidi { QString key, name, port; };   // key = hash of what the file holds
  std::vector<HeldMidi> heldMidiFiles(); void answerMidiFiles(const QStringList& keys, bool send);
  bool sendMidiFile(const Strip&, QString* error = nullptr, bool chosen = false);   // chosen: the user has just picked it
    // at its own tempo, after what is still being sent
  void passSysEx(const std::string& port, const std::vector<uint8_t>&);   // to the external strips that let it through
  ScreenControl* control(const QString& uid);
  QString assignHardware(const QString& control, const Assignment&);   // returns the name of another control that hears the same
  // ---- strips ----
  Node* ownerOf(const std::string& strip);
  Slot* slot(const std::string& strip, int index);    // -1 instrument, 0.. audio FX, 100.. MIDI FX
  void moveSlot(const std::string& from, int slot, const std::string& to, int at, bool copy);   // mappings follow a move
  void shiftSlots(const std::string& strip, int from, int by, int gone = -1000);                // inside an edit: renumber the mappings
  void setParam(const std::string& strip, int slot, int param, float value);
  void setGroupParam(const std::string& strip, int slot, int param, float value);   // also in the playbacks or loopbacks of the same group
  void setGain(const std::string& strip, float gain);
  void setPan(const std::string& strip, float pan);
  void setMaster(float gain);
  float master();
  void touch(const Mapping& m) { emit touched(m); }
  QString mappingName(const Mapping&);
  void newState(const std::string& strip, int slot, Bytes state);   // what a plug-in holds now, also for the steps of undo made while it held the same
  void captureStates();                               // hosted plug-ins -> document
  void captureAll() { captureStates(); std::vector<Node*> v; for (auto* l : {&undo_, &redo_}) for (auto& i : *l) v.push_back(i.doc->root.get()); engine.keepValues(v); }   // and what mapped controls changed: before copying or writing
  void selectNodes(const QStringList&);               // all that are selected in the list; node() is the one shown
  std::vector<Node*> alsoSelected();                  // the others
  int channelsUsed(bool out);                         // highest hardware channel of any strip
  // ---- device ----
  bool openAudio(QString* error);        // with the devices of the settings; "System default" is what the system says now
  QString audioNote();                   // sound works, but not with the device that is wanted
  QString audioProblem() const { return audioProblem_; }   // empty = sound works; the session keeps trying to open the device
  bool onStage = false;                               // nothing is saved by itself meanwhile
  void openMidi();
  QStringList midiInputs() const, midiOutputs() const;
  QString slotProblem(const std::string& strip, int slot);     // why a VST3 plug-in is silent; empty = it plays
  QString missing(const QStringList& inputs);                  // what the live patch needs and this computer does not have
  void loadSettings(); void storeSettings();
  static bool headless();
  struct MidiLine { qint64 ms; MidiIn msg; bool used; };
  std::deque<MidiLine> midiLog;                       // newest last
  uint64_t midiTotal = 0;                             // ever received
  qint64 now() const { return clock_.elapsed(); }
  qint64 lastMidi = -10000;

 signals:
  void changed();                                     // structure: rebuild
  void tweaked();                                     // values: refresh
  void selectionChanged(); void nodesChanged();
  void liveChanged();                                 // another patch sounds
  void fileChanged(); void midiFilesHeld();
  void touched(const osg::Mapping&);                  // the user moved a parameter; for learning
  void uiAction(int action, float value);
  void tick();                                        // 30 a second

 private:
  void adopt(std::unique_ptr<ConcertDoc>, bool asSaved);
  void step(bool back);
  void afterChange(bool structure);
  void addRecent(const QString&);
  void checkSelection();
  struct Item { QString name, key; std::unique_ptr<ConcertDoc> doc; size_t size; };
  std::unique_ptr<ConcertDoc> doc_;
  std::vector<Item> undo_, redo_;
  int savedDepth_ = 0;
  QElapsedTimer clock_; qint64 lastEdit_ = 0;
  Focus focus_ = OnNode;
  std::string node_, strip_; QStringList controls_;
  QTimer tick_, auto_, ports_;
  std::unique_ptr<sonora::IMidiDriver> midi_;
  struct Due { double at; std::string port; std::vector<uint8_t> data; };
  std::deque<Due> toSend_; size_t sendBytes_ = 0; QStringList off_, declined_; std::map<std::string, std::string> placed_;   // see writeConcert
  QTimer sender_; QStringList entered_; void sendDue(); void dropSending(); void sendFiles();
  QStringList inputs_, outputs_;
  QStringList nodes_; int askedIn_ = 0, askedOut_ = 0; bool channelsLook_ = true, moved_ = false, audioWanted_ = false; QString autosaved_;   // file of this run, empty = none
  QString audioProblem_; qint64 audioRetry_ = 0;
  bool reopenAudio(QString* error);
  void watchAudio();
  struct Device { QString id, name; };   // [0] output, [1] input
  Device home_[2], wanted_[2]; QStringList absent_; qint64 deviceLook_ = 0;   // home_: the default device that was lost
  bool waits(int k) const;
  QStringList away();
};

QString actionName(Action);
QString paramName(StripParam);
QString controlTypeName(ControlType);

}  // namespace osg::ui
Q_DECLARE_METATYPE(osg::Mapping)

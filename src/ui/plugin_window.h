// Window of one plug-in: generic controls for the built-in processors, the native editor for VST3; bypass and presets for both.
#pragma once
#include <QJsonObject>
#include <QPointer>
#include <QWidget>
#include "look.h"
#include "session.h"

class QComboBox; class QLabel; class QPlainTextEdit;
namespace tram { class PluginEditor; }
namespace osg::ui {

class PluginWindow : public QWidget {
  Q_OBJECT
 public:
  PluginWindow(Session&, const QString& strip, int slot, QWidget* parent);
  ~PluginWindow() override;
  void turn(int param, float v);
  QJsonObject settings(); void apply(const QJsonObject& settings, const QString& title);   // what a preset holds
  bool savePreset(const QString& name); void loadPreset(const QString& name); QStringList presets() const; void openPresetFile(const QString& path);
  void loadFile(const QString& path);
 protected:
  void dragEnterEvent(QDragEnterEvent*) override; void dropEvent(QDropEvent*) override;
 public:
  bool matches(const QString& strip, int slot) const { return strip_ == strip && slot_ == slot; }
  bool alive() const;                    // the slot still holds the same processor
  void nativeEditor();
 private:
  void build(); void refresh(); QString presetDir() const;
  QWidget* paramWidget(const sonora::ParamInfo&, const QString& shown, bool drawbar);
  Session& s_; const QString strip_; const int slot_; std::string id_;
  std::shared_ptr<sonora::Processor> proc_;
  std::vector<std::function<void()>> live_; QComboBox* preset_; QLabel* file_ = nullptr; QToolButton* power_; QPointer<tram::PluginEditor> native_; QPlainTextEdit* log_ = nullptr;
};
QStringList valueNames(const std::string& id, const std::string& param);   // of stepped parameters, empty when they are plain numbers
QString valueText(const std::string& id, const sonora::ParamInfo&, float v);

}  // namespace osg::ui

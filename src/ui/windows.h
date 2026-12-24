// Smaller windows: tuner, MIDI monitor, settings, about.
#pragma once
#include <QDialog>
#include <QWidget>
#include "look.h"
#include "session.h"

class QTableView; class QLineEdit; class QComboBox; class QPushButton; class QLabel; class QTabWidget;
namespace osg::ui {

class TunerWindow : public QWidget {
  Q_OBJECT
 public:
  explicit TunerWindow(Session&, QWidget* parent);
  void showReading(const TunerReading&);
 protected:
  void paintEvent(QPaintEvent*) override; void showEvent(QShowEvent*) override; void hideEvent(QHideEvent*) override; void keyPressEvent(QKeyEvent*) override;
 private:
  Session& s_; TunerReading r_; QComboBox* input_; float shown_ = 0;
};

class MidiMonitor : public QWidget {
  Q_OBJECT
 public:
  explicit MidiMonitor(Session&, QWidget* parent);
  QTableView* table; QLineEdit* find; QComboBox* kind; QPushButton* pause;
  bool exportTo(const QString& file) const; int rows() const;
  static QString describe(const MidiIn&);
 private:
  class Model; class Filter;
  Model* model_; Filter* filter_; Session& s_;
};

class SettingsDialog : public QDialog {
  Q_OBJECT
 public:
  explicit SettingsDialog(Session&, QWidget* parent);
  QTabWidget* tabs;
 signals:
  void viewChanged();
 private:
  void audioPage(); void midiPage();
  Session& s_;
};
void showAbout(QWidget* parent);

}  // namespace osg::ui

// Compact property forms bound to model fields. The object is looked up on every change, so undo can replace the document at any time.
#pragma once
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include "look.h"
#include "session.h"

namespace osg::ui {

QFormLayout* formColumn(QWidget* parent, QBoxLayout* into, const QString& title, int width = 250);   // a titled column in a tab page

template <class T> class Form {
 public:
  using Get = std::function<T*()>;
  Form(Session& s, QFormLayout* l, QString key, Get get) : s_(&s), l_(l), key_(std::move(key)), get_(std::move(get)) {}

  std::function<std::vector<T*>()> others;   // changed together with the one shown; set it before the fields

  QSpinBox* num(const QString& label, int T::*f, int lo, int hi, const QString& lowest = {}, const QString& suffix = {}) {
    auto* w = new QSpinBox; w->setRange(lo, hi); w->setSpecialValueText(lowest); w->setSuffix(suffix); w->setValue(now()->*f); w->setMaximumWidth(130);
    QObject::connect(w, &QSpinBox::valueChanged, w, set<int>(label, [f](T& t, int v) { t.*f = v; }, true)); return put(label, w);
  }
  QSpinBox* note(const QString& label, int T::*f) {
    struct N : QSpinBox { QString textFromValue(int v) const override { return noteName(v); } QValidator::State validate(QString&, int&) const override { return QValidator::Acceptable; }
      int valueFromText(const QString& t) const override { for (int i = 0; i < 128; ++i) if (!noteName(i).compare(t.trimmed(), Qt::CaseInsensitive)) return i; bool ok; const int n = t.toInt(&ok); return ok ? n : value(); } };
    auto* w = new N; w->setRange(0, 127); w->setValue(now()->*f); w->setMaximumWidth(130);
    QObject::connect(w, &QSpinBox::valueChanged, w, set<int>(label, [f](T& t, int v) { t.*f = v; }, true)); return put(label, w);
  }
  template <class F> QDoubleSpinBox* real(const QString& label, F T::*f, double lo, double hi, double step, const QString& suffix = {}, double shown = 1, int decimals = 2) {
    auto* w = new QDoubleSpinBox; w->setDecimals(decimals); w->setRange(lo, hi); w->setSingleStep(step); w->setSuffix(suffix); w->setValue(now()->*f * shown); w->setMaximumWidth(130);
    QObject::connect(w, &QDoubleSpinBox::valueChanged, w, set<double>(label, [f, shown](T& t, double v) { t.*f = F(v / shown); }, true)); return put(label, w);
  }
  QCheckBox* check(const QString& label, bool T::*f, bool inverted = false) {
    auto* w = new QCheckBox(label); w->setChecked((now()->*f) != inverted);
    QObject::connect(w, &QCheckBox::toggled, w, set<bool>(label, [f, inverted](T& t, bool v) { t.*f = v != inverted; }, false)); return put({}, w, label);
  }
  QLineEdit* text(const QString& label, std::string T::*f, const QString& hint = {}) {
    auto* w = new QLineEdit(q(now()->*f)); w->setPlaceholderText(hint);
    QObject::connect(w, &QLineEdit::textEdited, w, set<QString>(label, [f](T& t, const QString& v) { t.*f = v.toStdString(); }, true)); return put(label, w);
  }
  template <class E> QComboBox* pick(const QString& label, E T::*f, const QStringList& names, int first = 0) {
    auto* w = new QComboBox; w->addItems(names); w->setCurrentIndex(int(now()->*f) - first); w->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon); w->setMinimumContentsLength(9);
    QObject::connect(w, &QComboBox::activated, w, set<int>(label, [f, first](T& t, int i) { t.*f = E(i + first); }, false)); return put(label, w);
  }
  QComboBox* choice(const QString& label, std::string T::*f, const QStringList& names, const QString& none) {   // names as stored; keeps an absent one visible
    auto* w = new QComboBox; w->addItem(none); w->addItems(names); w->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon); w->setMinimumContentsLength(9);
    const QString cur = q(now()->*f); int i = cur.isEmpty() ? 0 : names.indexOf(cur) + 1; if (!cur.isEmpty() && !i) { w->addItem(cur); i = w->count() - 1; } w->setCurrentIndex(i);
    QObject::connect(w, &QComboBox::activated, w, [w, fn = set<QString>(label, [f](T& t, const QString& v) { t.*f = v.toStdString(); }, false)](int k) { fn(k ? w->itemText(k) : QString()); }); return put(label, w);
  }
  QToolButton* color(const QString& label, int T::*f) { auto* w = colorButton(now()->*f, label, set<int>(label, [f](T& t, int v) { t.*f = v; }, false)); return put(label, w); }
  QToolButton* figure(const QString& label, std::string T::*f) { auto* w = iconButton(q(now()->*f), label, set<QString>(label, [f](T& t, const QString& v) { t.*f = v.toStdString(); }, false)); return put(label, w); }
  template <class W> W* put(const QString& label, W* w, const QString& name = {}) {
    w->setObjectName(key_ + ":" + (label.isEmpty() ? name : label)); w->setAccessibleName(label.isEmpty() ? name : label);
    if (label.isEmpty()) l_->addRow(w); else l_->addRow(label, w);
    return w;
  }
  template <class V> std::function<void(V)> set(const QString& label, std::function<void(T&, V)> fn, bool continuous) {
    return [s = s_, get = get_, others = others, label, fn, continuous, key = key_ + ":" + label](V v) { if (get()) s->edit(QObject::tr("Change %1").arg(label.toLower()), [&] { if (T* t = get()) fn(*t, v); if (others) for (T* t : others()) fn(*t, v); }, continuous ? key : QString()); };
  }
  T* now() const { static T none{}; T* t = get_(); return t ? t : &none; }
 private:
  Session* s_; QFormLayout* l_; QString key_; Get get_;
};

}  // namespace osg::ui

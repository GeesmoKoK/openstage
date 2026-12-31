#include "single.h"
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QThread>
#include <QTimer>

namespace osg::ui {

Single::Result Single::start(const QString& file, int waitMs) {
  const QString ask = dir_ + "/open-request";
  lock_ = std::make_unique<QLockFile>(dir_ + "/running.lock"); lock_->setStaleLockTime(0);   // only a copy that is gone leaves a stale one
  if (lock_->tryLock(0)) { QFile::remove(ask); return First; }
  if (lock_->error() != QLockFile::LockFailedError) return First;   // a folder without locks must not keep the program from starting
  { QSaveFile f(ask); if (!f.open(QIODevice::WriteOnly)) return Silent; if (!file.isEmpty()) f.write(QFileInfo(file).absoluteFilePath().toUtf8()); if (!f.commit()) return Silent; }
  QElapsedTimer t; t.start(); while (QFile::exists(ask)) { if (t.elapsed() > waitMs) { QFile::remove(ask); return Silent; } QThread::msleep(50); }
  return Handed;
}
void Single::listen(std::function<void(const QString&)> fn) {   // ponytail: a file looked for three times a second; a local socket would need another Qt library
  auto* t = new QTimer(this); t->start(300);
  connect(t, &QTimer::timeout, this, [this, fn] { QFile f(dir_ + "/open-request"); if (!f.exists() || !f.open(QIODevice::ReadOnly)) return; const auto file = QString::fromUtf8(f.read(1 << 16)); f.close(); if (f.remove()) fn(file); });
}

}  // namespace osg::ui

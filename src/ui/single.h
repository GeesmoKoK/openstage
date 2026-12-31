// One running copy per user: a second start hands its concert to the first and ends.
#pragma once
#include <QLockFile>
#include <QObject>
#include <functional>
#include <memory>

namespace osg::ui {

class Single : public QObject {
 public:
  enum Result { First, Handed, Silent };                 // Silent: another copy runs but does not answer
  explicit Single(const QString& folder) : dir_(folder) {}
  Result start(const QString& file, int waitMs = 4000);
  void listen(std::function<void(const QString& file)>);  // the first copy: called for each later start, "" = no concert
 private:
  const QString dir_; std::unique_ptr<QLockFile> lock_;
};

}  // namespace osg::ui

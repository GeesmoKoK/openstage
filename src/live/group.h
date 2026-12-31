// Playbacks and loopbacks in the same group start, stop and jump together, and starting one group stops the others.
#pragma once
#include <array>
#include <atomic>
#include <thread>

namespace osg {

class GroupMember {
 public:
  enum What { Play, Record, Jump, Step, Cycle, Fade, Reverse, Undo };
  GroupMember() { for (auto& s : all()) { GroupMember* none = nullptr; if (s.compare_exchange_strong(none, this)) return; } }   // ponytail: 512 at once; one more plays alone
  GroupMember(const GroupMember&) = delete;
 protected:
  ~GroupMember() { leave(); }
  void leave() { for (auto& s : all()) { GroupMember* me = this; if (s.compare_exchange_strong(me, nullptr)) break; } while (senders()) std::this_thread::yield(); }   // first thing in the destructor of the member
  std::atomic<int> group_{0};   // 0 = none
  // Any thread; only atomics are touched.
  void tell(What w, double v) {
    const int g = group_; if (!g) return;
    ++senders();
    for (auto& s : all()) if (auto* m = s.load(); m && m != this) { const int k = m->group_; if (k == g) m->told(w, v); else if (k && (w == Play || w == Record) && v > 0) m->told(Play, 0); }
    --senders();
  }
  virtual void told(What, double) = 0;
 private:
  static std::array<std::atomic<GroupMember*>, 512>& all() { static std::array<std::atomic<GroupMember*>, 512> s{}; return s; }
  static std::atomic<int>& senders() { static std::atomic<int> n{0}; return n; }
};

}  // namespace osg

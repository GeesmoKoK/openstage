// Lock-free queues between the audio thread and the others. Fixed size, no allocation after construction.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace osg {

inline std::filesystem::path fsPath(const std::string& utf8) { return std::u8string(utf8.begin(), utf8.end()); }

// Many writers, one reader (bounded queue with a sequence number per cell).
template <class T, size_t N> class MpscQueue {
  static_assert((N & (N - 1)) == 0);
  struct Cell { std::atomic<size_t> seq; T v; };
  std::unique_ptr<Cell[]> c_{new Cell[N]};
  alignas(64) std::atomic<size_t> w_{0};
  alignas(64) size_t r_ = 0;
 public:
  MpscQueue() { for (size_t i = 0; i < N; ++i) c_[i].seq.store(i, std::memory_order_relaxed); }
  bool push(const T& v) {
    size_t p = w_.load(std::memory_order_relaxed);
    for (;;) {
      Cell& c = c_[p & (N - 1)];
      const auto d = (std::ptrdiff_t)(c.seq.load(std::memory_order_acquire) - p);
      if (d == 0) { if (w_.compare_exchange_weak(p, p + 1, std::memory_order_relaxed)) { c.v = v; c.seq.store(p + 1, std::memory_order_release); return true; } }
      else if (d < 0) return false;  // full
      else p = w_.load(std::memory_order_relaxed);
    }
  }
  bool pop(T& v) {
    Cell& c = c_[r_ & (N - 1)];
    if (c.seq.load(std::memory_order_acquire) != r_ + 1) return false;
    v = c.v; c.seq.store(r_ + N, std::memory_order_release); ++r_;
    return true;
  }
};

// One writer, one reader.
template <class T, size_t N> class Ring {
  static_assert((N & (N - 1)) == 0);
  std::unique_ptr<T[]> b_{new T[N]()};
  alignas(64) std::atomic<size_t> w_{0};
  alignas(64) std::atomic<size_t> r_{0};
 public:
  bool push(const T& v) {
    const size_t w = w_.load(std::memory_order_relaxed);
    if (w - r_.load(std::memory_order_acquire) >= N) return false;
    b_[w & (N - 1)] = v; w_.store(w + 1, std::memory_order_release);
    return true;
  }
  bool pop(T& v) {
    const size_t r = r_.load(std::memory_order_relaxed);
    if (r == w_.load(std::memory_order_acquire)) return false;
    v = b_[r & (N - 1)]; r_.store(r + 1, std::memory_order_release);
    return true;
  }
  bool empty() const { return r_.load(std::memory_order_acquire) == w_.load(std::memory_order_acquire); }
};

}  // namespace osg

#ifndef INCLUDE_MICROBE_H
#define INCLUDE_MICROBE_H

#include <memory>
#include <stddef.h>
#include <stdint.h>

#define MICROBE(name)                                                          \
  static void benchmark_##name();                                              \
  static ::microbe::BenchmarkRegistrar benchmark_registrar_##name{             \
      #name, &benchmark_##name};                                               \
  void benchmark_##name()

#define MICROBE_MAIN()                                                         \
  int main(int argc, char **argv) { return ::microbe::runMain(argc, argv); }   \
  int main(int argc, char **argv)

namespace microbe {
template <typename T> void doNotOptimize(T &&value) {
#if defined(__GNUC__) || defined(__clang__)
  asm volatile("" : : "g"(std::addressof(value)) : "memory");
#else
  auto *volatile address = std::addressof(value);
  (void)address;
#endif
}

namespace detail {
class Current {
public:
  using Clock = int64_t (*)();

  explicit Current(Clock now);
  ~Current();

  struct Measurement {
    size_t iterations;
    bool complete;
  };

  Measurement measure(void (*fn)(), int64_t &sample);

  bool beginIteration() {
    // A nested loop is already inside the outer iteration's timed region.
    if (timing_) {
      return false;
    }
    timing_ = true;
    return true;
  }

  int64_t now() const { return now_(); }

  void endIteration(int64_t start) {
    const auto end = now_();
    *sample_ += end - start;
    ++iterations_;
    timing_ = false;
  }

#if defined(__GNUC__) || defined(__clang__)
  [[gnu::returns_nonnull]]
#endif
  static Current *get();

private:
  static thread_local Current *current_;
  const Clock now_;
  int64_t *sample_ = nullptr;
  size_t iterations_ = 0;
  bool timing_ = false;
};

void emptyBenchmark();
}

// Each benchmark invocation runs one iteration of each loop.
class loop {
public:
  class Iterator {
  public:
    struct Nothing {};

    Iterator() = default;
    explicit Iterator(uint64_t count) : iter_{count} {}

    // An iterator copy carries its position. The original closes its sample.
    Iterator(const Iterator &other) : iter_{other.iter_}, state_{other.state_} {}
    Iterator &operator=(const Iterator &other) {
      iter_ = other.iter_;
      state_ = other.state_;
      return *this;
    }

    bool operator!=(const Iterator &that) const { return iter_ != that.iter_; }

    // The transition to the next iteration closes the current sample,
    // including the final advance to end().
    Iterator &operator++() {
      if (timedState_) {
        timedState_->endIteration(start_);
        timedState_ = nullptr;
      }
      ++iter_;
      return *this;
    }

    Nothing operator*() {
      auto *state = state_ ? state_ : detail::Current::get();
      if (state->beginIteration()) {
        timedState_ = state;
        start_ = state->now();
      }
      return Nothing{};
    }

  private:
    friend class loop;

    Iterator(detail::Current *state, uint64_t count)
        : iter_{count}, state_{state} {}

    uint64_t iter_ = 0;
    detail::Current *state_ = nullptr;
    detail::Current *timedState_ = nullptr;
    int64_t start_ = 0;
  };

  loop() : state_{detail::Current::get()} {}

  Iterator begin() const { return Iterator{state_, 0}; }
  // In C++17, this can have a different type.
  Iterator end() const { return Iterator{state_, 1}; }

private:
  loop(const loop &) = delete;
  loop &operator=(const loop &) = delete;

  detail::Current *state_;
};

class BenchmarkRegistrar {
public:
  BenchmarkRegistrar(const char *name, void (*fn)());
};

int runMain(int argc, char **argv);

} // namespace microbe

#endif

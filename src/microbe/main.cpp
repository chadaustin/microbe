#include "microbe.h"

#include "microbe/port.h"
#include "microbe/timer.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <inttypes.h>
#include <iterator>
#include <stdio.h>
#include <vector>

namespace {
[[noreturn]] void fatal(const char* msg) {
  fprintf(stderr, "fatal error: %s\n", msg);
  fflush(stderr);
  abort();
}
} // namespace

namespace microbe::detail {
Current::Current(Clock now) : now_(now) {
  if (current_) {
    fatal("a benchmark is already running on this thread");
  }
  current_ = this;
}

Current::~Current() { current_ = nullptr; }

MICROBE_NOINLINE Current::Measurement
Current::measure(void (*fn)(), int64_t &sample) {
  sample_ = &sample;
  sample = 0;
  iterations_ = 0;
  fn();
  const bool complete = !timing_;
  timing_ = false;
  return {iterations_, complete};
}

MICROBE_NOINLINE Current *Current::get() {
  if (!current_) {
    fatal("benchmark loop used outside of a benchmark");
  }
  return current_;
}

thread_local Current *Current::current_ = nullptr;

MICROBE_NOINLINE void emptyBenchmark() {
  for ([[maybe_unused]] auto _ : loop()) {
  }
}
} // namespace microbe::detail

namespace {
using microbe::detail::Current;
using microbe::detail::emptyBenchmark;

// Start with a small sample so clear results finish quickly. Keep measuring
// one iteration at a time and double the sample count at each confidence check
// until the result is resolved or the final checkpoint is reached.
constexpr size_t checkpoints[] = {16,  32,  64,   128,  256,
                                  512, 1024, 2048, 4096};

struct Estimate {
  double median;
  int64_t lower;
  int64_t upper;
};

Estimate estimateMedian(std::vector<int64_t> &samples) {
  std::sort(samples.begin(), samples.end());
  const auto count = samples.size();
  const auto middle = count / 2;

  // For independent samples, counts on either side of the true median obey
  // Hoeffding's inequality. Divide the error budget across the two tails and
  // all checkpoints so the interval can be used to decide when to stop.
  constexpr double tailRisk = 0.05 / (2 * std::size(checkpoints));
  const auto margin = std::sqrt(count * std::log(1 / tailRisk) / 2);
  const auto rank = static_cast<size_t>(middle - margin);

  return {0.5 * samples[middle - 1] + 0.5 * samples[middle], samples[rank],
          samples[count - 1 - rank]};
}

struct Benchmark {
  const char *name;
  void (*fn)();

  void run(const microbe::Timer &timer) const {
    Current current(timer.now);
    const bool measuringReference = fn == emptyBenchmark;
    std::vector<int64_t> samples;
    std::vector<int64_t> overhead;
    Estimate estimate{};

    for (const auto checkpoint : checkpoints) {
      const auto first = samples.size();
      samples.resize(checkpoint);
      overhead.resize(checkpoint);
      for (size_t i = first; i < checkpoint; ++i) {
        // Alternate which loop runs first to reduce measurement order effects.
        const bool calibrateFirst = !measuringReference && i % 2 == 0;
        if (calibrateFirst) {
          current.measure(emptyBenchmark, overhead[i]);
        }
        const auto measurement = current.measure(fn, samples[i]);
        if (!measurement.complete) {
          puts("  inconclusive (timed iteration exited before advancing)");
          return;
        }
        if (measurement.iterations == 0) {
          puts("  inconclusive (no timed iterations)");
          return;
        }

        if (measuringReference) {
          overhead[i] = samples[i];
          continue;
        }

        // Pair each timed loop body with an empty loop using the same timer.
        for (size_t j = calibrateFirst; j < measurement.iterations; ++j) {
          int64_t elapsed;
          current.measure(emptyBenchmark, elapsed);
          overhead[i] += elapsed;
        }
      }

      for (size_t i = first; i < checkpoint; ++i) {
        samples[i] -= overhead[i];
      }
      estimate = estimateMedian(samples);
      if (estimate.lower > 0) {
        break;
      }
    }

    printf("  median %.1f ns, 95%% confidence interval [%" PRId64 ", %" PRId64
           "] ns, %zu samples (%s)\n",
           estimate.median, estimate.lower, estimate.upper, samples.size(),
           estimate.lower > 0 ? "above clock overhead" : "inconclusive");
  }
};

std::vector<Benchmark> &accessBenchmarks() {
  static std::vector<Benchmark> benchmarks;
  return benchmarks;
}
} // namespace

namespace microbe {

BenchmarkRegistrar::BenchmarkRegistrar(const char *name, void (*fn)()) {
  accessBenchmarks().push_back(Benchmark{name, fn});
}

int runMain(int, char **) {
  const auto timer = selectTimer();

  for (const auto &bm : accessBenchmarks()) {
    printf("Running %s\n", bm.name);
    bm.run(timer);
  }
  return 0;
}

} // namespace microbe

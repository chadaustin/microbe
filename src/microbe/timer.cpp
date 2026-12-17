#include "microbe/timer.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <inttypes.h>
#include <limits>
#include <stdio.h>
#include <time.h>

#include <sched.h>

#include "microbe/port.h"

namespace {

int64_t std_steady_clock() {
  using namespace std::chrono;
  return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch())
      .count();
}

int64_t std_high_resolution_clock() {
  using namespace std::chrono;
  return duration_cast<nanoseconds>(
             high_resolution_clock::now().time_since_epoch())
      .count();
}

int64_t unix_monotonic_clock() {
  timespec ts;
  int res = clock_gettime(CLOCK_MONOTONIC, &ts);
  if (MICROBE_UNLIKELY(res)) {
    perror("clock_gettime(CLOCK_MONOTONIC) failed");
    abort();
  }
  return 1000000000ll * ts.tv_sec + ts.tv_nsec;
}

int64_t unix_monotonic_clock_raw() {
  timespec ts;
  int res = clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
  if (MICROBE_UNLIKELY(res)) {
    perror("clock_gettime(CLOCK_MONOTONIC_RAW) failed");
    abort();
  }
  return 1000000000ll * ts.tv_sec + ts.tv_nsec;
}

// TODO: QueryPerformanceCounter

struct Candidate {
  microbe::Timer timer;
  bool steady;
};

constexpr Candidate gTimers[] = {
    {{"std_steady_clock", std_steady_clock}, true},
    {{"std_high_resolution_clock", std_high_resolution_clock},
     std::chrono::high_resolution_clock::is_steady},
    {{"unix_monotonic_clock", unix_monotonic_clock}, true},
    {{"unix_monotonic_clock_raw", unix_monotonic_clock_raw}, true},
};

int64_t evaluateTimer(const Candidate &candidate) {
  const auto &timer = candidate.timer;
  printf("evaluating timer: %s\n", timer.name);

  // A clock can be cheap to read and still have coarse resolution. For
  // example, 10,000 identical readings span about a microsecond even at one
  // read per cycle on a 10 GHz CPU. A zero median between adjacent readings
  // disqualifies a candidate for timing individual iterations.
  constexpr size_t N = 10000;
  constexpr int64_t Limit =
      1000000000ll; // Spend no longer than one second evaluating the timer.
  int64_t times[N];
  int64_t *out = times;
  do {
    static_assert(N % 8 == 0);
    out[0] = timer.now();
    out[1] = timer.now();
    out[2] = timer.now();
    out[3] = timer.now();
    out[4] = timer.now();
    out[5] = timer.now();
    out[6] = timer.now();
    out[7] = timer.now();
    out += 8;
  } while (out < times + N && out[-1] < times[0] + Limit);
  size_t count = out - times;

  bool monotonic = true;
  for (size_t i = 1; i < count; ++i) {
    if (times[i] < times[i - 1]) {
      monotonic = false;
      break;
    }
  }

  int64_t durations[N - 1];
  for (size_t i = 0; i < count - 1; ++i) {
    durations[i] = times[i + 1] - times[i];
  }
  std::sort(durations, durations + count - 1);
  auto minimum = durations[0];
  auto median = durations[(count - 1) / 2];

  printf("  evaluated %zu in %" PRId64 " ns\n", count,
         times[count - 1] - times[0]);
  printf("  minimum: %" PRId64 " ns\n", minimum);
  printf("  median: %" PRId64 " ns\n", median);
  printf("  monotonic? %s\n", monotonic ? "yes" : "no");
  return candidate.steady && monotonic ? median : 0;
}

struct AffinityScope {
  AffinityScope() {
    if (-1 ==
        sched_getaffinity(0, sizeof(previous_cpu_set_), &previous_cpu_set_)) {
      perror("sched_getaffinity failed");
      abort();
    }

    // TODO: read sysfs /sys/devices/system/cpu/kernel_max to dynamically
    // determine maximum number of CPUs supported by kernel For now, assume
    // cpu_set_t is big enough.
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);

    // Assume the CPU currently scheduled is appropriate, since it was chosen to
    // run the process until now.
    int cpu = sched_getcpu();
    if (-1 == cpu) {
      perror("sched_getcpu failed");
      abort();
    }
    CPU_SET(cpu, &cpuset);

    if (-1 == sched_setaffinity(0, sizeof(cpuset), &cpuset)) {
      perror("sched_setaffinity failed");
      abort();
    }
  }

  ~AffinityScope() {
    if (-1 ==
        sched_setaffinity(0, sizeof(previous_cpu_set_), &previous_cpu_set_)) {
      perror("sched_setaffinity failed");
      abort();
    }
  }

  cpu_set_t previous_cpu_set_;
};

} // namespace

namespace microbe {

Timer selectTimer() {
  AffinityScope scope;

  const Timer *selected = nullptr;
  int64_t bestMedian = std::numeric_limits<int64_t>::max();
  for (const auto &candidate : gTimers) {
    auto median = evaluateTimer(candidate);
    if (median > 0 && median < bestMedian) {
      selected = &candidate.timer;
      bestMedian = median;
    }
  }
  if (!selected) {
    fputs("fatal error: no suitable steady timer\n", stderr);
    abort();
  }
  printf("selected timer: %s\n", selected->name);
  return *selected;
}

} // namespace microbe

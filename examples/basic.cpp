#include <microbe.h>

#include <string>

using namespace microbe;

namespace {
// Report the empty loop that defines the clock-overhead reference.
const BenchmarkRegistrar noOp{"no_op", detail::emptyBenchmark};
}

MICROBE(std_string_allocation) {
  for ([[maybe_unused]] auto _ : loop()) {
    doNotOptimize(std::string(4096, 'x'));
  }
}

MICROBE_MAIN();

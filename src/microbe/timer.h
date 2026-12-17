#pragma once

#include <stdint.h>

namespace microbe {

struct Timer {
  const char *name;
  int64_t (*now)(); // Nanoseconds from the timer's epoch.
};

Timer selectTimer();

}

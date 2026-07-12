#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <vector>

#include "event.h"
#include "io/executor.h"
#include "time_utils.h"
#include "units/time_delta.h"
#include "units/timestamp.h"

namespace {

int64_t Percentile(std::vector<int64_t> values, size_t percentile) {
  std::sort(values.begin(), values.end());
  const size_t index = (values.size() - 1) * percentile / 100;
  return values[index];
}

bool RunBenchmark(const char* mode,
                  bool enable_high_resolution_timer,
                  int samples,
                  const std::vector<int64_t>& requested_delays_us) {
  base::Executor executor(mode, base::ThreadPriority::kHigh,
                          enable_high_resolution_timer);
  bool observed_early_task = false;

  std::cout << "\nmode=" << mode << '\n';
  std::cout << "requested_us samples p50_late_us p60_late_us p70_late_us "
               "p80_late_us p90_late_us p95_late_us p99_late_us "
               "max_late_us early\n";

  for (int64_t requested_us : requested_delays_us) {
    std::vector<int64_t> lateness;
    lateness.reserve(samples);
    int early = 0;

    for (int i = 0; i < samples; ++i) {
      base::Event done;
      const base::Timestamp deadline =
          base::CurrentTimestamp() + base::TimeDelta::Micros(requested_us);
      executor.PostDelayedTask(
          [&] {
            const int64_t late_us =
                (base::CurrentTimestamp() - deadline).us();
            if (late_us < 0) {
              ++early;
              observed_early_task = true;
            }
            lateness.push_back(std::max<int64_t>(0, late_us));
            done.Set();
          },
          base::TimeDelta::Micros(requested_us));
      if (!done.Wait(base::TimeDelta::Seconds(2))) {
        std::cerr << "Timed out waiting for a delayed task\n";
        executor.Stop();
        return true;
      }
    }

    std::cout << requested_us << ' ' << samples << ' '
              << Percentile(lateness, 50) << ' '
              << Percentile(lateness, 60) << ' '
              << Percentile(lateness, 70) << ' '
              << Percentile(lateness, 80) << ' '
              << Percentile(lateness, 90) << ' '
              << Percentile(lateness, 95) << ' '
              << Percentile(lateness, 99) << ' '
              << *std::max_element(lateness.begin(), lateness.end()) << ' '
              << early << '\n';
  }

  executor.Stop();
  return observed_early_task;
}

}  // namespace

int main(int argc, char** argv) {
  constexpr int kMinimumSamples = 1000;
  int samples = kMinimumSamples;
  if (argc == 2)
    samples = std::max(kMinimumSamples, std::atoi(argv[1]));

  std::vector<int64_t> requested_delays_us;
  for (int64_t delay_us = 100; delay_us <= 2000; delay_us += 100)
    requested_delays_us.push_back(delay_us);

  const bool legacy_failed =
      RunBenchmark("legacy-millisecond", false, samples, requested_delays_us);
  const bool high_resolution_failed =
      RunBenchmark("high-resolution", true, samples, requested_delays_us);
  return legacy_failed || high_resolution_failed ? 1 : 0;
}

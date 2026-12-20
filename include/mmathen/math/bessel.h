#pragma once

#include <cmath>
#include <mutex>

namespace mmathen::cylindrical {

// Some standard library implementations evaluate Bessel series via lgamma,
// which writes the process-wide signgam variable. All three functions must
// share one lock, including across translation units. These calls prepare
// modes and spectra on workers, outside the real-time audio callback.
inline std::mutex evaluationMutex;

[[nodiscard]] inline double j(double order, double x) {
  std::lock_guard lock(evaluationMutex);
  return std::cyl_bessel_j(order, x);
}

[[nodiscard]] inline double i(double order, double x) {
  std::lock_guard lock(evaluationMutex);
  return std::cyl_bessel_i(order, x);
}

[[nodiscard]] inline double y(double order, double x) {
  std::lock_guard lock(evaluationMutex);
  return std::cyl_neumann(order, x);
}

}  // namespace mmathen::cylindrical

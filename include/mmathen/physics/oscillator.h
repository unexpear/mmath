#pragma once

// Exact sample of q'' + 2 σ q' + ω² q = f, with f held constant over dt.
//
// ω is the undamped angular frequency and σ is the amplitude decay rate.
// The advance is the state transition of that linear oscillator, not a
// polynomial envelope. Underdamped motion (σ < ω), including σ = 0, is
// the only regime: a critical or overdamped step is DomainError.
// No complex division is used.

#include <cmath>

#include "../core/result.h"

namespace mmathen {

struct OscillatorState {
  double displacement = 0.0;
  double velocity = 0.0;
};

// A ringing bar has the same modal frequencies, losses and time step for
// the whole strike. Prepare the transition once, including the transcendental
// functions. Keep the force-dependent arithmetic in the original order.
class FixedOscillatorStep {
 public:
  FixedOscillatorStep() = default;
  FixedOscillatorStep(double omega, double sigma, double dt) : sigma_(sigma) {
    if (!std::isfinite(omega) || !(omega > 0.0) || !std::isfinite(sigma) ||
        sigma < 0.0 || !std::isfinite(dt) || !(dt > 0.0)) return;
    error_ = QuantityError::DomainError;
    if (!(sigma < omega)) return;
    omega2_ = omega * omega;
    if (!std::isfinite(omega2_) || !(omega2_ > 0.0)) {
      error_ = QuantityError::RangeError;
      return;
    }
    const double wd2 = omega2_ - sigma * sigma;
    if (!(wd2 > 0.0)) return;
    wd_ = std::sqrt(wd2);
    decay_ = std::exp(-sigma * dt);
    cosine_ = std::cos(wd_ * dt);
    sine_ = std::sin(wd_ * dt);
    error_ = QuantityError::None;
  }

  [[nodiscard]] Result<OscillatorState, QuantityError> advance(OscillatorState state, double force) const {
    using R = Result<OscillatorState, QuantityError>;
    if (!std::isfinite(state.displacement) || !std::isfinite(state.velocity) || !std::isfinite(force))
      return R::failure(QuantityError::InvalidArgument);
    if (error_ != QuantityError::None) return R::failure(error_);
    const double particular = force / omega2_;
    if (!std::isfinite(particular)) return R::failure(QuantityError::RangeError);
    const double u0 = state.displacement - particular;
    const double v0 = state.velocity;
    const double swing = (v0 + sigma_ * u0) / wd_;
    const double drag = (sigma_ * v0 + omega2_ * u0) / wd_;
    const double u = decay_ * (u0 * cosine_ + swing * sine_);
    const double v = decay_ * (v0 * cosine_ - drag * sine_);
    const double displacement = u + particular;
    if (!std::isfinite(displacement) || !std::isfinite(v))
      return R::failure(QuantityError::RangeError);
    return R::success(OscillatorState{displacement, v});
  }

 private:
  double sigma_ = 0.0, omega2_ = 0.0, wd_ = 0.0, decay_ = 0.0, cosine_ = 0.0, sine_ = 0.0;
  QuantityError error_ = QuantityError::InvalidArgument;
};

// InvalidArgument: a non-finite state, a non-positive ω or dt, a
// negative σ, or a non-finite force. DomainError: σ >= ω.
// RangeError: the updated state is non-finite.
[[nodiscard]] inline Result<OscillatorState, QuantityError>
stepConstantForceOscillator(OscillatorState state, double omega, double sigma,
                            double force, double dt) {
  return FixedOscillatorStep(omega, sigma, dt).advance(state, force);
}

}  // namespace mmathen

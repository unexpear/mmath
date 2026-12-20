#pragma once

#include "instrument_voice.h"
#include <chrono>
#include <future>
#include <optional>

namespace app::music {

// Render at most one note or chord at once. A newer click replaces the
// queued request and invalidates any older result, without joining on the UI.
class ModelPreview {
  struct Request {
    std::vector<int> notes;
    double tuning;
    int rate;
    Performance performance;
    bool arpeggiate, strum;
  };
  std::optional<Request> next_;
  std::future<mmathen::WavData> worker_;
  bool wanted_ = false;
  Voice voice_{};

 public:
  void request(const std::vector<int>& notes, double tuning, int rate,
               const Performance& performance, bool arpeggiate, bool strum) {
    next_ = Request{notes, tuning, rate, performance, arpeggiate, strum};
    wanted_ = true;
    voice_ = performance.voice;
  }

  void cancel() {
    next_.reset();
    wanted_ = false;
  }
  bool pending() const { return wanted_; }

  std::optional<mmathen::WavData> poll(Voice selected) {
    if (voice_ != selected) cancel();
    if (worker_.valid()) {
      if (worker_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return {};
      auto result = worker_.get();
      if (!next_ && wanted_) {
        wanted_ = false;
        return result;
      }
    }
    if (next_) {
      auto request = std::move(*next_);
      next_.reset();
      try {
        worker_ = std::async(std::launch::async, [r = std::move(request)] {
          try {
            return instrumentTones(r.notes, r.tuning, r.rate, r.performance, r.arpeggiate, r.strum);
          } catch (const std::exception&) {
            return mmathen::WavData{};
          }
        });
      } catch (const std::system_error&) {
        wanted_ = false;
        return mmathen::WavData{};
      }
    }
    return {};
  }
};
}  // namespace app::music

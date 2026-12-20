#pragma once

// mmathEn desktop app — the audio engine (runs on SDL's audio threads).
//
// Chain per block, identical for file playback and the microphone:
//   source -> EQ (BiquadCascade, up to 32 sections: graphic, parametric or
//   match designs) -> compressor (linked stereo) -> volume -> limiter
//   (look-ahead, ceiling guaranteed) -> clip count -> output, and the same
//   stereo frames to the UI (analyser, loudness and true-peak meters).
// Every stage has an on/off switch that CROSSFADES (20 ms GainRamp between
// the stage's input and output) instead of cutting; the limiter's "off"
// path is its input delayed by the same look-ahead, so latency never jumps.
// File playback goes through SpliceReader, so seeks and loop seams are
// crossfades, and play/pause ramps the level over 5 ms (no clicks).
//
// Threads: the UI publishes a complete EngineParams snapshot through a
// TripleBuffer (lock-free, never torn); the callback picks up the newest at
// the start of each block and retunes allocation-free (setSections keeps
// filter state; setParams keeps detector state). Transport requests are
// atomics. Rare structural changes (load a track, change rate, rebuild the
// reader) happen with the stream locked (SDL_LockAudioStream), which SDL
// also holds while running the callback.

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <mmathen/core/spsc_ring.h>
#include <mmathen/core/triple_buffer.h>
#include <mmathen/dsp/biquad.h>
#include <mmathen/dsp/crossfade.h>
#include <mmathen/dsp/dynamics.h>
#include <mmathen/dsp/filters.h>
#include <mmathen/dsp/linear_phase.h>
#include <mmathen/dsp/multiband.h>

namespace app {

using namespace mmathen;

constexpr std::size_t kChunk = 512;
constexpr std::size_t kMaxSections = 32;
constexpr double kMicRate = 48000.0;
constexpr double kLimiterLookaheadMs = 5.0;
enum Mode : int { kNone = 0, kFile = 1, kMic = 2 };

// Everything the UI can change continuously. Trivially copyable.
struct EngineParams {
  std::array<BiquadCoeffs, kMaxSections> eq{};
  int eqCount = 0;
  bool eqOn = true;
  CompressorParams comp{};
  bool compOn = false;
  LimiterParams lim{-1.0, kLimiterLookaheadMs, 80.0};
  bool limOn = true;
  double volumeDb = 0.0;
  int eqTarget = 0;  // 0 stereo, 1 mid only, 2 side only (D37 mid/side)
  DynamicEqBand deess{};
  bool deessOn = false;
  MultibandParams mb{};
  bool mbOn = false;
};

// Fixed-length delay (the limiter-off path).
struct DelayLine {
  std::vector<double> buf;
  std::size_t pos = 0;
  void resize(std::size_t n) {
    buf.assign(std::max<std::size_t>(n, 1), 0.0);
    pos = 0;
  }
  double push(double x) {
    const double y = buf[pos];
    buf[pos] = x;
    pos = (pos + 1) % buf.size();
    return y;
  }
};

struct Engine {
  // ---- structural state: changed only under the stream's lock ----------
  std::vector<float> track;  // interleaved stereo
  // Mono notes and stereo arrangements. Only the playback stream touches this buffer,
  // even while a separate recording callback owns the analysis chain.
  std::vector<double> tone;
  std::size_t tonePos = 0, toneChannels = 1;
  bool repeatTone = false;
  double toneStep = 1;
  std::size_t toneLimit = 0, stopFrames = 0;
  // At most 5 ms of stereo transition at the highest supported rate.
  std::array<double, 2 * (384000 / 200)> toneIntro{};
  std::size_t toneFade = 0, introFrames = 0;
  std::atomic<bool> previewing{false};
  std::size_t trackFrames = 0;
  double rate = 48000.0;
  std::optional<SpliceReader<float>> reader;
  std::optional<BiquadCascade> eq[2];
  std::optional<Compressor> comp;
  std::optional<Limiter> lim;
  DelayLine limDry[2];
  bool truePeakMode = false;  // limiter mode (sets its latency)
  double mbLowHz = 200.0, mbHighHz = 2500.0;  // multiband splits (structural)
  std::optional<DynamicEq> deess;
  std::optional<MultibandCompressor> mb;

  // ---- shared with the UI -------------------------------------------
  std::atomic<int> mode{kNone};
  std::atomic<bool> playing{false};
  std::atomic<bool> loop{true};
  std::atomic<long long> seekTo{-1};
  std::atomic<long long> loopA{-1}, loopB{-1};
  std::atomic<unsigned> loopVersion{0};
  TripleBuffer<EngineParams> params;
  std::atomic<float> compGrDb{0.0f}, limGrDb{0.0f}, deessGrDb{0.0f};
  std::array<std::atomic<float>, 3> mbGrDb{};
  std::atomic<std::uint64_t> shownPos{0};
  std::atomic<std::uint64_t> clips{0};
  std::atomic<bool> ended{false};
  std::atomic<bool> playbackFailed{false}, recordingFailed{false};
  std::atomic<float> inputPeak{0.0f};
  std::unique_ptr<SpscRing> ring;

  // ---- audio-thread state ---------------------------------------------
  EngineParams cur{};
  bool haveParams = false;
  unsigned loopSeen = 0;
  GainRamp playRamp{0.0};
  std::size_t pauseFrames = 0;
  GainRamp eqMix{1.0}, compMix{0.0}, limMix{1.0}, deessMix{0.0}, mbMix{0.0};
  int eqTargetCur = 0;
  bool targetPending = false;
  std::array<double, 2 * kChunk> inter{};
  std::array<double, kChunk> l{}, r{}, dl{}, dr{};
  std::array<double, 2 * kChunk> tap{};  // interleaved output for the UI
  std::array<float, 2 * kChunk> out{};
  std::array<float, kChunk> micIn{};

  std::size_t ms(double millis) const {
    return static_cast<std::size_t>(std::llround(millis * 1e-3 * rate));
  }

  // Keep the user's full-rate setting when monitoring a speech-band file.
  DynamicEqBand deesserBand(DynamicEqBand band) const {
    band.frequency = FrequencyHz{std::min(band.frequency.value(), 0.45 * rate)};
    return band;
  }

  // Build the per-rate processors (UI thread, stream locked or idle).
  bool buildProcessors(double fs) {
    rate = fs;
    for (auto& c : eq) {
      auto e = BiquadCascade::create(kMaxSections);
      if (!e.ok()) return false;
      c = std::move(e).value();
    }
    auto c = Compressor::create(CompressorParams{}, SampleRateHz{fs});
    auto li = Limiter::create(
        LimiterParams{-1.0, kLimiterLookaheadMs, 80.0, truePeakMode},
        SampleRateHz{fs});
    if (!c.ok() || !li.ok()) return false;
    comp = std::move(c).value();
    lim = std::move(li).value();
    auto de = DynamicEq::create(deesserBand({}), SampleRateHz{fs});
    MultibandParams mp;
    mp.lowSplitHz = mbLowHz;
    mp.highSplitHz = std::min(mbHighHz, 0.4 * fs);
    auto m = MultibandCompressor::create(mp, SampleRateHz{fs});
    if (!de.ok() || !m.ok()) return false;
    deess = std::move(de).value();
    mb = std::move(m).value();
    for (auto& d : limDry) d.resize(lim->latencyFrames());
    haveParams = false;  // re-apply the current snapshot on the next block
    return true;
  }

  // Pick up the newest parameters (audio thread, allocation-free).
  void applyParams() {
    EngineParams p;
    if (params.read(p)) {
      cur = p;
      haveParams = false;
    }
    if (haveParams) return;
    haveParams = true;
    const auto n = static_cast<std::size_t>(std::clamp(cur.eqCount, 0, 32));
    for (auto& c : eq)
      if (c) (void)c->setSections(cur.eq.data(), n);
    if (comp) (void)comp->setParams(cur.comp);
    if (lim) (void)lim->setParams(cur.lim);
    if (deess) (void)deess->setBand(deesserBand(cur.deess));
    if (mb) (void)mb->setBands(cur.mb);
    const std::size_t fade = ms(20.0);
    if (deessMix.target() != (cur.deessOn ? 1.0 : 0.0))
      deessMix.setTarget(cur.deessOn ? 1.0 : 0.0, fade);
    if (mbMix.target() != (cur.mbOn ? 1.0 : 0.0))
      mbMix.setTarget(cur.mbOn ? 1.0 : 0.0, fade);
    // EQ target change (stereo/mid/side): fade the EQ out, switch while it
    // is dry, fade back in (in chain()); no path is ever cut.
    if (cur.eqTarget != eqTargetCur && !targetPending) {
      targetPending = true;
      eqMix.setTarget(0.0, ms(10.0));
    }
    if (!targetPending && eqMix.target() != (cur.eqOn ? 1.0 : 0.0))
      eqMix.setTarget(cur.eqOn ? 1.0 : 0.0, fade);
    if (compMix.target() != (cur.compOn ? 1.0 : 0.0))
      compMix.setTarget(cur.compOn ? 1.0 : 0.0, fade);
    if (limMix.target() != (cur.limOn ? 1.0 : 0.0))
      limMix.setTarget(cur.limOn ? 1.0 : 0.0, fade);
  }

  // The processing chain on l/r (n frames), then clip count, analyser feed.
  void chain(std::size_t n, bool stereo) {
    if (!stereo)
      for (std::size_t i = 0; i < n; ++i) r[i] = l[i];
    const FrameCount count{static_cast<std::uint64_t>(n)};
    // Pending EQ target switch: happens only once the EQ path is dry.
    if (targetPending && !eqMix.ramping() && eqMix.value() == 0.0) {
      eqTargetCur = cur.eqTarget;
      targetPending = false;
      for (auto& c : eq) c->reset();
      eqMix.setTarget(cur.eqOn ? 1.0 : 0.0, ms(10.0));
    }
    // EQ (stereo, or mid/side only), crossfaded on/off.
    dl = l;
    dr = r;
    if (eqTargetCur == 0) {
      eq[0]->processBlock(l.data(), l.data(), count);
      eq[1]->processBlock(r.data(), r.data(), count);
    } else {
      midSideEncode(l.data(), r.data(), l.data(), r.data(), n);  // l = M, r = S
      if (eqTargetCur == 1)
        eq[0]->processBlock(l.data(), l.data(), count);
      else
        eq[1]->processBlock(r.data(), r.data(), count);
      midSideDecode(l.data(), r.data(), l.data(), r.data(), n);
    }
    for (std::size_t i = 0; i < n; ++i) {
      const double w = eqMix.next();
      l[i] = dl[i] + (l[i] - dl[i]) * w;
      r[i] = dr[i] + (r[i] - dr[i]) * w;
    }
    // De-esser (dynamic EQ band), crossfaded on/off.
    dl = l;
    dr = r;
    deess->processStereo(l.data(), r.data(), l.data(), r.data(), count);
    for (std::size_t i = 0; i < n; ++i) {
      const double w = deessMix.next();
      l[i] = dl[i] + (l[i] - dl[i]) * w;
      r[i] = dr[i] + (r[i] - dr[i]) * w;
    }
    // Compressor, crossfaded on/off.
    dl = l;
    dr = r;
    comp->processStereo(l.data(), r.data(), l.data(), r.data(), count);
    for (std::size_t i = 0; i < n; ++i) {
      const double w = compMix.next();
      l[i] = dl[i] + (l[i] - dl[i]) * w;
      r[i] = dr[i] + (r[i] - dr[i]) * w;
    }
    // Multiband compressor, crossfaded on/off. Its neutral path is an
    // all-pass (D37), so the dry/wet crossfade mixes two phase responses
    // for 20 ms; stated, and inaudible in practice.
    dl = l;
    dr = r;
    mb->processStereo(l.data(), r.data(), l.data(), r.data(), count);
    for (std::size_t i = 0; i < n; ++i) {
      const double w = mbMix.next();
      l[i] = dl[i] + (l[i] - dl[i]) * w;
      r[i] = dr[i] + (r[i] - dr[i]) * w;
    }
    // Volume, then the limiter (always running, so its delay is constant).
    const double g = std::pow(10.0, cur.volumeDb / 20.0);
    for (std::size_t i = 0; i < n; ++i) {
      l[i] *= g;
      r[i] *= g;
      dl[i] = limDry[0].push(l[i]);
      dr[i] = limDry[1].push(r[i]);
    }
    lim->processStereo(l.data(), r.data(), l.data(), r.data(), count);
    std::uint64_t clipped = 0;
    for (std::size_t i = 0; i < n; ++i) {
      const double w = limMix.next();
      double a = dl[i] + (l[i] - dl[i]) * w;
      double b = dr[i] + (r[i] - dr[i]) * w;
      if (std::fabs(a) > 1.0) {
        ++clipped;
        a = a > 0.0 ? 1.0 : -1.0;
      }
      if (std::fabs(b) > 1.0) {
        ++clipped;
        b = b > 0.0 ? 1.0 : -1.0;
      }
      l[i] = a;
      r[i] = b;
      tap[2 * i] = a;
      tap[2 * i + 1] = b;
    }
    if (clipped != 0) clips.fetch_add(clipped, std::memory_order_relaxed);
    compGrDb.store(static_cast<float>(comp->gainReductionDb()),
                   std::memory_order_relaxed);
    deessGrDb.store(static_cast<float>(deess->dynamicGainDb()), std::memory_order_relaxed);
    for (std::size_t b = 0; b < 3; ++b)
      mbGrDb[b].store(static_cast<float>(mb->gainReductionDb(b)), std::memory_order_relaxed);
    limGrDb.store(static_cast<float>(lim->gainReductionDb()),
                  std::memory_order_relaxed);
    // Whole stereo frames only: a split frame would swap the channels for
    // the rest of the session. available() can only shrink while we run
    // (the UI consumes), so the free space computed here is a lower bound.
    const std::size_t freeFrames = (ring->capacity() - ring->available()) / 2;
    (void)ring->write(tap.data(), 2 * std::min(n, freeFrames));
  }

  std::size_t toneFrames() const { return toneLimit; }

  // Only upsample here. Scores rendered at 48 kHz need no larger buffer
  // when a high-rate recording sets the playback stream to 96 or 192 kHz.
  static double readTone(const std::vector<double>& samples, std::size_t frame,
                         std::size_t channel, std::size_t channels, double step) {
    const auto ch = channels==1 ? 0 : channel;
    if (step==1) return samples[frame*channels+ch];
    const double position = frame*step;
    const auto i = static_cast<std::size_t>(position);
    const auto index = i*channels+ch;
    if (index>=samples.size()) return 0;
    const double next = index+channels<samples.size() ? samples[index+channels] : 0;
    return samples[index]+(next-samples[index])*(position-i);
  }

  double previewSample(std::size_t frame, std::size_t channel) const {
    const double v = frame<introFrames ? toneIntro[2*frame+channel]
                                       : readTone(tone,frame,channel,toneChannels,toneStep);
    return stopFrames ? v*double(toneLimit-1-frame)/stopFrames : v;
  }

  // Called by the UI under the playback lock. Return the previous buffer
  // to the caller so large scores can be freed after unlocking the stream.
  void swapPreview(std::vector<double>& samples, int outputRate, bool stereo,
                   bool repeat, int sourceRate) {
    const std::size_t channels = stereo ? 2 : 1;
    if (samples.empty() || samples.size()%channels || sourceRate<1 || outputRate<sourceRate) return;
    const double step = static_cast<double>(sourceRate)/outputRate;
    const auto frames = static_cast<std::size_t>(std::llround((samples.size()/channels)/step));
    toneFade = std::min(toneIntro.size()/2, static_cast<std::size_t>(outputRate/200));
    const auto n = previewing.load() ? std::min({toneFrames()-tonePos, frames, toneFade}) : 0;
    // Read the old preview (including any unfinished transition) before
    // overwriting its intro. Repeats always use the untouched new samples.
    for (std::size_t i=0; i<n; ++i) {
      const double mix = static_cast<double>(i)/n;
      for (std::size_t c=0; c<2; ++c)
        toneIntro[2*i+c] = mix*readTone(samples,i,c,channels,step) + (1-mix)*previewSample(tonePos+i,c);
    }
    introFrames=n;
    tone.swap(samples);
    toneChannels=channels;
    toneStep=step;
    toneLimit=frames;
    repeatTone=repeat;
    tonePos=stopFrames=0;
    previewing.store(true);
  }

  void previewTone(std::vector<double> samples, int outputRate, bool stereo=false, bool repeat=false) {
    swapPreview(samples,outputRate,stereo,repeat,outputRate);
  }

  void stopTone() {
    if (!previewing.load() || stopFrames) return;
    repeatTone=false;
    stopFrames=std::min(toneFade,toneFrames()-tonePos);
    toneLimit=tonePos+stopFrames;
  }

  bool putFileBlock(SDL_AudioStream* stream, std::size_t n) {
    chain(n, true);
    for (std::size_t i = 0; i < n; ++i) {
      out[2 * i] = static_cast<float>(l[i]);
      out[2 * i + 1] = static_cast<float>(r[i]);
    }
    return SDL_PutAudioStreamData(stream, out.data(), static_cast<int>(n * 2 * sizeof(float)));
  }

  // SDL retains excess frames for the next request. Queue the short tail
  // here so even a one-frame final block empties both limiter paths before
  // the reader is parked, a preview takes over or the file starts again.
  bool finishFileAudio(SDL_AudioStream* stream) {
    bool ok = true;
    for (std::size_t left = lim->latencyFrames(); left > 0 && ok;) {
      const std::size_t n = std::min(left, kChunk);
      std::fill_n(l.begin(), n, 0.0);
      std::fill_n(r.begin(), n, 0.0);
      ok = putFileBlock(stream, n);
      left -= n;
    }
    // A sample-rate converter can retain additional frames of its own.
    if (ok) ok = SDL_FlushAudioStream(stream);
    for (auto& c : eq) c->reset();
    comp->reset();
    deess->reset();
    mb->reset();
    lim->reset();
    for (auto& d : limDry) std::fill(d.buf.begin(), d.buf.end(), 0.0);
    return ok;
  }

  // SDL playback callback body.
  void playback(SDL_AudioStream* stream, int additional) {
    if (additional <= 0) return;
    const bool file = mode.load() == kFile;
    const bool preview = previewing.load();
    std::size_t need = static_cast<std::size_t>(additional) / (2 * sizeof(float));
    if (preview && (!file || playRamp.value() == 0.0)) {
      // Reuse the normal output and its mute/volume. Never feed a generated
      // tone into the microphone meter, detector, recording or export.
      const auto frames = toneFrames();
      while (need > 0 && tonePos < frames) {
        const auto n = std::min({need, kChunk, frames - tonePos});
        for (std::size_t i = 0; i < n; ++i) {
          out[2*i] = static_cast<float>(previewSample(tonePos+i,0));
          out[2*i+1] = static_cast<float>(previewSample(tonePos+i,1));
        }
        if (!SDL_PutAudioStreamData(stream, out.data(), static_cast<int>(n * 2 * sizeof(float)))) {
          previewing.store(false);
          playing.store(false);
          playbackFailed.store(true);
          return;
        }
        tonePos += n;
        if (repeatTone && tonePos == frames) { tonePos = 0; introFrames = 0; }
        need -= n;
      }
      if (tonePos == frames) previewing.store(false);
      return;
    }
    if (!file || !reader || trackFrames == 0 ||
        !eq[0] || !comp || !lim || !deess || !mb)
      return;
    applyParams();
    reader->setLooping(loop.load(std::memory_order_relaxed));
    const unsigned lv = loopVersion.load(std::memory_order_acquire);
    if (lv != loopSeen) {
      loopSeen = lv;
      const long long a = loopA.load(), b = loopB.load();
      if (a >= 0 && b > a)
        (void)reader->setLoopRegion(static_cast<std::size_t>(a),
                                    static_cast<std::size_t>(b));
      else
        (void)reader->setLoopRegion(0, trackFrames);
    }
    const bool want = playing.load() && !preview;
    // Fade out the old position before committing a paused seek or Stop.
    // A silent seek must not mix the previous position into the next Play.
    const auto applySeek = [&] {
      const auto s = seekTo.exchange(-1);
      if (s < 0) return;
      if (playRamp.value() == 0.0)
        reader->setPosition(static_cast<std::size_t>(s));
      else
        reader->jumpTo(static_cast<std::size_t>(s));
      ended.store(false);
      shownPos.store(reader->position(), std::memory_order_relaxed);
    };
    if (want || playRamp.value() == 0.0) applySeek();
    if (want && playRamp.target() != 1.0) playRamp.setTarget(1.0, ms(5.0));
    if (!want && playRamp.target() != 0.0) {
      pauseFrames = ms(5.0);
      playRamp.setTarget(0.0, pauseFrames);
    }
    if (!want && !playRamp.ramping() && playRamp.value() == 0.0) return;
    while (need > 0) {
      // A pause or preview must stop advancing at the end of its fade,
      // even if the audio device requested a much larger buffer.
      const std::size_t n = std::min(want ? need : std::min(need, pauseFrames), kChunk);
      const std::size_t got = reader->read(inter.data(), n);
      if (!want) pauseFrames -= got;
      for (std::size_t i = 0; i < got; ++i) {
        const double g = playRamp.next();
        l[i] = inter[2 * i] * g;
        r[i] = inter[2 * i + 1] * g;
      }
      const bool eof = got < n || (!reader->looping() && !reader->fading() && reader->position() == trackFrames);
      const bool finish = eof || (!want && pauseFrames == 0);
      if ((got && !putFileBlock(stream, got)) || (finish && !finishFileAudio(stream))) {
        playing.store(false);
        playbackFailed.store(true);
        return;
      }
      if (eof) {
        ended.store(true);
        playing.store(false);
        playRamp.setTarget(0.0, 0);
      }
      if (finish) break;
      need -= got;
    }
    if (!want && !playRamp.ramping()) applySeek();
    if (seekTo.load() < 0)
      shownPos.store(reader->position(), std::memory_order_relaxed);
  }

  // SDL recording callback body.
  void recording(SDL_AudioStream* stream) {
    for (;;) {
      const int bytes = SDL_GetAudioStreamData(
          stream, micIn.data(), static_cast<int>(sizeof(float) * kChunk));
      if (bytes < 0) recordingFailed.store(true);
      if (bytes <= 0) break;
      const std::size_t n = static_cast<std::size_t>(bytes) / sizeof(float);
      if (mode.load() != kMic || !eq[0] || !comp || !lim || !deess || !mb) continue;
      applyParams();
      float peak = 0.0f;
      for (std::size_t i = 0; i < n; ++i) {
        l[i] = static_cast<double>(micIn[i]);
        peak = std::max(peak, std::abs(micIn[i]));
      }
      inputPeak.store(peak, std::memory_order_relaxed);
      chain(n, false);
    }
  }
};

inline void SDLCALL playCallback(void* user, SDL_AudioStream* stream,
                                 int additional, int) {
  static_cast<Engine*>(user)->playback(stream, additional);
}

inline void SDLCALL micCallback(void* user, SDL_AudioStream* stream, int,
                                int) {
  static_cast<Engine*>(user)->recording(stream);
}

}  // namespace app

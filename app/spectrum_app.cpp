// mmathEn desktop app (D22, extended in D30): spectrum analyzer, visualizer,
// equalizers, dynamics, smooth cuts, pitch tools — for WAV files (with
// playback) and a microphone.
//
// Optional build (MMATHEN_BUILD_APP): SDL3 for the window, audio devices and
// file dialogs; Dear ImGui for the interface. The built-in processing uses
// the header-only core and our local guitar recognition model:
//   analysis: BandAnalyzer (bars), Spectrum/Spectrogram (line, heat maps),
//             yinPitch (tuner)
//   dsp:      graphic / parametric / match EQ designs (equalizer.h,
//             filters.h, match_eq.h) run as a BiquadCascade; Compressor and
//             Limiter (dynamics.h); SpliceReader crossfades (crossfade.h);
//             phase vocoder and PSOLA (time_pitch.h)
//   core:     SpscRing (audio -> UI samples), TripleBuffer (UI -> audio
//             settings); plot/svg.h for the heat-map colours and SVG export.
// The audio engine and its threading rules are in engine.h.
//
// Command line (the capture options exist to verify the running app):
//   mmathen_app [file.wav]
//   mmathen_app --tuner | --piano | --guitar | --bass | --ukulele
//               | --violin | --viola | --cello | --mandolin
//               | --mandola | --double-bass | --orchestra
//   mmathen_app --arrange [score.mmusic] [--export mix.wav]
//   mmathen_app --capture out.png [--seconds S] [--mute] [--mic]
//               [--tab eq|dyn|fx|set] [--eqmode graphic|parametric|match]
//               [--preset N] [--comp] [--seek SEC] [--match ref.wav]
//               [--shift SEMITONES] [--tempo PERCENT] [--method psola|pv]
//               [--export out.wav] [--export-range FROM TO] [--flat] [--truepeak] [--normalize]
//               [--linear] [--method psola|pv|pghi|hybrid] [--tab repair]
//               [file.wav]
//   mmathen_app --builder [instrument-key] [--builder-play] [--players file] [--builder-load NAME]
//   mmathen_app --reference-demo reference-suite.tsv
//   saves a PNG of the window after S seconds (after any background job has
//   finished), plus out.png.txt with run statistics, and exits.

#include "engine.h"
#include "reference_demo.h"
#include "precision_tuner.h"
#include "tuner_panel.h"
#include "arrange_panel.h"
#include "model_preview.h"
#include "player_builder_panel.h"
#include "audio_output.h"
#include "desktop_style.h"
#include "help_panel.h"
#include "eq_settings.h"
#include "export_file.h"

#include <SDL3/SDL_main.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <mmathen/analysis/analyzer.h>
#include <mmathen/analysis/bs1770.h>
#include <mmathen/analysis/pitch.h>
#include <mmathen/analysis/pyin.h>
#include <mmathen/analysis/spectrum.h>
#include <mmathen/dsp/acge.h>
#include <mmathen/dsp/denoise.h>
#include <mmathen/dsp/equalizer.h>
#include <mmathen/dsp/loudness_normalize.h>
#include <mmathen/dsp/match_eq.h>
#include <mmathen/dsp/time_pitch.h>
#include <mmathen/dsp/tsm.h>
#include <mmathen/music/pitch.h>
#include <mmathen/physics/wave1d.h>
#include <mmathen/plot/svg.h>
#include <mmathen/sink/wav_reader.h>
#include <mmathen/sink/wav_writer.h>

namespace {

using namespace mmathen;
using app::Engine;
using app::EngineParams;
using app::kFile;
using app::kMic;
using app::kNone;

constexpr float kEqRangeDb = 12.0f;

// ------------------------------------------------------------- helpers --

std::string withExtension(std::string path, const char* suffix) {
  const auto ext = std::filesystem::path(path).extension().string();
  if (SDL_strcasecmp(ext.c_str(), suffix) &&
      !(std::strcmp(suffix, ".wav") == 0 && !SDL_strcasecmp(ext.c_str(), ".wave")))
    path += suffix;
  return path;
}

bool panelCombo(const char* label, int* current, const auto& choices) {
  const auto field = app::ui::field(label, app::ui::comboWidth(choices));
  return ImGui::Combo(field.c_str(), current, choices, IM_ARRAYSIZE(choices));
}

bool panelSlider(const char* label, float* value, float lo, float hi, const char* format, ImGuiSliderFlags flags = 0) {
  const auto field = app::ui::field(label, 9.0f * ImGui::GetFontSize());
  return ImGui::SliderFloat(field.c_str(), value, lo, hi, format, flags);
}

std::vector<FrequencyBand> octaveBandsFor(double rate) {
  auto b = fractionalOctaveBands(1, FrequencyHz{22.0},
                                 FrequencyHz{std::min(17000.0, 0.44 * rate)});
  return b.ok() ? std::move(b).value() : std::vector<FrequencyBand>{};
}

std::vector<FrequencyBand> thirdBandsFor(double rate) {
  auto b = fractionalOctaveBands(3, FrequencyHz{24.0},
                                 FrequencyHz{std::min(16500.0, 0.44 * rate)});
  if (!b.ok()) return {};
  auto v = std::move(b).value();
  if (v.size() > app::kMaxSections)
    v.erase(v.begin() + static_cast<std::ptrdiff_t>(app::kMaxSections), v.end());
  return v;
}

const char* errorText(QuantityError e) {
  switch (e) {
    case QuantityError::InvalidArgument:
      return "not a readable WAV file (or damaged)";
    case QuantityError::DomainError:
      return "unsupported WAV encoding (use 16/24/32-bit PCM or 32-bit float)";
    case QuantityError::RangeError:
      return "cannot open the file, or its data is truncated";
    default:
      return "unknown error";
  }
}

// IEC nominal label (R10 preferred numbers) for an exact frequency.
std::string bandLabel(double f) {
  static const double r10[] = {1.0, 1.25, 1.6, 2.0, 2.5, 3.15, 4.0, 5.0, 6.3, 8.0, 10.0};
  const double dec = std::pow(10.0, std::floor(std::log10(f)));
  double best = r10[0];
  for (double v : r10)
    if (std::fabs(std::log(f / (v * dec))) < std::fabs(std::log(f / (best * dec))))
      best = v;
  const double nominal = best * dec;
  char buf[32];
  if (nominal >= 1000.0)
    std::snprintf(buf, sizeof buf, "%gk", nominal / 1000.0);
  else
    std::snprintf(buf, sizeof buf, "%g", nominal);
  return buf;
}

std::string hzText(double f) {
  char buf[32];
  if (f >= 1000.0)
    std::snprintf(buf, sizeof buf, "%.2f kHz", f / 1000.0);
  else
    std::snprintf(buf, sizeof buf, "%.1f Hz", f);
  return buf;
}

// Nearest 12-TET note (A4 = 440 Hz) and the offset in cents.
std::string noteText(double f) {
  if (!(f > 8.0)) return "";
  const double midi = 69.0 + 12.0 * std::log2(f / 440.0);
  const int m = static_cast<int>(std::lround(midi));
  auto lab = midiToLabel(std::clamp(m, 0, 127));
  if (!lab.ok()) return "";
  char buf[48];
  std::snprintf(buf, sizeof buf, "%s %+.0f c", lab.value().c_str(),
                (midi - static_cast<double>(m)) * 100.0);
  return buf;
}

std::size_t pow2Ceil(double x) {
  std::size_t p = 16;
  while (static_cast<double>(p) < x && p < (std::size_t{1} << 16)) p *= 2;
  return p;
}

ImU32 heat(double t, int alpha = 255) {
  const auto c = heatColorRgb(t);
  return IM_COL32(c[0], c[1], c[2], alpha);
}

std::vector<double> monoOf(const std::vector<float>& st, std::size_t frames) {
  std::vector<double> m(frames);
  for (std::size_t i = 0; i < frames; ++i)
    m[i] = 0.5 * (static_cast<double>(st[2 * i]) + static_cast<double>(st[2 * i + 1]));
  return m;
}

// Three plucked stiff, lossy strings (D8-D10 physics, 40 exact modes each):
// root, fifth and octave entering one second apart, normalised to -6 dBFS.
// Loss values are illustrative, as in spectrum_demo.
WavData makeDemo() {
  constexpr double fs = 48000.0;
  const std::size_t frames = static_cast<std::size_t>(4.0 * fs);
  WavData w;
  w.rate = SampleRateHz{fs};
  w.channels = 1;
  w.bitsPerSample = 32;
  w.isFloat = true;
  w.frames = frames;
  w.samples.assign(frames, 0.0);
  const double ratios[3] = {1.0, 1.5, 2.0};
  for (int k = 0; k < 3; ++k) {
    const double tension = 97.344 * ratios[k] * ratios[k];
    auto base = idealString(DistanceMeters{0.65}, TensionNewtons{tension},
                            LinearDensityKgPerM{0.001});
    if (!base.ok()) return {};
    auto kappa = stiffnessFromB(base.value(), 4e-4);
    auto loss = lossFromT60(base.value().speed, FrequencyHz{240.0 * ratios[k]},
                            DurationSeconds{2.5}, FrequencyHz{2400.0},
                            DurationSeconds{0.4});
    if (!kappa.ok() || !loss.ok()) return {};
    auto stiff = withStiffness(base.value(), kappa.value());
    if (!stiff.ok()) return {};
    auto sys = withLoss(stiff.value(), loss.value());
    if (!sys.ok()) return {};
    auto pluck = InitialShape::pluck(sys.value(), DistanceMeters{0.1234}, 0.002);
    if (!pluck.ok()) return {};
    auto modal = ModalSolution::create(pluck.value(), 40);
    if (!modal.ok()) return {};
    const std::size_t onset = static_cast<std::size_t>(k) * 48000;
    for (std::size_t i = onset; i < frames; ++i) {
      auto y = modal.value().at(DistanceMeters{0.0845},
                                TimePointSeconds{static_cast<double>(i - onset) / fs});
      if (!y.ok()) return {};
      w.samples[i] += y.value();
    }
  }
  double peak = 0.0;
  for (double v : w.samples) peak = std::max(peak, std::fabs(v));
  if (!(peak > 0.0)) return {};
  for (double& v : w.samples) v *= 0.5 / peak;
  return w;
}

// ------------------------------------------------------------ EQ model --

using app::EqMode;
using app::PBand;
using app::PType;
const char* const kPTypeNames[] = {"Peak",     "Low shelf", "High shelf", "Low cut",
                                   "High cut", "Band-pass", "Notch"};

// Delivery loudness presets (D33). Values are the services' published
// normalization targets (AES TD1008) and the broadcast standards.
struct ExportTarget {
  const char* name;
  double lufs;
};
constexpr ExportTarget kExportTargets[] = {
    {"Streaming -14 LUFS", -14.0},
    {"Apple Music -16 LUFS", -16.0},
    {"EBU R128 -23 LUFS", -23.0},
    {"ATSC A/85 -24 LKFS", -24.0}};

bool hasGain(PType t) {
  return t == PType::Peak || t == PType::LowShelf || t == PType::HighShelf;
}
bool hasSlope(PType t) { return t == PType::LowCut || t == PType::HighCut; }

// ------------------------------------------------------------ the app --

struct Job {
  explicit Job(std::uint64_t generation) : sourceGeneration(generation) {}
  const std::uint64_t sourceGeneration;
  std::string renderName;
  enum Kind { None, Transform, MatchAnalysis, Export, Repair, Arrange } kind = None;
  std::thread thread;
  std::atomic<bool> done{false};
  std::atomic<bool> cancelled{false};
  std::atomic<float> renderProgress{0.0f};
  app::ExportFile output;
  std::string destination;
  // Results (written by the worker before `done`, read after it).
  WavData mix;
  bool mixExport = false;
  int mixBeats = 0, mixStart = 0, mixRate = 0;
  app::music::BeatGrid mixGrid;
  std::vector<float> track;
  std::size_t frames = 0;
  double rate = 0.0;
  Spectrum sourceLtas;
  std::vector<BandLevel> referenceLevels;
  std::string message;
  bool ok = false;
};

struct App {
  SDL_Window* window = nullptr;
  SDL_Renderer* renderer = nullptr;
  std::unique_ptr<Engine> engine = std::make_unique<Engine>();
  SDL_AudioStream* play = nullptr;
  SDL_AudioStream* mic = nullptr;
  double rate = 48000.0;
  double fileRate = 48000.0;
  app::AudioOutput output;

  // Source.
  std::uint64_t trackGeneration = 0;
  std::string trackName;
  double trackSeconds = 0.0;
  std::vector<float> original;  // before any transform
  std::size_t originalFrames = 0;
  double originalRate = 48000.0;
  std::string originalName;
  bool loop = true;
  long long markA = -1, markB = -1;
  app::ReferenceDemo referenceDemo;
  bool referenceView = false;
  int referenceKind = 0; // chords, isolated guitar pitch, speech

  // EQ.
  app::EqSettings eq;
  app::EqComparison comparison;
  // D37 dynamics additions.
  DynamicEqBand deess{};
  bool deessOn = false;
  MultibandParams mb{};
  bool mbOn = false;
  float mbLowHz = 200.0f, mbHighHz = 2500.0f;
  // D34 repair.
  int denoiseMethod = 2;  // MMSE-LSA
  float denoiseReduction = 15.0f;
  std::optional<NoiseProfile> noiseProfile;
  std::vector<float> undoTrack;
  bool redoAvailable = false;
  bool selecting = false, haveBox = false;
  double boxT0 = 0, boxT1 = 0, boxF0 = 0, boxF1 = 0, dragT = 0, dragF = 0;
  float boxGainDb = -20.0f;
  bool exportLinearPhase = false;
  app::PrecisionTuner streamingTuner;
  app::tuner::Panel tunerPanel;
  bool tunerView = false, arrangeView = false, builderView = false;
  app::builder::Panel builder;
  app::music::ModelPreview modelPreview;
  std::string scorePath, recordingPath;
  std::size_t builderFrames = 0;
  app::music::ArrangePanel arrangement;
  bool confirmClose = false, discardAndQuit = false;
  int playingBeats = 0, playingFirstTick = 0;
  app::music::BeatGrid playingGrid;
  int textZoom = 100;
  app::help::Panel help;
  int dragBand = -1;
  std::string refName;
  Spectrum sourceLtas;
  std::vector<BandLevel> refLevels;
  std::optional<MatchEqDesign> match;
  float matchAmount = 1.0f;
  float matchRelFloor = 50.0f;
  std::string lastExport;
  bool exportNormalize = false;  // export = what you hear, unless asked
  int exportTarget = 0;
  float exportCeilingDb = -1.0f;
  std::vector<double> curveHz, curveDb;
  double eqMaxDb = 0.0;
  std::string eqNote;

  // Dynamics.
  bool compOn = false;
  CompressorParams comp{};
  bool autoMakeup = true;
  bool limOn = true;
  LimiterParams lim{-1.0, app::kLimiterLookaheadMs, 80.0};
  bool paramsDirty = true;

  // Smooth cuts.
  float fadeMs = 20.0f;
  int fadeCurve = 2;  // EqualPower

  // Transform.
  float shiftSemis = 0.0f;
  float tempoPct = 100.0f;
  int method = 0;  // 0 PSOLA, 1 phase vocoder
  std::unique_ptr<Job> job;
  bool lastJobFailed = false;

  // Analysis.
  int bandsPerOctave = 3;
  std::optional<BandAnalyzer> analyzer;
  std::size_t frameSize = 8192, hop = 1024, sinceHop = 0;
  std::vector<double> drain = std::vector<double>(8192);          // mono mix
  std::vector<double> stereo = std::vector<double>(2 * 8192);     // from ring
  std::vector<double> monoTap = std::vector<double>(8192);
  std::optional<LoudnessMeter> loudness;  // BS.1770 on the output
  int loudnessChannels = 2;
  std::uint64_t framesAnalysed = 0;
  float dbFloor = -100.0f;
  double meterRmsDb = -120.0, meterPeakDb = -120.0;
  std::uint64_t lastClips = 0;
  double clipLightUntil = 0.0;
  std::vector<float> lineDb;
  std::vector<double> hist = std::vector<double>(app::precisionHistorySize(48000,app::PitchRange::Music), 0.0);
  std::size_t samplesSinceTune = 0;
  std::size_t histPos = 0;
  double nextTune = 0.0, lastTuneInput = 0.0;
  PitchEstimate tune;
  double tuneLevelDb = -120.0;

  // Live spectrogram texture.
  static constexpr int kGramW = 512;
  static constexpr int kGramH = 200;
  SDL_Texture* gramTex = nullptr;
  std::vector<unsigned char> gramPixels =
      std::vector<unsigned char>(static_cast<std::size_t>(kGramW) * kGramH * 4);
  bool gramDirty = true;
  std::vector<std::size_t> gramLo, gramHi;

  // Whole-track overview.
  std::optional<Spectrogram> overview;
  SDL_Texture* overviewTex = nullptr;
  int overviewW = 0;
  std::vector<float> waveform;
  static constexpr int kOverH = 96;

  static constexpr const char* startMessage="Open a WAV file, drop one on the window, or load the demo.";
  std::string status = startMessage;

  // Dialog results (dialog callbacks may run on another thread).
  struct ExportRange { std::size_t first, end; };
  enum class Pending { Open, Reference, ExportSvg, ExportWav, ReferenceSuite, SaveScore, OpenScore, ExportMix };
  struct Choice {
    Pending kind;
    std::uint64_t generation;
    std::optional<ExportRange> range;
    std::string path;
    std::optional<app::music::Arrangement> requestedScore{};
    bool failed = false;
  };
  struct Choices {
    std::mutex mutex;
    std::vector<Choice> ready;
  };
  struct Dialog {
    std::weak_ptr<Choices> queue;
    Choice request;
  };
  std::shared_ptr<Choices> choices = std::make_shared<Choices>();
  struct IncomingScore {
    app::music::Arrangement score;
    std::string path;
  };
  std::optional<IncomingScore> incoming;
  std::optional<Choice> overwrite;
  std::uint64_t scoreGeneration = 0;
  bool dialogOpen = false;
  std::string fileNotice;

  std::vector<SDL_AudioDeviceID> micIds;
  std::vector<std::string> micNames;
  SDL_AudioDeviceID micChoice = SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
  std::string audioError;
  bool retryMic = false;
  std::uint64_t inputFrames = 0;
  double lastInput = 0.0, inputPeakDb = -120.0;
  int activePanel = 0;
  bool selectPanel = true;

  double now() const { return static_cast<double>(SDL_GetTicksNS()) * 1e-9; }
  Engine& e() { return *engine; }
  bool fileReady() const { return engine->mode.load() == kFile && engine->trackFrames != 0; }

  static const char* deviceName(SDL_AudioStream* stream) {
    if (!stream) return "";
    const char* name = SDL_GetAudioDeviceName(SDL_GetAudioStreamDevice(stream));
    return name ? name : "Unknown device";
  }

  // ================================================================ EQ ==
  // Sections for the current EQ mode (also the exact response curve).
  std::vector<BiquadCoeffs> designSections() {
    std::vector<BiquadCoeffs> s;
    eqNote.clear();
    const SampleRateHz fs{rate};
    if (eq.mode == EqMode::Graphic) {
      const auto bands = octaveBandsFor(rate);
      std::vector<double> g(bands.size());
      for (std::size_t i = 0; i < g.size(); ++i) g[i] = static_cast<double>(eq.gains[i]);
      if (eq.graphicSolver == 0 && bands.size() >= 2) {
        // D38: Välimäki-Liski accurate cascade GEQ (centres and midpoints).
        auto d = designAcge(bands, g, fs);
        if (d.ok()) {
          eqNote = "ACGE (Valimaki-Liski): within ~1 dB at centres and midpoints";
          return finishCurve(d.value().sections);
        }
      }
      if (eq.graphicSolver == 1 && !bands.empty()) {
        auto sol = solveGraphicEqGains(bands, g, fs, 15.0);
        if (sol.ok()) {
          char buf[128];
          std::snprintf(buf, sizeof buf, "solved centres: residual %.3f dB (%d it.); may ripple between",
                        sol.value().residualDb, sol.value().iterations);
          eqNote = buf;
          g = sol.value().gainsDb;
        }
      }
      for (std::size_t i = 0; i < bands.size(); ++i) {
        auto k = designEqSection(
            EqBand{EqShape::Peaking, bands[i].center, g[i], bandEdgeQ(bands[i])}, fs);
        if (k.ok()) s.push_back(k.value());
      }
    } else if (eq.mode == EqMode::Parametric) {
      for (const auto& b : eq.pbands) {
        if (!b.on) continue;
        const double f = std::clamp(static_cast<double>(b.freq), 10.0, 0.45 * rate);
        if (hasSlope(b.type)) {
          auto c = designButterworth(b.type == PType::LowCut, 2 * (b.slope + 1),
                                     FrequencyHz{f}, fs);
          if (c.ok())
            for (const auto& k : c.value())
              if (s.size() < app::kMaxSections) s.push_back(k);
          continue;
        }
        EqShape sh = EqShape::Peaking;
        if (b.type == PType::LowShelf) sh = EqShape::LowShelf;
        if (b.type == PType::HighShelf) sh = EqShape::HighShelf;
        if (b.type == PType::BandPass) sh = EqShape::BandPass;
        if (b.type == PType::Notch) sh = EqShape::Notch;
        auto k = designEqSection(EqBand{sh, FrequencyHz{f}, static_cast<double>(b.gain),
                                        std::max(0.1, static_cast<double>(b.q))},
                                 fs);
        if (k.ok() && s.size() < app::kMaxSections) s.push_back(k.value());
      }
    } else if (match) {
      for (std::size_t i = 0; i < match->bands.size() && i < app::kMaxSections; ++i) {
        auto k = designEqSection(EqBand{EqShape::Peaking, match->bands[i].center,
                                        match->solution.gainsDb[i],
                                        bandEdgeQ(match->bands[i])},
                                 fs);
        if (k.ok()) s.push_back(k.value());
      }
      char buf[128];
      std::snprintf(buf, sizeof buf,
                    "%zu third-octave bands; predicted band error %.2f dB",
                    match->bands.size(), match->predictedErrorDb);
      eqNote = buf;
    }
    return finishCurve(std::move(s));
  }

  // Exact response curve of the sections and its maximum (auto headroom).
  std::vector<BiquadCoeffs> finishCurve(std::vector<BiquadCoeffs> s) {
    const SampleRateHz fs{rate};
    curveHz.clear();
    curveDb.clear();
    eqMaxDb = 0.0;
    const double lo = 20.0, hi = std::min(20000.0, 0.499 * rate);
    for (int k = 0; k < 480; ++k) {
      const double f = lo * std::pow(hi / lo, k / 479.0);
      auto db = cascadeResponseDb(s, FrequencyHz{f}, fs);
      if (!db.ok()) continue;
      curveHz.push_back(f);
      curveDb.push_back(std::max(db.value(), -60.0));
      eqMaxDb = std::max(eqMaxDb, db.value());
    }
    return s;
  }

  void redesignMatch() {
    match.reset();
    if (loudnessChannels == 1 || sourceLtas.power.empty() || refLevels.empty()) return;
    const auto bands = thirdBandsFor(rate);
    if (bands.size() != refLevels.size()) return;
    MatchEqOptions o;
    o.amount = static_cast<double>(matchAmount);
    o.relativeFloorDb = static_cast<double>(matchRelFloor);
    auto d = designMatchEq(sourceLtas, refLevels, bands, SampleRateHz{rate}, o);
    if (d.ok()) match = std::move(d).value();
  }

  void publish() {
    e().params.write(makeParams());
    paramsDirty = false;
  }

  // The complete settings snapshot (shared by playback and export).
  EngineParams makeParams(bool forExport = false) {
    EngineParams p;
    const auto s = designSections();
    p.eqCount = static_cast<int>(std::min(s.size(), app::kMaxSections));
    for (std::size_t i = 0; i < static_cast<std::size_t>(p.eqCount); ++i) p.eq[i] = s[i];
    p.eqOn = eq.on;
    CompressorParams c = comp;
    if (autoMakeup) c.makeupDb = std::clamp(autoMakeupDb(c), -60.0, 60.0);
    p.comp = c;
    p.compOn = compOn;
    p.lim = lim;
    p.limOn = limOn;
    const double headroom = (eq.autoHeadroom && eq.on) ? eqMaxDb : 0.0;
    p.volumeDb = static_cast<double>(eq.volumeDb) - headroom;
    p.eqTarget = eq.target;
    p.deess = deess;
    p.deessOn = deessOn;
    p.mb = mb;
    p.mbOn = mbOn;
    if (!forExport && (referenceView || tunerView)) {
      // Reference playback uses the original signal; retain all user controls
      // so leaving this view restores their settings without changing them.
      p.eqOn = p.compOn = p.limOn = p.deessOn = p.mbOn = false;
      p.volumeDb = 0.0;
    }
    return p;
  }

  // Offline render of the track or a standalone clip through a private Engine: the SAME
  // chain() the audio thread runs, with the on/off crossfades settled at
  // their targets, so the file is what you hear. The limiter's look-ahead
  // is compensated (L trailing zeros in, first L frames dropped), so the
  // export is sample-aligned with the source. 24-bit stereo, with loudness
  // measured on the way out.
  void startExport(std::string path, std::optional<ExportRange> range = std::nullopt) {
    if (busy() || !fileReady()) return;
    const auto [first, end] = range.value_or(ExportRange{0, e().trackFrames});
    if (first >= end || end > e().trackFrames) {
      status = "Export requires a nonempty selection inside the recording.";
      lastJobFailed = true;
      return;
    }
    path = withExtension(std::move(path), ".wav");
    const float* data = e().track.data();
    std::vector<float> samples(data + 2 * first, data + 2 * end);
    job = std::make_unique<Job>(trackGeneration);
    job->kind = Job::Export;
    job->destination = path;
    Job* j = job.get();
    NormalizeTarget target;
    target.lufs = kExportTargets[std::clamp(exportTarget, 0, 3)].lufs;
    target.truePeakDb = static_cast<double>(exportCeilingDb);
    job->thread = std::thread([j, path, src = std::move(samples), frames = end - first, fs = rate,
                               p0 = makeParams(true), normalize = exportNormalize, target,
                               linear = exportLinearPhase, mbLo = e().mbLowHz,
                               mbHi = e().mbHighHz]() mutable {
      auto fail = [&](const char* why) {
        j->message = std::string("Export failed: ") + why;
        j->done.store(true);
      };
      if (!j->output.prepare(path)) return fail("cannot create an output file in this folder");
      EngineParams p = p0;
      // D37: linear-phase EQ replaces the EQ stage offline (same magnitude,
      // symmetric FIR), latency-compensated, honouring the mid/side target.
      std::string lpNote;
      if (linear && p.eqOn && p.eqCount > 0) {
        const std::vector<BiquadCoeffs> secs(p.eq.begin(), p.eq.begin() + p.eqCount);
        constexpr std::size_t kTaps = 8191, kBlock = 8192;
        auto fir = linearPhaseFromSections(secs, SampleRateHz{fs}, kTaps);
        if (!fir.ok()) return fail("linear-phase EQ design");
        {
          auto filt = [&](std::vector<double>& x) {
            auto c = FftConvolver::create(fir.value(), kBlock);
            if (!c.ok()) return false;
            FftConvolver conv = std::move(c).value();
            const std::size_t delay = kBlock + (kTaps - 1) / 2;
            std::vector<double> buf(x.size() + delay, 0.0);
            std::copy(x.begin(), x.end(), buf.begin());
            conv.process(buf.data(), buf.data(), buf.size());
            std::copy(buf.begin() + static_cast<std::ptrdiff_t>(delay), buf.end(), x.begin());
            return true;
          };
          std::vector<double> a(frames), b(frames);
          for (std::size_t i = 0; i < frames; ++i) {
            a[i] = static_cast<double>(src[2 * i]);
            b[i] = static_cast<double>(src[2 * i + 1]);
          }
          if (p.eqTarget == 0) {
            if (!filt(a) || !filt(b)) return fail("linear-phase EQ");
          } else {
            midSideEncode(a.data(), b.data(), a.data(), b.data(), frames);
            if (!filt(p.eqTarget == 1 ? a : b)) return fail("linear-phase EQ");
            midSideDecode(a.data(), b.data(), a.data(), b.data(), frames);
          }
          for (std::size_t i = 0; i < frames; ++i) {
            src[2 * i] = static_cast<float>(a[i]);
            src[2 * i + 1] = static_cast<float>(b[i]);
          }
          p.eqOn = false;
          lpNote = "; linear-phase EQ (8191-tap FIR)";
        }
      }
      app::Engine off;
      off.truePeakMode = p.lim.truePeak;
      off.mbLowHz = mbLo;
      off.mbHighHz = mbHi;
      off.eqTargetCur = p.eqTarget;  // no fade-switch in an offline render
      auto ring = SpscRing::create(std::size_t{1} << 14);
      if (!ring.ok() || !off.buildProcessors(fs)) return fail("processors");
      off.ring = std::move(ring).value();
      off.params.write(p);
      off.applyParams();
      off.eqMix.setTarget(p.eqOn ? 1.0 : 0.0, 0);
      off.compMix.setTarget(p.compOn ? 1.0 : 0.0, 0);
      off.limMix.setTarget(p.limOn ? 1.0 : 0.0, 0);
      off.deessMix.setTarget(p.deessOn ? 1.0 : 0.0, 0);
      off.mbMix.setTarget(p.mbOn ? 1.0 : 0.0, 0);
      const std::size_t lat = off.lim->latencyFrames();
      auto wr = WavWriter::open(j->output.path(), SampleRateHz{fs}, FrameCount{frames}, 2, 24);
      if (!wr.ok()) return fail("cannot open the file");
      auto writer = std::move(wr).value();
      auto meterR = LoudnessMeter::create(SampleRateHz{fs}, 2);
      if (!meterR.ok()) return fail("meter");
      LoudnessMeter meter = std::move(meterR).value();
      const auto writeBlock = [&](const double* audio, std::size_t count) {
        meter.push(audio, count);
        return writer.write(audio, count);
      };
      // Only normalization needs a second pass over the full render.
      std::array<double, 2 * app::kChunk> block{};
      std::vector<double> all(normalize ? 2 * frames : 0);
      std::size_t skip = lat, written = 0;
      for (std::size_t pos = 0; pos < frames + lat; pos += app::kChunk) {
        if (j->cancelled.load()) return fail("cancelled");
        const std::size_t n = std::min(app::kChunk, frames + lat - pos);
        for (std::size_t i = 0; i < n; ++i) {
          const std::size_t f = pos + i;
          off.l[i] = f < frames ? static_cast<double>(src[2 * f]) : 0.0;
          off.r[i] = f < frames ? static_cast<double>(src[2 * f + 1]) : 0.0;
        }
        off.chain(n, true);
        if (off.ring->read(block.data(), 2 * n) != 2 * n) return fail("incomplete output block");
        const auto offset = std::min(skip, n);
        skip -= offset;
        const auto count = n - offset;
        if (!count) continue;
        const double* audio = block.data() + 2 * offset;
        if (normalize) std::copy_n(audio, 2 * count, all.data() + 2 * written);
        else if (!writeBlock(audio, count)) return fail("write error");
        written += count;
        j->renderProgress.store(static_cast<float>(written) / static_cast<float>(frames));
      }
      // D33: optional delivery normalization of the rendered result.
      std::string norm;
      if (normalize) {
        if (j->cancelled.load()) return fail("cancelled");
        auto rep = normalizeLoudness(all, 2, SampleRateHz{fs}, target);
        if (!rep.ok()) {
          norm = " (normalization skipped: nothing to measure)";
        } else {
          char nb[160];
          std::snprintf(nb, sizeof nb, "; normalized %+.1f dB%s%s", rep.value().gainDb,
                        rep.value().limited ? " with true-peak limiting" : "",
                        rep.value().reachedTarget ? "" : " (TARGET NOT REACHED under the ceiling)");
          norm = nb;
        }
        for (std::size_t pos = 0; pos < frames; pos += app::kChunk) {
          if (j->cancelled.load()) return fail("cancelled");
          if (!writeBlock(all.data() + 2 * pos, std::min(app::kChunk, frames - pos))) return fail("write error");
        }
      }
      if (!writer.close().ok()) return fail("could not finish the file");
      char buf[520];
      std::snprintf(buf, sizeof buf,
                    "Exported %s: %.2f s, integrated %.1f LUFS, true peak %.1f dBTP, "
                    "%llu clipped samples%s",
                    baseName(path).c_str(), static_cast<double>(frames) / fs,
                    meter.integratedLufs(), meter.truePeakDbtp(),
                    static_cast<unsigned long long>(off.clips.load() + writer.overloads()),
                    (lpNote + norm).c_str());
      j->message = buf;
      j->ok = true;
      j->done.store(true);
    });
    status = range ? "Exporting A-B selection..." : "Exporting recording...";
  }

  // ========================================================== analysis ==
  // meterChannels: 2 for files (the stereo output), 1 for the microphone.
  void setSourceRate(double fs, int meterChannels = 2) {
    framesAnalysed = inputFrames = 0;
    meterRmsDb = meterPeakDb = inputPeakDb = -120.0;
    lastClips = e().clips.load();
    clipLightUntil = 0.0;
    hist.assign(app::precisionHistorySize(fs,tunerPanel.pitchRange()), 0.0);
    tunerPanel.calibration.reset();
    resetTuner();
    rate = fs;
    frameSize = pow2Ceil(0.15 * fs);
    hop = frameSize / 8;
    sinceHop = 0;
    rebuildAnalyzer();
    loudnessChannels = meterChannels;
    resetLoudness();
    redesignMatch();
    paramsDirty = true;
    while (e().ring->read(stereo.data(), stereo.size()) > 0) {
    }
  }

  void rebuildAnalyzer() {
    analyzer.reset();
    auto a = BandAnalyzer::create(SampleRateHz{rate}, frameSize, hop, bandsPerOctave,
                                  FrequencyHz{20.0}, FrequencyHz{std::min(20000.0, 0.45 * rate)},
                                  Window::Hann, MeterBallistics{30.0, 1.5});
    if (a.ok()) analyzer = std::move(a).value();
    const double binHz = rate / static_cast<double>(frameSize);
    const double lo = 30.0, hi = std::min(20000.0, 0.5 * rate);
    gramLo.assign(kGramH, 0);
    gramHi.assign(kGramH, 0);
    for (int row = 0; row < kGramH; ++row) {
      const double f0 = lo * std::pow(hi / lo, 1.0 - (row + 1.0) / kGramH);
      const double f1 = lo * std::pow(hi / lo, 1.0 - static_cast<double>(row) / kGramH);
      std::size_t b0 = static_cast<std::size_t>(std::floor(f0 / binHz + 0.5));
      std::size_t b1 = static_cast<std::size_t>(std::floor(f1 / binHz + 0.5));
      b1 = std::max(b1, b0);
      gramLo[static_cast<std::size_t>(row)] = std::min(b0, frameSize / 2);
      gramHi[static_cast<std::size_t>(row)] = std::min(b1, frameSize / 2);
    }
    std::fill(gramPixels.begin(), gramPixels.end(), 0);
    for (std::size_t i = 3; i < gramPixels.size(); i += 4) gramPixels[i] = 255;
    gramDirty = true;
    lineDb.clear();
  }

  void addGramColumn() {
    const auto& amp = analyzer->spectrum().amplitude;
    if (amp.empty()) return;
    const std::size_t stride = static_cast<std::size_t>(kGramW) * 4;
    for (int row = 0; row < kGramH; ++row) {
      unsigned char* p = gramPixels.data() + static_cast<std::size_t>(row) * stride;
      std::memmove(p, p + 4, stride - 4);
      double a = 0.0;
      for (std::size_t k = gramLo[static_cast<std::size_t>(row)];
           k <= gramHi[static_cast<std::size_t>(row)] && k < amp.size(); ++k)
        a = std::max(a, amp[k]);
      const double db = a > 0.0 ? 20.0 * std::log10(a) : -300.0;
      const auto c = heatColorRgb((db - dbFloor) / (0.0 - static_cast<double>(dbFloor)));
      unsigned char* px = p + stride - 4;
      px[0] = c[0];
      px[1] = c[1];
      px[2] = c[2];
      px[3] = 255;
    }
    gramDirty = true;
  }

  void resetLoudness() {
    loudness.reset();
    auto m = LoudnessMeter::create(SampleRateHz{rate}, loudnessChannels);
    if (m.ok()) loudness = std::move(m).value();
  }

  void resetTuner() {
    streamingTuner.reset();
    tune = {};
    tuneLevelDb = -120;
    std::fill(hist.begin(), hist.end(), 0);
    histPos = 0;
    nextTune = lastTuneInput = 0;
    samplesSinceTune = 0;
  }

  void returnToFile() {
    stopMic();
    audioError.clear();
    const bool restored = app::restoreFileSource(e(), play, fileRate);
    if (!restored && e().trackFrames)
      audioError = std::string("Cannot restore file playback: ") + SDL_GetError();
    setSourceRate(fileRate);
    if (restored) {
      publish();
      status = "Ready: " + trackName;
    } else {
      status = "Open a WAV recording to begin.";
    }
  }

  void pumpAudio(double dt) {
    if (e().playbackFailed.exchange(false))
      audioError = "Playback stopped. Check your output device and press Play to retry.";
    if (e().recordingFailed.exchange(false) && mic) {
      returnToFile();
      retryMic = true;
      audioError = "Microphone input failed. Check your device and try again.";
    }
    double peak = 0.0, sumSq = 0.0;
    std::size_t total = 0;
    for (;;) {
      // The engine writes whole stereo frames, so every read is even.
      const std::size_t values = e().ring->read(stereo.data(), stereo.size());
      if (values == 0) break;
      const std::size_t got = values / 2;
      for (std::size_t i = 0; i < got; ++i) {
        const double l = stereo[2 * i], r = stereo[2 * i + 1];
        drain[i] = 0.5 * (l + r);
        peak = std::max(peak, std::max(std::fabs(l), std::fabs(r)));
        sumSq += 0.5 * (l * l + r * r);
        hist[histPos] = drain[i];
        histPos = (histPos + 1) % hist.size();
        if (loudnessChannels == 1) monoTap[i] = l;
      }
      if (loudness)
        loudness->push(loudnessChannels == 1 ? monoTap.data() : stereo.data(), got);
      total += got;
      if (!analyzer) continue;
      std::size_t off = 0;
      while (off < got) {
        const std::size_t k = std::min(got - off, hop - sinceHop);
        const std::size_t frames = analyzer->push(drain.data() + off, k);
        sinceHop = (sinceHop + k) % hop;
        off += k;
        if (frames > 0) {
          framesAnalysed += frames;
          addGramColumn();
        }
      }
    }
    const double fall = 20.0 * dt;
    if (mic) {
      const float raw = e().inputPeak.load(std::memory_order_relaxed);
      const double peakDb = total && raw > 0.0f ? 20.0 * std::log10(raw) : -120.0;
      inputPeakDb = std::max(peakDb, inputPeakDb - fall);
      inputFrames += total;
      if (total) lastInput = now();
    }
    const double rmsDb = total > 0 && sumSq > 0.0
                             ? 10.0 * std::log10(sumSq / static_cast<double>(total))
                             : -120.0;
    const double pkDb = peak > 0.0 ? 20.0 * std::log10(peak) : -120.0;
    meterRmsDb = std::max(rmsDb, meterRmsDb - fall);
    meterPeakDb = std::max(pkDb, meterPeakDb - fall);
    const std::uint64_t c = e().clips.load(std::memory_order_relaxed);
    if (c != lastClips) {
      lastClips = c;
      clipLightUntil = now() + 1.0;
    }
    // Keep the short pYIN acquisition window. Fine tracking uses a slightly
    // longer, past-only context after four consistent readings.
    samplesSinceTune += total;
    constexpr double tunePeriod = 1.0 / 15.0;
    const double time = now();
    if (total) lastTuneInput = time;
    if (time >= nextTune && rate >= 8000.0) {
      nextTune = time + tunePeriod;
      const int source = e().mode.load();
      const bool active = source == kMic || (source == kFile && e().playing.load());
      const bool fresh = samplesSinceTune > 0;
      if (fresh) {
        std::vector<double> frame(hist.size());
        for (std::size_t i = 0; i < hist.size(); ++i) frame[i] = hist[(histPos + i) % hist.size()];
        tune = streamingTuner.process(frame, rate,tunerPanel.pitchRange());
        tuneLevelDb = streamingTuner.levelDb;
      } else if (!active || time - lastTuneInput >= 2 * tunePeriod) {
        // Allow one late callback. Real silence still goes through the detector.
        streamingTuner.reset(); tune = {}; tuneLevelDb = -120;
      }
      samplesSinceTune = 0;
      if (source == kMic && !e().previewing.load())
        // A held display value must never complete calibration.
        tunerPanel.calibration.observe(tune.frequencyHz, fresh && tune.voiced, tuneLevelDb);
    }
  }

  // =========================================================== sources ==
  void stopMic() {
    retryMic = false;
    if (!mic) return;
    SDL_LockAudioStream(mic);
    e().mode.store(kNone);
    SDL_UnlockAudioStream(mic);
    SDL_DestroyAudioStream(mic);
    mic = nullptr;
  }

  void buildOverview() {
    // Cache stereo peaks once per edit, including short clips and channels
    // that would cancel in a mono mix. Drawing never scans the full track.
    waveform.resize(std::min<std::size_t>(e().trackFrames, 1536));
    std::size_t frame = 0;
    for (std::size_t i = 0; i < waveform.size(); ++i) {
      const auto end = (i + 1) * e().trackFrames / waveform.size();
      float peak = 0.0f;
      for (; frame < end; ++frame)
        peak = std::max({peak, std::abs(e().track[2 * frame]), std::abs(e().track[2 * frame + 1])});
      waveform[i] = std::sqrt(std::min(peak, 1.0f));
    }
    overview.reset();
    if (overviewTex) {
      SDL_DestroyTexture(overviewTex);
      overviewTex = nullptr;
    }
    if (e().trackFrames < 4096) return;
    const auto mono = monoOf(e().track, e().trackFrames);
    const std::size_t hopO = std::max<std::size_t>(512, e().trackFrames / 1400);
    auto g = computeSpectrogram(mono, SampleRateHz{rate}, Window::Hann, 2048, hopO);
    if (!g.ok()) return;
    overview = std::move(g).value();
    overviewW = static_cast<int>(overview->frames);
    overviewTex = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                    SDL_TEXTUREACCESS_STATIC, overviewW, kOverH);
    if (!overviewTex) return;
    SDL_SetTextureScaleMode(overviewTex, SDL_SCALEMODE_LINEAR);
    refreshOverviewPixels();
  }

  void refreshOverviewPixels() {
    if (!overview || !overviewTex) return;
    const auto& g = *overview;
    std::vector<unsigned char> px(static_cast<std::size_t>(overviewW) * kOverH * 4);
    const double lo = 30.0, hi = std::min(20000.0, 0.5 * rate);
    for (int row = 0; row < kOverH; ++row) {
      const double f0 = lo * std::pow(hi / lo, 1.0 - (row + 1.0) / kOverH);
      const double f1 = lo * std::pow(hi / lo, 1.0 - static_cast<double>(row) / kOverH);
      std::size_t b0 = static_cast<std::size_t>(f0 / g.binHz + 0.5);
      std::size_t b1 = std::max(b0, static_cast<std::size_t>(f1 / g.binHz + 0.5));
      b1 = std::min(b1, g.bins - 1);
      b0 = std::min(b0, b1);
      for (int col = 0; col < overviewW; ++col) {
        double db = -300.0;
        for (std::size_t b = b0; b <= b1; ++b)
          db = std::max(db, g.at(static_cast<std::size_t>(col), b));
        const auto c = heatColorRgb((db - dbFloor) / (0.0 - static_cast<double>(dbFloor)));
        unsigned char* p = px.data() + (static_cast<std::size_t>(row) * static_cast<std::size_t>(overviewW) +
                                        static_cast<std::size_t>(col)) * 4;
        p[0] = c[0];
        p[1] = c[1];
        p[2] = c[2];
        p[3] = 255;
      }
    }
    SDL_UpdateTexture(overviewTex, nullptr, px.data(), overviewW * 4);
  }

  std::size_t fadeFrames(double fs) const {
    return std::max<std::size_t>(1, static_cast<std::size_t>(static_cast<double>(fadeMs) * 1e-3 * fs));
  }

  enum class Change { NewTrack, Repair, History };

  // Swap in the result only after configuration succeeds. For undo/redo,
  // st aliases undoTrack and the swap itself saves the alternate version.
  bool installTrack(std::vector<float>&& st, std::size_t frames, double fs, const std::string& name,
                    Change change = Change::NewTrack) {
    const bool edit = change != Change::NewTrack;
    if (edit && (!fileReady() || frames != e().trackFrames || fs != fileRate || st.size() != e().track.size()))
      return false;
    auto reader = SpliceReader<float>::create(2, fadeFrames(fs), static_cast<FadeCurve>(fadeCurve));
    if (!reader.ok() || frames == 0 || octaveBandsFor(fs).empty()) {
      status = "Cannot use " + name + ": empty, or sample rate too low.";
      return false;
    }
    stopMic();
    const SDL_AudioSpec spec{SDL_AUDIO_F32, 2, static_cast<int>(fs)};
    SDL_LockAudioStream(play);
    const bool resume = e().playing.exchange(false);
    const auto pos = edit ? e().shownPos.load() : 0;
    const bool atEnd = edit && e().ended.load();
    const bool built = e().buildProcessors(fs);
    if (!built || !SDL_SetAudioStreamFormat(play, &spec, nullptr) || !SDL_ClearAudioStream(play)) {
      const std::string error = built ? std::string("Cannot configure playback: ") + SDL_GetError()
                                      : "Cannot build the processors for " + name + ".";
      e().mode.store(kNone);
      SDL_UnlockAudioStream(play);
      returnToFile();
      audioError = error;
      return false;
    }
    e().track.swap(st);
    e().previewing.store(false);
    e().trackFrames = frames;
    e().reader = std::move(reader).value();
    e().reader->setSource(e().track.data(), frames);
    e().reader->setLooping(loop);
    e().reader->setPosition(static_cast<std::size_t>(pos));
    e().playRamp.setTarget(0.0, 0);
    e().seekTo.store(-1);
    e().shownPos.store(pos);
    e().ended.store(atEnd);
    if (!edit) {
      markA = markB = -1;
      e().loopA.store(-1);
      e().loopB.store(-1);
    }
    e().loopVersion.fetch_add(1);
    e().mode.store(kFile);
    SDL_UnlockAudioStream(play);
    ++trackGeneration;
    audioError.clear();
    if (!edit) {
      undoTrack = std::vector<float>{};
      noiseProfile.reset();
      selecting = haveBox = false;
      dragBand = -1;
    } else if (change == Change::Repair) {
      undoTrack = std::move(st);
    }
    redoAvailable = change == Change::History && !redoAvailable;
    trackName = name;
    trackSeconds = static_cast<double>(frames) / fs;
    fileRate = fs;
    sourceLtas = Spectrum{};
    match.reset();
    refLevels.clear();
    refName.clear();
    setSourceRate(fs);
    buildOverview();
    publish();
    e().playing.store(!edit || resume);
    return true;
  }

  void loadWav(const WavData& w, const std::string& name) {
    std::vector<float> st(w.frames * 2);
    const auto ch = static_cast<std::size_t>(w.channels);
    for (std::size_t i = 0; i < w.frames; ++i) {
      const double a = w.samples[i * ch];
      const double b = ch > 1 ? w.samples[i * ch + 1] : a;
      st[2 * i] = static_cast<float>(a);
      st[2 * i + 1] = static_cast<float>(b);
    }
    if (!installTrack(std::move(st), w.frames, w.rate.value(), name)) return;
    original = e().track;
    originalFrames = w.frames;
    originalRate = w.rate.value();
    originalName = name;
    char buf[512];
    std::snprintf(buf, sizeof buf, "%s: %d Hz, %d ch, %d-bit %s, %.2f s%s%s", name.c_str(),
                  static_cast<int>(w.rate.value()), w.channels, w.bitsPerSample,
                  w.isFloat ? "float" : "PCM", trackSeconds,
                  w.channels > 2 ? " (playing channels 1-2)" : "",
                  w.outOfRange > 0 ? " (some samples beyond full scale)" : "");
    status = buf;
  }

  static std::string baseName(const std::string& path) {
    const auto slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
  }

  void stopPreview() {
    modelPreview.cancel();
    if (job && job->kind == Job::Arrange && !job->mixExport) job->cancelled.store(true);
    SDL_LockAudioStream(play);
    e().stopTone();
    SDL_UnlockAudioStream(play);
    playingBeats = 0;
  }

  void acceptScore() {
    if (!incoming) return;
    stopPreview();
    scorePath = incoming->path;
    arrangement.replace(incoming->score);
    arrangement.saved = incoming->score;
    arrangement.message = "Opened " + baseName(incoming->path);
    ++scoreGeneration;
    incoming.reset();
  }

  void openScore(const std::string& path) {
    if (incoming || overwrite || dialogOpen || builder.dialogOpen()) {
      fileNotice = "Finish the current file choice before opening another score.";
      return;
    }
    auto score = app::music::openArrangement(path);
    selectView(3);
    if (!score) {
      arrangement.message = "Cannot read this arrangement. Your current score is unchanged.";
      return;
    }
    incoming.emplace(IncomingScore{std::move(*score), path});
    if (arrangement.score == arrangement.saved) acceptScore();
  }

  void loadPath(const std::string& path) {
    fileNotice.clear();
    if (incoming || overwrite || dialogOpen || builder.dialogOpen()) {
      fileNotice = "Finish the current file choice before opening another file.";
      return;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
      fileNotice = std::filesystem::is_directory(path, ec)
          ? "Choose an individual WAV or .mmusic file. Folders cannot be opened."
          : "Cannot open " + baseName(path) + ". Check the file name and read permissions.";
      status = fileNotice;
      return;
    }
    if (!SDL_strcasecmp(std::filesystem::path(path).extension().string().c_str(), ".mmusic"))
      return openScore(path);
    auto w = readWavFile(path);
    if (!w.ok()) {
      status = baseName(path) + ": " + errorText(w.error());
      if (arrangeView || tunerView || referenceView || builderView) fileNotice = status;
      return;
    }
    if (builderView || arrangeView || referenceView) selectView(0);
    modelPreview.cancel();
    recordingPath = path;
    loadWav(w.value(), baseName(path));
  }

  void loadDemo() {
    referenceView = false;
    paramsDirty = true;
    const WavData w = makeDemo();
    if (w.frames == 0) {
      status = "Demo synthesis failed.";
      return;
    }
    recordingPath.clear();
    loadWav(w, "Demo: plucked string root, fifth, octave");
  }

  void startMix(std::string path = {}, bool listen = false) {
    if (busy()) {
      arrangement.message = "Finish the current job before rendering.";
      return;
    }
    SDL_AudioSpec spec{};
    if (!SDL_GetAudioStreamFormat(play, &spec, nullptr)) {
      arrangement.message = SDL_GetError();
      lastJobFailed = true;
      return;
    }
    arrangement.message.clear();
    job = std::make_unique<Job>(trackGeneration);
    auto* j = job.get();
    j->kind = Job::Arrange;
    j->mixExport = !path.empty();
    const auto range = j->mixExport || listen ? app::music::BarRange{0,arrangement.score.bars}
                                              : arrangement.playbackRange();
    const auto note = listen ? app::music::Audition{arrangement.track, arrangement.listenTick()}
                             : app::music::Audition{};
    j->mixBeats = listen ? 0 : (range.end-range.first)*4;
    j->mixStart = range.first*8;
    j->mixRate = spec.freq;
    if (j->mixExport) path = withExtension(std::move(path), ".wav");
    j->destination = path;
    const int fs = j->mixExport ? 48000 : std::min(48000,spec.freq);
    j->thread = std::thread([j, path, fs, range, note, score=arrangement.score] {
      try {
        j->mixGrid = app::music::BeatGrid(score,fs);
        j->mix = app::music::renderArrangement(score, 440, fs, j->cancelled, range,
                                                &j->renderProgress, note);
        j->ok = j->mix.frames != 0;
        if (!j->ok) j->message = "No playable notes. Check the mix, active bars and note range.";
        else if (j->mixExport && !j->cancelled.load()) {
          j->ok = app::music::stageArrangement(j->mix, path, j->output, &j->cancelled);
          j->message = j->ok ? "Exported " + baseName(path) + " at 48 kHz, 24-bit stereo."
                             : "Could not write the mix. Choose a writable WAV file.";
        }
      } catch (const std::bad_alloc&) {
        j->ok = false;
        j->message = "Insufficient memory for this mix. Try a shorter passage.";
      }
      j->done.store(true);
    });
  }

  void finishMix(Job& j) {
    if (j.cancelled.load()) {
      j.ok = false;
      j.message = j.mixExport ? "Export cancelled." : "";
    } else if (j.ok && j.mixExport) {
      j.ok = j.output.publish();
      if (!j.ok) j.message = "Cannot replace the destination file.";
    } else if (j.ok && arrangeView && j.sourceGeneration == trackGeneration) {
      playingBeats = j.mixBeats;
      playingFirstTick = j.mixStart;
      playingGrid = j.mixGrid;
      SDL_LockAudioStream(play);
      e().swapPreview(j.mix.samples, j.mixRate, true, playingBeats && arrangement.repeat,
                      static_cast<int>(j.mix.rate.value()));
      SDL_UnlockAudioStream(play);
    }
    arrangement.message = j.message;
    lastJobFailed = !j.ok;
  }

  void previewNotes(const std::vector<int>& notes, bool arpeggiate = false, bool strum = false) {
    auto& error = tunerPanel.music.previewError;
    error.clear();
    const auto& performance = tunerPanel.performance;
    if (performance.voice == app::music::Voice::Orchestra &&
        std::all_of(performance.sections.begin(), performance.sections.end(), [](float v){ return v == 0; })) {
      error = "All sections are silent. Raise a level in Section mix or choose Reset mix.";
      return;
    }
    SDL_AudioSpec spec{};
    if (!SDL_GetAudioStreamFormat(play, &spec, nullptr)) {
      error = std::string("Cannot read the playback format: ") + SDL_GetError();
      return;
    }
    if (app::music::modeled(performance.voice)) {
      modelPreview.request(notes, tunerPanel.a4, spec.freq, performance, arpeggiate, strum);
      return;
    }
    modelPreview.cancel();
    auto w = app::music::instrumentTones(notes, tunerPanel.a4, spec.freq, performance, arpeggiate, strum);
    if (!w.frames) {
      error = "Cannot play these notes at this sample rate. Choose a lower note.";
      return;
    }
    SDL_LockAudioStream(play);
    e().swapPreview(w.samples,spec.freq,false,false,spec.freq);
    SDL_UnlockAudioStream(play);
  }

  void seek(double seconds) {
    if (!fileReady() || !std::isfinite(seconds)) return;
    resetTuner();
    const auto f = std::llround(
        std::clamp(seconds * rate, 0.0, static_cast<double>(e().trackFrames - 1)));
    SDL_LockAudioStream(play);
    e().previewing.store(false);
    e().seekTo.store(f);
    e().ended.store(false);
    e().shownPos.store(static_cast<std::uint64_t>(f));
    SDL_UnlockAudioStream(play);
  }

  void setPlaying(bool on) {
    if (!fileReady()) return;
    e().previewing.store(false);
    if (on) audioError.clear();
    if (on && e().ended.load()) seek(0.0);
    e().playing.store(on);
  }

  void stopPlayback() {
    setPlaying(false);
    seek(0.0);
  }

  void rebuildReader() {
    if (e().trackFrames == 0) return;
    auto r = SpliceReader<float>::create(2, fadeFrames(fileRate), static_cast<FadeCurve>(fadeCurve));
    if (!r.ok()) return;
    SDL_LockAudioStream(play);
    const std::size_t pos = e().reader ? e().reader->position() : 0;
    e().reader = std::move(r).value();
    e().reader->setSource(e().track.data(), e().trackFrames);
    e().reader->setLooping(loop);
    e().reader->setPosition(pos);
    e().loopVersion.fetch_add(1);  // re-apply A-B with the new fade length
    SDL_UnlockAudioStream(play);
    setLoopMarks();
  }

  bool validSelection() const {
    return markA >= 0 && markB > markA && static_cast<std::uint64_t>(markB) <= engine->trackFrames;
  }

  void setLoopMarks() {
    if (validSelection() && static_cast<std::size_t>(markB - markA) >= 2 * fadeFrames(fileRate)) {
      e().loopA.store(markA);
      e().loopB.store(markB);
    } else {
      e().loopA.store(-1);
      e().loopB.store(-1);
    }
    e().loopVersion.fetch_add(1, std::memory_order_release);
  }

  void refreshMics() {
    micIds.clear();
    micNames.clear();
    int count = 0;
    SDL_AudioDeviceID* ids = SDL_GetAudioRecordingDevices(&count);
    if (ids) {
      for (int i = 0; i < count; ++i) {
        const char* n = SDL_GetAudioDeviceName(ids[i]);
        micIds.push_back(ids[i]);
        micNames.push_back(n ? n : "(unnamed)");
      }
      SDL_free(ids);
    }
    if (!mic && std::find(micIds.begin(), micIds.end(), micChoice) == micIds.end())
      micChoice = SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
  }

  bool startMic(SDL_AudioDeviceID device = SDL_AUDIO_DEVICE_DEFAULT_RECORDING) {
    // SDL opens the new stream paused. Keep the current source if opening fails.
    const SDL_AudioSpec spec{SDL_AUDIO_F32, 1, static_cast<int>(app::kMicRate)};
    auto* candidate = SDL_OpenAudioDeviceStream(device, &spec, app::micCallback, engine.get());
    if (!candidate) {
      retryMic = true;
      audioError = std::string("Microphone unavailable: ") + SDL_GetError();
      return false;
    }
    stopMic();
    SDL_LockAudioStream(play);
    e().playing.store(false);
    e().previewing.store(false);
    e().mode.store(kNone);
    SDL_ClearAudioStream(play);
    SDL_UnlockAudioStream(play);
    mic = candidate;
    e().recordingFailed.store(false);
    e().inputPeak.store(0.0f);
    if (!e().buildProcessors(app::kMicRate)) {
      returnToFile();
      audioError = "Cannot build the processors for the microphone.";
      return false;
    }
    setSourceRate(app::kMicRate, 1);
    publish();
    e().mode.store(kMic);
    if (!SDL_ResumeAudioStreamDevice(mic)) {
      const std::string error = SDL_GetError();
      returnToFile();
      retryMic = true;
      audioError = "Cannot start microphone: " + error;
      return false;
    }
    lastInput = now();
    micChoice = device;
    audioError.clear();
    status = "Microphone audio is analyzed only. It is not played back.";
    return true;
  }

  void recordingDeviceChanged(const SDL_AudioDeviceEvent& event) {
    if (event.type == SDL_EVENT_AUDIO_DEVICE_REMOVED && mic &&
        (event.which == micChoice || event.which == SDL_GetAudioStreamDevice(mic))) {
      returnToFile();
      micChoice = SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
      retryMic = true;
      audioError = "Microphone disconnected. Choose Microphone to retry.";
    }
    refreshMics();
    tunerPanel.calibration.reset();
    resetTuner();
  }

  // ============================================================== jobs ==
  bool busy() const { return job != nullptr; }

  void startTransform() {
    if (busy() || !fileReady() || original.empty()) return;
    job = std::make_unique<Job>(trackGeneration);
    job->kind = Job::Transform;
    char suffix[80];
    std::snprintf(suffix, sizeof suffix, " [%+.1f st, %.0f%%, %s]",
                  static_cast<double>(shiftSemis), static_cast<double>(tempoPct),
                  method == 0 ? "PSOLA" : method == 1 ? "vocoder" : method == 2 ? "PGHI" : "hybrid");
    job->renderName = originalName + suffix;
    const double p = std::pow(2.0, static_cast<double>(shiftSemis) / 12.0);
    const double t = 100.0 / static_cast<double>(tempoPct);
    const bool usePsola = method == 0;
    // 1 classic locked vocoder (D28), 2 PGHI (D36), 3 hybrid HPSS (D36).
    const TsmMethod tsm = method == 2 ? TsmMethod::Pghi
                          : method == 3 ? TsmMethod::Hybrid
                                        : TsmMethod::ClassicLocked;
    Job* j = job.get();
    job->thread = std::thread([j, src = original, frames = originalFrames, fs = originalRate, p, t,
                               usePsola, tsm] {
      const SampleRateHz r{fs};
      auto run = [&](const std::vector<double>& x) -> Result<std::vector<double>, QuantityError> {
        if (usePsola) return psola(x, r, p, t);
        std::vector<double> y = x;
        if (std::fabs(t - 1.0) > 1e-9) {
          auto st = timeStretch(y, t, tsm);
          if (!st.ok()) return st;
          y = std::move(st).value();
        }
        if (std::fabs(p - 1.0) > 1e-9) return pitchShift(y, r, p, tsm);
        return Result<std::vector<double>, QuantityError>::success(std::move(y));
      };
      std::vector<double> l(frames), rr(frames);
      bool stereo = false;
      for (std::size_t i = 0; i < frames; ++i) {
        l[i] = static_cast<double>(src[2 * i]);
        rr[i] = static_cast<double>(src[2 * i + 1]);
        if (l[i] != rr[i]) stereo = true;
      }
      if (usePsola && stereo)  // PSOLA assumes one periodic source: mono mix
        for (std::size_t i = 0; i < frames; ++i) l[i] = 0.5 * (l[i] + rr[i]);
      auto a = run(l);
      if (!a.ok()) {
        j->message = "Transform failed (the signal may be too short or unvoiced).";
        j->done.store(true);
        return;
      }
      std::vector<double> b;
      if (stereo && !usePsola) {
        auto rb = run(rr);
        if (!rb.ok() || rb.value().size() != a.value().size()) {
          j->message = "Transform failed on the right channel.";
          j->done.store(true);
          return;
        }
        b = std::move(rb).value();
      }
      const auto& ya = a.value();
      j->frames = ya.size();
      j->track.resize(2 * ya.size());
      for (std::size_t i = 0; i < ya.size(); ++i) {
        j->track[2 * i] = static_cast<float>(ya[i]);
        j->track[2 * i + 1] = static_cast<float>(b.empty() ? ya[i] : b[i]);
      }
      j->rate = fs;
      j->ok = true;
      j->done.store(true);
    });
    status = usePsola ? "Rendering (PSOLA)..." : "Rendering (phase vocoder)...";
  }

  void startMatchAnalysis(const std::string& refPath) {
    if (busy() || !fileReady()) {
      status = "Load a track first, then pick a reference.";
      return;
    }
    job = std::make_unique<Job>(trackGeneration);
    job->kind = Job::MatchAnalysis;
    Job* j = job.get();
    job->message = baseName(refPath);
    job->thread = std::thread([j, mono = monoOf(e().track, e().trackFrames), fs = rate,
                               bands = thirdBandsFor(rate), refPath] {
      auto s = longTermSpectrum(mono, SampleRateHz{fs}, 8192);
      auto w = readWavFile(refPath);
      if (!s.ok() || !w.ok()) {
        j->message = "Match: cannot analyse (" +
                     std::string(w.ok() ? "track too short" : errorText(w.error())) + ")";
        j->done.store(true);
        return;
      }
      auto rs = longTermSpectrum(w.value().mono(), w.value().rate, 8192);
      if (!rs.ok()) {
        j->message = "Match: reference too short.";
        j->done.store(true);
        return;
      }
      j->sourceLtas = std::move(s).value();
      j->referenceLevels = bandLevels(rs.value(), bands);
      j->ok = true;
      j->done.store(true);
    });
    status = "Analysing track and reference...";
  }

  void pollJob() {
    // Release completed long mixes even when the user never starts another
    // preview. Only the UI installs buffers. The callback can still be
    // finishing its last read when another UI action stops playback.
    if (!e().previewing.load() && e().tone.capacity()>1024*1024) {
      std::vector<double> finished;
      SDL_LockAudioStream(play);
      e().tone.swap(finished);
      e().tonePos=e().toneLimit=e().stopFrames=e().introFrames=0;
      SDL_UnlockAudioStream(play);
    }
    if (!job || !job->done.load()) return;
    job->thread.join();
    Job& j = *job;
    if (j.kind == Job::Arrange) {
      finishMix(j);
      job.reset();
      return;
    }
    // Publish only from the UI thread. Closing the window or cancelling
    // before this point discards the staged output and preserves the old file.
    if (j.kind == Job::Export) {
      if (j.cancelled.load()) {
        j.ok = false;
        j.message = "Export cancelled.";
      } else if (j.ok && !j.output.publish()) {
        j.ok = false;
        j.message = "Export failed. Cannot replace the destination file.";
      }
    }
    lastJobFailed = !j.ok;
    // A drop or a new reference recording can replace the source mid-job.
    if (j.sourceGeneration != trackGeneration) {
      if (j.kind != Job::Export) lastJobFailed = true;
      if (j.kind == Job::Export) lastExport = j.message;
      job.reset();
      return;
    }
    if (!j.ok || j.kind == Job::Export) {
      status = j.message;
      if (j.kind == Job::Export) lastExport = j.message;
    } else if (j.kind == Job::Transform) {
      lastJobFailed = !installTrack(std::move(j.track), j.frames, j.rate, j.renderName);
      if (!lastJobFailed) status = "Rendered: " + j.renderName;
    } else if (j.kind == Job::Repair) {
      lastJobFailed = !installTrack(std::move(j.track), j.frames, j.rate, trackName, Change::Repair);
      if (!lastJobFailed) status = "Repair: " + j.message;
    } else if (j.kind == Job::MatchAnalysis) {
      sourceLtas = std::move(j.sourceLtas);
      refLevels = std::move(j.referenceLevels);
      refName = j.message;
      eq.mode = EqMode::Match;
      redesignMatch();
      paramsDirty = true;
      lastJobFailed = !match;
      status = match ? "Match EQ designed from " + refName : "Match EQ design failed.";
    }
    job.reset();
  }

  // ============================================================ drawing ==
  static float xOfFreq(double f, float x0, float w, double lo, double hi) {
    return x0 + w * static_cast<float>(std::log(f / lo) / std::log(hi / lo));
  }
  static double freqOfX(float x, float x0, float w, double lo, double hi) {
    return lo * std::pow(hi / lo, static_cast<double>((x - x0) / w));
  }
  static float yOfDb(double db, float y0, float h, double lo, double hi) {
    const double t = std::clamp((db - lo) / (hi - lo), 0.0, 1.0);
    return y0 + h * static_cast<float>(1.0 - t);
  }

  void drawDbGrid(ImDrawList* d, ImVec2 p0, ImVec2 p1, double lo, double hi, double step) {
    const float h = p1.y - p0.y;
    float labelBottom = p1.y;
    for (double db = std::ceil(lo / step) * step; db <= hi + 1e-9; db += step) {
      const float y = yOfDb(db, p0.y, h, lo, hi);
      d->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), IM_COL32(255, 255, 255, 28));
      if (y > labelBottom || y - ImGui::GetFontSize() < p0.y) continue;
      char buf[16];
      std::snprintf(buf, sizeof buf, "%.0f", db);
      d->AddText(ImVec2(p0.x + 3.0f, y - ImGui::GetFontSize()), IM_COL32(200, 200, 210, 140), buf);
      labelBottom = y - ImGui::GetTextLineHeight() - 2.0f;
    }
  }

  static void tooltipAtMouse(const char* text, auto... args) {
    if (!ImGui::BeginTooltip()) return;
    const float width = std::min(40.0f * ImGui::GetFontSize(), ImGui::GetIO().DisplaySize.x * 0.8f);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width);
    if constexpr (sizeof...(args) == 0) ImGui::TextUnformatted(text);
    else ImGui::Text(text, args...);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
  }

  void drawOverview(ImVec2 size) {
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("overview", size);
    const ImVec2 p1(p0.x + size.x, p0.y + size.y);
    d->AddRectFilled(p0, p1, IM_COL32(14, 12, 30, 255));
    if (overviewTex)
      d->AddImage(ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<std::intptr_t>(overviewTex))), p0,
                  p1);
    if (trackSeconds <= 0.0 || e().trackFrames == 0) return;
    auto xOfFrame = [&](double f) {
      return p0.x + size.x * static_cast<float>(f / static_cast<double>(e().trackFrames));
    };
    if (markA >= 0 || markB >= 0) {
      const float xa = markA >= 0 ? xOfFrame(static_cast<double>(markA)) : p0.x;
      const float xb = markB >= 0 ? xOfFrame(static_cast<double>(markB)) : p1.x;
      d->AddRectFilled(ImVec2(xa, p0.y), ImVec2(xb, p1.y), IM_COL32(120, 200, 255, 40));
      if (markA >= 0) d->AddLine(ImVec2(xa, p0.y), ImVec2(xa, p1.y), IM_COL32(120, 200, 255, 220), 2.0f);
      if (markB >= 0) d->AddLine(ImVec2(xb, p0.y), ImVec2(xb, p1.y), IM_COL32(120, 200, 255, 220), 2.0f);
    }
    const float xp = xOfFrame(static_cast<double>(e().shownPos.load()));
    d->AddLine(ImVec2(xp, p0.y), ImVec2(xp, p1.y), IM_COL32(255, 255, 255, 230), 2.0f);
    d->AddText(nullptr, 0.0f, ImVec2(p0.x + 4.0f, p0.y + 2.0f), IM_COL32(255, 255, 255, 200),
               "Click to seek. Shift+drag to select a region for repair.", nullptr, size.x - 8.0f);
    const double lo = 30.0, hi = std::min(20000.0, 0.5 * rate);
    auto tOf = [&](float x) {
      return std::clamp(trackSeconds * static_cast<double>((x - p0.x) / size.x), 0.0, trackSeconds);
    };
    auto fOf = [&](float y) {
      return lo * std::pow(hi / lo, std::clamp(static_cast<double>((p1.y - y) / size.y), 0.0, 1.0));
    };
    auto yOfF = [&](double f) {
      return p1.y - size.y * static_cast<float>(std::log(f / lo) / std::log(hi / lo));
    };
    const ImVec2 m = ImGui::GetMousePos();
    // D34 spectral repair: shift+drag selects a time x frequency box.
    if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && ImGui::GetIO().KeyShift) {
      selecting = true;
      dragT = tOf(m.x);
      dragF = fOf(m.y);
    }
    if (selecting) {
      const double t = tOf(m.x), f = fOf(m.y);
      boxT0 = std::min(dragT, t);
      boxT1 = std::max(dragT, t);
      boxF0 = std::min(dragF, f);
      boxF1 = std::max(dragF, f);
      haveBox = boxT1 - boxT0 > 0.01 && boxF1 / boxF0 > 1.05;
      if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) selecting = false;
    }
    if (haveBox) {
      const ImVec2 a(xOfFrame(boxT0 * rate), yOfF(boxF1)), b(xOfFrame(boxT1 * rate), yOfF(boxF0));
      d->AddRectFilled(a, b, IM_COL32(255, 220, 120, 45));
      d->AddRect(a, b, IM_COL32(255, 220, 120, 230), 0.0f, 0, 2.0f);
    }
    if (ImGui::IsItemHovered() && !selecting) {
      const double t = tOf(m.x), f = fOf(m.y);
      char buf[96];
      std::snprintf(buf, sizeof buf, "%.2f s, %s  (click: seek, crossfaded)", t, hzText(f).c_str());
      tooltipAtMouse(buf);
      if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyShift) seek(t);
    }
  }

  // ============================================================= repair ==
  void learnNoiseFromSelection() {
    if (!fileReady()) return;
    std::size_t a = 0, b = std::min<std::size_t>(e().trackFrames, static_cast<std::size_t>(rate));
    if (markA >= 0 || markB >= 0) {
      if (!validSelection()) {
        status = "Set A before B or clear both to use the first second.";
        return;
      }
      a = static_cast<std::size_t>(markA);
      b = static_cast<std::size_t>(markB);
    }
    std::vector<double> mono(b - a);
    for (std::size_t i = a; i < b; ++i)
      mono[i - a] = 0.5 * (static_cast<double>(e().track[2 * i]) + static_cast<double>(e().track[2 * i + 1]));
    auto p = learnNoiseProfile(mono, 2048);
    if (p.ok()) {
      noiseProfile = std::move(p).value();
      char buf[128];
      std::snprintf(buf, sizeof buf, "Noise profile learned from %.2f s (%s).",
                    static_cast<double>(b - a) / rate, validSelection() ? "A-B" : "first second");
      status = buf;
    } else {
      status = "Noise profile: select at least 2048 samples of noise (A-B).";
    }
  }

  void toggleRepairHistory() {
    if (busy() || !fileReady() || undoTrack.empty()) return;
    if (installTrack(std::move(undoTrack), e().trackFrames, fileRate, trackName, Change::History))
      status = redoAvailable ? "Repair undone." : "Repair redone.";
  }

  // The worker owns a snapshot. Only a successful repair changes history.
  void startRepair(bool denoiseJob) {
    if (busy() || !fileReady()) return;
    if (denoiseJob && !noiseProfile) {
      status = "Learn a noise profile first.";
      return;
    }
    if (!denoiseJob && !haveBox) {
      status = "Shift+drag on the whole-track view to select a region first.";
      return;
    }
    job = std::make_unique<Job>(trackGeneration);
    job->kind = Job::Repair;
    Job* j = job.get();
    const auto prof = noiseProfile ? *noiseProfile : NoiseProfile{};
    const auto meth = static_cast<DenoiseMethod>(denoiseMethod);
    const double red = static_cast<double>(denoiseReduction);
    const double t0 = boxT0, t1 = boxT1, f0 = boxF0, f1 = boxF1, g = static_cast<double>(boxGainDb);
    job->thread = std::thread([j, src = e().track, frames = e().trackFrames, fs = rate, prof, meth,
                               red, t0, t1, f0, f1, g, denoiseJob] {
      std::vector<double> ch[2] = {std::vector<double>(frames), std::vector<double>(frames)};
      for (std::size_t i = 0; i < frames; ++i) {
        ch[0][i] = static_cast<double>(src[2 * i]);
        ch[1][i] = static_cast<double>(src[2 * i + 1]);
      }
      for (auto& c : ch) {
        auto r = denoiseJob ? denoise(c, prof, meth, red)
                            : spectralGainRegion(c, SampleRateHz{fs}, t0, t1, f0, f1, g);
        if (!r.ok()) {
          j->message = "Repair failed.";
          j->done.store(true);
          return;
        }
        c = std::move(r).value();
      }
      j->track.resize(2 * frames);
      for (std::size_t i = 0; i < frames; ++i) {
        j->track[2 * i] = static_cast<float>(ch[0][i]);
        j->track[2 * i + 1] = static_cast<float>(ch[1][i]);
      }
      j->frames = frames;
      j->rate = fs;
      j->ok = true;
      j->message = denoiseJob ? "noise reduced" : "region repaired";
      j->done.store(true);
    });
    status = denoiseJob ? "Reducing noise..." : "Repairing region...";
  }

  void panelRepair() {
    ImGui::SeparatorText("Noise reduction");
    ImGui::TextWrapped("1. Set A-B around a stretch of noise only (or use the first second). "
                       "2. Learn. 3. Apply to the track.");
    ImGui::BeginDisabled(busy() || !fileReady());
    if (ImGui::Button("Learn noise profile")) learnNoiseFromSelection();
    const char* profileState = noiseProfile ? "profile ready" : "no profile";
    app::ui::sameLineIfFits(ImGui::CalcTextSize(profileState).x);
    ImGui::TextDisabled("%s", profileState);
    static const char* methods[] = {"Spectral subtraction", "MMSE-STSA", "MMSE-LSA"};
    panelCombo("Method", &denoiseMethod, methods);
    if (ImGui::IsItemHovered()) tooltipAtMouse("%s", denoiseMethod == 0 ? "Boll/Berouti" : "Ephraim-Malah");
    panelSlider("Reduction", &denoiseReduction, 3.0f, 40.0f, "%.0f dB max");
    if (ImGui::IsItemHovered())
      tooltipAtMouse("The gain floor: no bin is pulled down more than this.\n"
                        "Lower values keep more natural texture (less 'musical noise').");
    if (ImGui::Button("Apply noise reduction")) startRepair(true);
    ImGui::SeparatorText("Spectral repair");
    ImGui::TextWrapped("Shift+drag on the whole-track spectrogram to select a time x frequency "
                       "box, then attenuate it (e.g. a cough, a squeak, a hum burst).");
    if (haveBox) {
      ImGui::PushTextWrapPos();
      ImGui::TextDisabled("box: %.2f-%.2f s, %.0f-%.0f Hz", boxT0, boxT1, boxF0, boxF1);
      ImGui::PopTextWrapPos();
    }
    panelSlider("Gain in box", &boxGainDb, -60.0f, 0.0f, "%.0f dB");
    if (ImGui::Button("Apply to box")) startRepair(false);
    app::ui::sameLineIfFits(app::ui::buttonWidth("Clear box"));
    if (ImGui::Button("Clear box")) haveBox = false;
    ImGui::Separator();
    ImGui::BeginDisabled(undoTrack.empty());
    if (ImGui::Button(redoAvailable ? "Redo repair" : "Undo last repair")) toggleRepairHistory();
    ImGui::EndDisabled();
    ImGui::EndDisabled();
  }

  void drawBars(ImVec2 size) {
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("bars", size);
    const float labelH = ImGui::GetFontSize() + 4.0f;
    const ImVec2 p1(p0.x + size.x, p0.y + size.y - labelH);
    d->AddRectFilled(p0, ImVec2(p1.x, p0.y + size.y), IM_COL32(14, 12, 30, 255));
    const double lo = dbFloor, hi = 0.0;
    drawDbGrid(d, p0, p1, lo, hi, 10.0);
    if (!analyzer) return;
    const auto& disp = analyzer->display();
    const auto& peaks = analyzer->peaks();
    const auto& raw = analyzer->raw();
    const std::size_t n = disp.size();
    const float axis = ImGui::CalcTextSize("-140").x + 8.0f;
    if (n == 0 || size.x <= axis) return;
    const float slot = (size.x - axis) / static_cast<float>(n);
    float nextLabel = p0.x;
    const float gap = std::max(1.0f, slot * 0.18f);
    const float h = p1.y - p0.y;
    for (std::size_t i = 0; i < n; ++i) {
      const float x0 = p0.x + axis + slot * static_cast<float>(i) + gap * 0.5f;
      const float x1 = x0 + slot - gap;
      if (raw[i].bins == 0) {
        d->AddRect(ImVec2(x0, p0.y + 2.0f), ImVec2(x1, p1.y), IM_COL32(120, 120, 140, 60));
      } else {
        const float y = yOfDb(disp[i], p0.y, h, lo, hi);
        const double t = std::clamp((disp[i] - lo) / (hi - lo), 0.0, 1.0);
        d->AddRectFilledMultiColor(ImVec2(x0, y), ImVec2(x1, p1.y), heat(0.25 + 0.75 * t),
                                   heat(0.25 + 0.75 * t), heat(0.2), heat(0.2));
        if (peaks[i] > lo) {
          const float yp = yOfDb(peaks[i], p0.y, h, lo, hi);
          d->AddLine(ImVec2(x0, yp), ImVec2(x1, yp), IM_COL32(252, 240, 170, 230), 2.0f);
        }
      }
      if (static_cast<int>(i) % (bandsPerOctave == 3 ? 3 : 1) == 0) {
        const std::string lab = bandLabel(raw[i].band.center.value());
        const float tw = ImGui::CalcTextSize(lab.c_str()).x;
        const float left = std::min(0.5f * (x0 + x1 - tw), p1.x - tw);
        if (left >= nextLabel) {
          d->AddText(ImVec2(left, p1.y + 2.0f), IM_COL32(200, 200, 210, 200), lab.c_str());
          nextLabel = left + tw + ImGui::GetStyle().ItemInnerSpacing.x;
        }
      }
    }
    if (ImGui::IsItemHovered()) {
      const ImVec2 m = ImGui::GetMousePos();
      const int i = static_cast<int>(std::floor((m.x - p0.x - axis) / slot));
      if (i >= 0 && i < static_cast<int>(n)) {
        const auto k = static_cast<std::size_t>(i);
        char buf[128];
        std::snprintf(buf, sizeof buf, "%s Hz band: %.1f dB (peak %.1f dB)",
                      bandLabel(raw[k].band.center.value()).c_str(), disp[k], peaks[k]);
        tooltipAtMouse(buf);
      }
    }
  }

  void drawSpectrum(ImVec2 size, double dt) {
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("spectrum", size);
    // Keep the trace and draggable EQ curve clear of both axes, as in the bar chart.
    const ImVec2 p0(origin.x + ImGui::CalcTextSize("-140").x + 8.0f, origin.y);
    const ImVec2 p1(origin.x + size.x, origin.y + size.y - ImGui::GetFontSize() - 4.0f);
    const float w = p1.x - p0.x, h = p1.y - p0.y;
    if (w <= 0.0f || h <= 0.0f) return;
    const bool hovered = ImGui::IsItemHovered() && ImGui::IsMouseHoveringRect(p0, p1);
    const bool active = ImGui::IsItemActive();
    const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
    d->AddRectFilled(origin, ImGui::GetItemRectMax(), IM_COL32(14, 12, 30, 255));
    const double lo = dbFloor, hi = 0.0;
    const double fLo = 20.0, fHi = std::min(20000.0, 0.5 * rate);
    drawDbGrid(d, origin, p1, lo, hi, 20.0);
    float nextLabel = p0.x;
    for (double f : {50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0}) {
      if (f > fHi) break;
      const float x = xOfFreq(f, p0.x, w, fLo, fHi);
      d->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), IM_COL32(255, 255, 255, 22));
      const std::string label = bandLabel(f);
      const float textW = ImGui::CalcTextSize(label.c_str()).x;
      const float left = std::min(x + 2.0f, p1.x - textW);
      if (left >= nextLabel) {
        d->AddText(ImVec2(left, p1.y + 2.0f), IM_COL32(200, 200, 210, 200), label.c_str());
        nextLabel = left + textW + ImGui::GetStyle().ItemInnerSpacing.x;
      }
    }
    const int cols = std::max(2, static_cast<int>(w));
    if (lineDb.size() != static_cast<std::size_t>(cols)) lineDb.assign(static_cast<std::size_t>(cols), -300.0f);
    if (analyzer && !analyzer->spectrum().amplitude.empty()) {
      const auto& s = analyzer->spectrum();
      for (int c = 0; c < cols; ++c) {
        const double f0 = fLo * std::pow(fHi / fLo, c / static_cast<double>(cols));
        const double f1 = fLo * std::pow(fHi / fLo, (c + 1) / static_cast<double>(cols));
        std::size_t k0 = static_cast<std::size_t>(std::floor(f0 / s.binHz + 0.5));
        std::size_t k1 = std::max(k0, static_cast<std::size_t>(std::floor(f1 / s.binHz + 0.5)));
        double a = 0.0;
        for (std::size_t k = k0; k <= k1 && k < s.amplitude.size(); ++k) a = std::max(a, s.amplitude[k]);
        const float db = a > 0.0 ? static_cast<float>(20.0 * std::log10(a)) : -300.0f;
        float& v = lineDb[static_cast<std::size_t>(c)];
        v = std::max(db, v - static_cast<float>(60.0 * dt));
      }
      std::vector<ImVec2> pts(static_cast<std::size_t>(cols));
      for (int c = 0; c < cols; ++c)
        pts[static_cast<std::size_t>(c)] = ImVec2(p0.x + static_cast<float>(c) + 0.5f,
                                                  yOfDb(lineDb[static_cast<std::size_t>(c)], p0.y, h, lo, hi));
      for (int c = 0; c + 1 < cols; ++c) {
        const auto& a = pts[static_cast<std::size_t>(c)];
        const auto& b = pts[static_cast<std::size_t>(c + 1)];
        d->AddQuadFilled(a, b, ImVec2(b.x, p1.y), ImVec2(a.x, p1.y), IM_COL32(205, 55, 80, 60));
      }
      d->AddPolyline(pts.data(), cols, IM_COL32(245, 150, 40, 255), ImDrawFlags_None, 1.5f);
    }
    // EQ response on a +/-18 dB right-hand scale.
    constexpr double kEqScale = 18.0;
    if (eq.on && !curveHz.empty()) {
      const float y0 = yOfDb(0.0, p0.y, h, -kEqScale, kEqScale);
      d->AddLine(ImVec2(p0.x, y0), ImVec2(p1.x, y0), IM_COL32(120, 200, 255, 60));
      std::vector<ImVec2> eqPts;
      for (std::size_t k = 0; k < curveHz.size(); ++k)
        if (curveHz[k] <= fHi)
          eqPts.emplace_back(xOfFreq(curveHz[k], p0.x, w, fLo, fHi),
                             yOfDb(curveDb[k], p0.y, h, -kEqScale, kEqScale));
      d->AddPolyline(eqPts.data(), static_cast<int>(eqPts.size()), IM_COL32(120, 200, 255, 220),
                     ImDrawFlags_None, 2.0f);
      const char* caption = "EQ (+/-18 dB)";
      d->AddText(ImVec2(p1.x - ImGui::CalcTextSize(caption).x - 4.0f, p0.y + 2.0f),
                 IM_COL32(120, 200, 255, 200), caption);
    }
    // Parametric nodes: drag = frequency/gain, wheel = Q.
    const ImVec2 m = ImGui::GetMousePos();
    if (eq.mode == EqMode::Parametric && eq.on) {
      int nearest = -1;
      float nearestD = 14.0f;
      for (std::size_t i = 0; i < eq.pbands.size(); ++i) {
        const auto& b = eq.pbands[i];
        if (!b.on) continue;
        const float x = xOfFreq(std::clamp(static_cast<double>(b.freq), fLo, fHi), p0.x, w, fLo, fHi);
        const float y =
            yOfDb(hasGain(b.type) ? static_cast<double>(b.gain) : 0.0, p0.y, h, -kEqScale, kEqScale);
        const bool sel = static_cast<int>(i) == dragBand;
        d->AddCircleFilled(ImVec2(x, y), sel ? 7.0f : 5.5f, IM_COL32(120, 200, 255, sel ? 255 : 200));
        char num[8];
        std::snprintf(num, sizeof num, "%d", static_cast<int>(i + 1));
        const float textW = ImGui::CalcTextSize(num).x;
        const float labelX = x + 7.0f + textW <= p1.x ? x + 7.0f : x - 7.0f - textW;
        const float labelY = std::max(p0.y, y - ImGui::GetTextLineHeight() - 3.0f);
        d->AddText(ImVec2(labelX, labelY), IM_COL32(220, 235, 255, 230), num);
        const float dd = std::hypot(m.x - x, m.y - y);
        if (dd < nearestD) {
          nearestD = dd;
          nearest = static_cast<int>(i);
        }
      }
      if (clicked) dragBand = nearest;
      if (!active && !ImGui::IsMouseDown(ImGuiMouseButton_Left) && !hovered) dragBand = -1;
      if (active && dragBand >= 0) {
        auto& b = eq.pbands[static_cast<std::size_t>(dragBand)];
        b.freq = static_cast<float>(std::clamp(freqOfX(m.x, p0.x, w, fLo, fHi), 10.0, 0.45 * rate));
        if (hasGain(b.type)) {
          const double t = 1.0 - static_cast<double>((m.y - p0.y) / h);
          b.gain = static_cast<float>(std::clamp(-kEqScale + 2.0 * kEqScale * t, -18.0, 18.0));
        }
        paramsDirty = true;
      }
      const int wheelBand = dragBand >= 0 ? dragBand : nearest;
      if (hovered && wheelBand >= 0 && ImGui::GetIO().MouseWheel != 0.0f) {
        auto& b = eq.pbands[static_cast<std::size_t>(wheelBand)];
        b.q = std::clamp(b.q * std::pow(1.15f, ImGui::GetIO().MouseWheel), 0.1f, 30.0f);
        paramsDirty = true;
      }
    }
    if (hovered) {
      const double f = freqOfX(m.x, p0.x, w, fLo, fHi);
      double lvl = -300.0;
      if (analyzer && !analyzer->spectrum().amplitude.empty()) {
        const auto& s = analyzer->spectrum();
        const auto k = static_cast<std::size_t>(f / s.binHz + 0.5);
        if (k < s.amplitude.size() && s.amplitude[k] > 0.0) lvl = 20.0 * std::log10(s.amplitude[k]);
      }
      char lv[32];
      if (lvl < static_cast<double>(dbFloor))
        std::snprintf(lv, sizeof lv, "below %.0f dBFS", static_cast<double>(dbFloor));
      else
        std::snprintf(lv, sizeof lv, "%.1f dBFS", lvl);
      char buf[160];
      std::snprintf(buf, sizeof buf, "%s  (%s)  %s%s", hzText(f).c_str(), noteText(f).c_str(), lv,
                    eq.mode == EqMode::Parametric ? "\ndrag a node: freq/gain, wheel: Q" : "");
      tooltipAtMouse(buf);
    }
  }

  void drawSpectrogram(ImVec2 size) {
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("gram", size);
    const ImVec2 p1(p0.x + size.x, p0.y + size.y);
    if (gramTex && gramDirty) {
      SDL_UpdateTexture(gramTex, nullptr, gramPixels.data(), kGramW * 4);
      gramDirty = false;
    }
    if (gramTex)
      d->AddImage(ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<std::intptr_t>(gramTex))), p0, p1);
    const double lo = 30.0, hi = std::min(20000.0, 0.5 * rate);
    for (double f : {100.0, 1000.0, 10000.0}) {
      if (f > hi) break;
      const float y = p1.y - (p1.y - p0.y) * static_cast<float>(std::log(f / lo) / std::log(hi / lo));
      d->AddLine(ImVec2(p0.x, y), ImVec2(p0.x + 8.0f, y), IM_COL32(255, 255, 255, 160));
      const float top = std::clamp(y - 0.5f * ImGui::GetFontSize(), p0.y, p1.y - ImGui::GetFontSize());
      d->AddText(ImVec2(p0.x + 10.0f, top), IM_COL32(255, 255, 255, 170),
                 bandLabel(f).c_str());
    }
    char buf[64];
    std::snprintf(buf, sizeof buf, "live, last %.1f s", static_cast<double>(kGramW) * static_cast<double>(hop) / rate);
    d->AddText(ImVec2(p1.x - ImGui::CalcTextSize(buf).x - 4.0f, p0.y + 2.0f), IM_COL32(255, 255, 255, 170), buf);
    if (ImGui::IsItemHovered()) {
      const ImVec2 m = ImGui::GetMousePos();
      const double f = lo * std::pow(hi / lo, static_cast<double>((p1.y - m.y) / size.y));
      const double ago =
          static_cast<double>((p1.x - m.x) / size.x) * kGramW * static_cast<double>(hop) / rate;
      char tip[96];
      std::snprintf(tip, sizeof tip, "%s (%s), %.2f s ago", hzText(f).c_str(), noteText(f).c_str(), ago);
      tooltipAtMouse(tip);
    }
  }

  void drawVMeter(const char* id, ImVec2 size, double v1, double v2, double lo, double hi, bool clip) {
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, size);
    const ImVec2 p1(p0.x + size.x, p0.y + size.y);
    d->AddRectFilled(p0, p1, IM_COL32(14, 12, 30, 255));
    const float h = size.y - 18.0f;
    const float mid = p0.x + 0.5f * size.x;
    d->AddRectFilled(ImVec2(p0.x + 4.0f, yOfDb(v1, p0.y + 18.0f, h, lo, hi)), ImVec2(mid - 2.0f, p1.y), heat(0.55));
    d->AddRectFilled(ImVec2(mid + 2.0f, yOfDb(v2, p0.y + 18.0f, h, lo, hi)), ImVec2(p1.x - 4.0f, p1.y), heat(0.8));
    d->AddRectFilled(p0, ImVec2(p1.x, p0.y + 14.0f), clip ? IM_COL32(230, 40, 40, 255) : IM_COL32(60, 20, 20, 255));
    for (double db = lo; db <= hi; db += 12.0) {
      const float y = yOfDb(db, p0.y + 18.0f, h, lo, hi);
      d->AddLine(ImVec2(p0.x, y), ImVec2(p0.x + 3.0f, y), IM_COL32(255, 255, 255, 120));
    }
    if (ImGui::IsItemHovered()) {
      char buf[96];
      std::snprintf(buf, sizeof buf, "RMS %.1f dBFS | peak %.1f dBFS%s", v1, v2, clip ? "\nCLIPPED" : "");
      tooltipAtMouse(buf);
    }
  }

  // BS.1770 / EBU R128 readout of the output (what you hear).
  void drawLoudness() {
    auto fmt = [](double v, const char* unit) {
      char b[32];
      if (v <= kLoudnessFloor + 1.0)
        std::snprintf(b, sizeof b, "  --  %s", unit);
      else
        std::snprintf(b, sizeof b, "%6.1f %s", v, unit);
      return std::string(b);
    };
    if (!loudness) return;
    const auto& m = *loudness;
    const double tp = m.truePeakDbtp();
    // Wrap between readings, keeping each value beside its label and unit.
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, ImGui::GetStyle().ItemInnerSpacing.y);
    app::ui::caption(loudnessChannels == 1 ? "Loudness (BS.1770, mono)" : "Loudness (BS.1770)");
    auto reading = [](const std::string& text) {
      app::ui::sameLineIfFits(ImGui::CalcTextSize(text.c_str()).x);
      ImGui::TextUnformatted(text.c_str());
    };
    reading("M " + fmt(m.momentaryLufs(), "LUFS"));
    reading("S " + fmt(m.shortTermLufs(), "LUFS"));
    reading("I " + fmt(m.integratedLufs(), "LUFS"));
    reading("LRA " + fmt(m.loudnessRangeLu(), "LU"));
    const bool over = tp > lim.ceilingDb + 0.05 && tp > kLoudnessFloor + 1.0;
    if (over) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.45f, 0.35f, 1.0f));
    reading("TP " + fmt(tp, "dBTP"));
    if (over) ImGui::PopStyleColor();
    if (ImGui::IsItemHovered())
      tooltipAtMouse("True peak (4x oversampled) of the output since the last reset.\n"
                        "Red: above the limiter ceiling. The limiter bounds sample\n"
                        "peaks; inter-sample peaks can be higher (see D24/D31).");
    app::ui::sameLineIfFits(app::ui::buttonWidth("Reset meters"));
    if (ImGui::SmallButton("Reset meters")) resetLoudness();
    ImGui::PopStyleVar();
  }

  // Horizontal gain-reduction bar, 0 .. -24 dB.
  static void grBar(const char* label, double grDb) {
    const float frac = static_cast<float>(std::clamp(-grDb / 24.0, 0.0, 1.0));
    char buf[48];
    std::snprintf(buf, sizeof buf, "%s %.1f dB", label, grDb);
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.95f, 0.55f, 0.2f, 1.0f));
    ImGui::ProgressBar(frac, ImVec2(-1.0f, 0.0f), buf);
    ImGui::PopStyleColor();
  }

  // =========================================================== panels ==
  void eqGraphic(float width) {
    static const char* names[] = {"Flat", "Smile", "Bass boost", "Treble boost", "Vocal presence", "Cut lows"};
    static_assert(IM_ARRAYSIZE(names) == app::kGraphicPresets.size());
    const int current = eq.graphicPreset();
    const auto field = app::ui::field("Preset", app::ui::comboWidth(names));
    if (ImGui::BeginCombo(field.c_str(), current < 0 ? "Custom" : names[current])) {
      for (int i = 0; i < IM_ARRAYSIZE(names); ++i) {
        if (ImGui::Selectable(names[i], current == i)) {
          eq.gains = app::kGraphicPresets[static_cast<std::size_t>(i)];
          paramsDirty = true;
        }
        if (current == i) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
    static const char* solvers[] = {"ACGE cascade", "Solved centres", "Plain"};
    if (panelCombo("Design", &eq.graphicSolver, solvers)) paramsDirty = true;
    if (ImGui::IsItemHovered())
      tooltipAtMouse("ACGE (Valimaki & Liski 2017): least-squares gains over centres AND\n"
                        "midpoints, within ~1 dB everywhere (measured <= 0.76 dB).\n"
                        "Solved centres (D25): exact at the centres, but can ripple up to\n"
                        "5 dB between them. Plain: sliders straight to the sections.");
    const auto bands = octaveBandsFor(rate);
    const std::size_t n = bands.size();
    if (n == 0) return;
    // Wrap the bank into balanced rows before the frequency or gain labels touch.
    const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
    float minWidth = ImGui::CalcTextSize("+12").x;
    for (const auto& band : bands)
      minWidth = std::max(minWidth, ImGui::CalcTextSize(bandLabel(band.center.value()).c_str()).x);
    const auto capacity = static_cast<std::size_t>(std::max(1.0f, (width + spacing) / (minWidth + spacing)));
    const auto rows = (n + capacity - 1) / capacity;
    const auto columns = (n + rows - 1) / rows;
    const float sw = std::floor((width + spacing) / static_cast<float>(columns) - spacing);
    const float sh = std::max(8.0f * ImGui::GetFontSize(),
                              ImGui::GetContentRegionAvail().y * 0.55f / static_cast<float>(rows));
    for (std::size_t i = 0; i < n; ++i) {
      if (i % columns != 0) ImGui::SameLine(0.0f, spacing);
      ImGui::BeginGroup();
      ImGui::PushID(static_cast<int>(i));
      if (ImGui::VSliderFloat("##g", ImVec2(sw, sh), &eq.gains[i], -kEqRangeDb, kEqRangeDb, "%+.0f"))
        paramsDirty = true;
      if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        eq.gains[i] = 0.0f;
        paramsDirty = true;
      }
      if (ImGui::IsItemHovered())
        tooltipAtMouse("%s Hz: %+.1f dB (right-click: 0)", bandLabel(bands[i].center.value()).c_str(),
                          static_cast<double>(eq.gains[i]));
      ImGui::PopID();
      const std::string lab = bandLabel(bands[i].center.value());
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 0.5f * (sw - ImGui::CalcTextSize(lab.c_str()).x));
      ImGui::TextDisabled("%s", lab.c_str());
      ImGui::EndGroup();
    }
  }

  void resetParametric() {
    eq.pbands = {};
    eq.pbands[0] = PBand{false, PType::LowCut, 30.0f, 0.0f, 0.707f, 1};
    eq.pbands[1] = PBand{true, PType::LowShelf, 110.0f, 0.0f, 0.707f, 1};
    eq.pbands[2] = PBand{true, PType::Peak, 400.0f, 0.0f, 1.0f, 1};
    eq.pbands[3] = PBand{true, PType::Peak, 2500.0f, 0.0f, 1.0f, 1};
    eq.pbands[4] = PBand{true, PType::HighShelf, 8000.0f, 0.0f, 0.707f, 1};
    eq.pbands[5] = PBand{false, PType::HighCut, 18000.0f, 0.0f, 0.707f, 1};
    eq.pbands[6] = PBand{false, PType::Notch, 60.0f, 0.0f, 8.0f, 1};
    eq.pbands[7] = PBand{false, PType::Peak, 5000.0f, 0.0f, 2.0f, 1};
  }

  void eqParametric() {
    static const char* const slopes[] = {"12 dB/oct", "24 dB/oct", "36 dB/oct", "48 dB/oct"};
    const auto& style = ImGui::GetStyle();
    ImGui::PushStyleVarX(ImGuiStyleVar_FramePadding, style.ItemInnerSpacing.x);
    ImGui::PushStyleVarX(ImGuiStyleVar_CellPadding, style.CellPadding.x * 0.5f);
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, style.ItemInnerSpacing.y);

    // Keep each band in one table row. Stack its four controls in pairs or individually as needed.
    const float padding = 2.0f * style.FramePadding.x + 1.0f;
    const float bandW = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize("8").x;
    const float typeW = app::ui::comboWidth(kPTypeNames);
    const float freqW = ImGui::CalcTextSize("20000 Hz").x + padding;
    const float gainW = ImGui::CalcTextSize("+18.0").x + padding;
    const float slopeW = app::ui::comboWidth(slopes);
    const float gap = 2.0f * style.CellPadding.x;
    const float space = ImGui::GetContentRegionAvail().x - bandW;
    const bool stacked = space < typeW + freqW + gainW + slopeW + 4.0f * gap;
    const bool single = space < typeW + slopeW + 2.0f * gap;
    const int columns = single ? 2 : stacked ? 3 : 5;
    if (ImGui::BeginTable("pbands", columns, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg)) {
      ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, bandW);
      ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthStretch, typeW);
      if (!stacked) {
        ImGui::TableSetupColumn("Freq", ImGuiTableColumnFlags_WidthStretch, freqW);
        ImGui::TableSetupColumn("Gain", ImGuiTableColumnFlags_WidthStretch, gainW);
      }
      if (!single) ImGui::TableSetupColumn("Q / slope", ImGuiTableColumnFlags_WidthStretch, slopeW);
      if (!stacked) ImGui::TableHeadersRow();
      for (std::size_t i = 0; i < eq.pbands.size(); ++i) {
        auto& b = eq.pbands[i];
        ImGui::PushID(static_cast<int>(i));
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        char lab[8];
        std::snprintf(lab, sizeof lab, "%d", static_cast<int>(i + 1));
        if (ImGui::Checkbox(lab, &b.on)) paramsDirty = true;
        ImGui::BeginDisabled(!b.on);
        ImGui::TableSetColumnIndex(1);
        ImGui::SetNextItemWidth(-1.0f);
        int t = static_cast<int>(b.type);
        if (ImGui::Combo("##t", &t, kPTypeNames, 7)) {
          b.type = static_cast<PType>(t);
          paramsDirty = true;
        }
        if (!stacked) ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1.0f);
        if (ImGui::SliderFloat("##f", &b.freq, 20.0f, 20000.0f, "%.0f Hz", ImGuiSliderFlags_Logarithmic))
          paramsDirty = true;
        if (!single) ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::BeginDisabled(!hasGain(b.type));
        if (ImGui::SliderFloat("##g", &b.gain, -18.0f, 18.0f, stacked ? "%+.1f dB" : "%+.1f"))
          paramsDirty = true;
        ImGui::EndDisabled();
        if (!stacked) ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-1.0f);
        if (hasSlope(b.type)) {
          if (ImGui::Combo("##s", &b.slope, slopes, 4)) paramsDirty = true;
        } else if (ImGui::SliderFloat("##q", &b.q, 0.1f, 30.0f, "Q %.2f", ImGuiSliderFlags_Logarithmic)) {
          paramsDirty = true;
        }
        ImGui::EndDisabled();
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
    ImGui::PopStyleVar(3);
    if (ImGui::Button("Reset bands")) {
      resetParametric();
      paramsDirty = true;
    }
    ImGui::PushTextWrapPos();
    ImGui::TextDisabled("Butterworth cuts reach -3 dB at the cutoff frequency.");
    ImGui::PopTextWrapPos();
  }

  void eqMatch() {
    if (mic) {
      app::ui::caption("Match EQ is paused during microphone input. Return to Recording to use it.");
      return;
    }
    ImGui::TextWrapped("Choose a second WAV to match its tonal balance. Adjust the amount to taste. Loudness is separate.");
    ImGui::BeginDisabled(busy() || !fileReady());
    if (ImGui::Button("Choose reference WAV...")) {
      static const SDL_DialogFileFilter filters[] = {{"WAV audio", "wav;wave"}};
      showDialog(Pending::Reference, filters);
    }
    ImGui::EndDisabled();
    const char* reference = refName.empty() ? "(none)" : refName.c_str();
    app::ui::sameLineIfFits(ImGui::CalcTextSize(reference).x);
    app::ui::caption(reference);
    float pct = matchAmount * 100.0f;
    if (panelSlider("Amount", &pct, 0.0f, 100.0f, "%.0f %%")) {
      matchAmount = pct / 100.0f;
      redesignMatch();
      paramsDirty = true;
    }
    if (panelSlider("Ignore below peak", &matchRelFloor, 20.0f, 90.0f, "%.0f dB")) {
      redesignMatch();
      paramsDirty = true;
    }
    if (ImGui::IsItemHovered())
      tooltipAtMouse("Bands this far below a signal's loudest band hold no real content\n"
                        "(only window leakage in tonal material) and are left at 0 dB.");
    if (match) {
      // Wanted change per band (bars) vs the design's predicted change (line).
      ImDrawList* d = ImGui::GetWindowDrawList();
      const ImVec2 p0 = ImGui::GetCursorScreenPos();
      const ImVec2 sz(ImGui::GetContentRegionAvail().x, 130.0f);
      ImGui::InvisibleButton("matchplot", sz);
      const ImVec2 p1(p0.x + sz.x, p0.y + sz.y);
      d->AddRectFilled(p0, p1, IM_COL32(14, 12, 30, 255));
      const float y0 = yOfDb(0.0, p0.y, sz.y, -12.0, 12.0);
      d->AddLine(ImVec2(p0.x, y0), ImVec2(p1.x, y0), IM_COL32(255, 255, 255, 50));
      const std::size_t n = match->bands.size();
      const float slot = sz.x / static_cast<float>(n);
      std::vector<ImVec2> pred;
      for (std::size_t i = 0; i < n; ++i) {
        const float x0 = p0.x + slot * static_cast<float>(i) + 1.0f;
        const float y = yOfDb(match->correctionDb[i], p0.y, sz.y, -12.0, 12.0);
        d->AddRectFilled(ImVec2(x0, std::min(y, y0)), ImVec2(x0 + slot - 2.0f, std::max(y, y0)),
                         match->matched[i] ? IM_COL32(205, 55, 80, 200) : IM_COL32(90, 90, 110, 120));
        pred.emplace_back(x0 + 0.5f * slot, yOfDb(match->predictedDb[i], p0.y, sz.y, -12.0, 12.0));
      }
      d->AddPolyline(pred.data(), static_cast<int>(pred.size()), IM_COL32(252, 240, 170, 230), ImDrawFlags_None,
                     2.0f);
      app::ui::caption("Bars show the requested change. The line shows the prediction (+/-12 dB).");
    }
  }

  void eqCompare() {
    ImGui::PushStyleVarX(ImGuiStyleVar_FramePadding, ImGui::GetStyle().ItemInnerSpacing.x);
    bool useB = comparison.editingB();
    if (app::ui::button("EQ A", !useB)) useB = false;
    if (ImGui::IsItemHovered())
      tooltipAtMouse("A and B keep independent EQ settings, including volume, for this session.");
    app::ui::sameLineIfFits(app::ui::buttonWidth("EQ B"));
    if (app::ui::button("EQ B", useB)) useB = true;
    if (ImGui::IsItemHovered())
      tooltipAtMouse("B starts as a copy of A. Edit either setup and switch to compare.");
    if (comparison.select(eq, useB)) {
      dragBand = -1;
      paramsDirty = true;
    }
    const char* copy = useB ? "Copy B to A" : "Copy A to B";
    app::ui::sameLineIfFits(app::ui::buttonWidth(copy));
    if (ImGui::Button(copy)) comparison.copyToOther(eq);
    if (ImGui::IsItemHovered())
      tooltipAtMouse("Replace the other setup with the current EQ, including both graphic and parametric bands.");
    ImGui::PopStyleVar();
  }

  void panelEq(float width) {
    int m = static_cast<int>(eq.mode);
    if (ImGui::RadioButton("Graphic", m == 0)) m = 0;
    app::ui::sameLineIfFits(app::ui::checkWidth("Parametric"));
    if (ImGui::RadioButton("Parametric", m == 1)) m = 1;
    app::ui::sameLineIfFits(app::ui::checkWidth("Match"));
    if (ImGui::RadioButton("Match", m == 2)) m = 2;
    if (m != static_cast<int>(eq.mode)) {
      eq.mode = static_cast<EqMode>(m);
      dragBand = -1;
      paramsDirty = true;
    }
    if (eq.mode != EqMode::Match) eqCompare();
    if (ImGui::Checkbox("EQ on", &eq.on)) paramsDirty = true;
    app::ui::sameLineIfFits(app::ui::checkWidth("Auto headroom"));
    if (ImGui::Checkbox("Auto headroom", &eq.autoHeadroom)) paramsDirty = true;
    if (ImGui::IsItemHovered()) tooltipAtMouse("Lower the output by the EQ's largest boost (exact response maximum).");
    if (panelSlider("Volume", &eq.volumeDb, -30.0f, 12.0f, "%+.1f dB")) paramsDirty = true;
    static const char* targets[] = {"Stereo", "Mid only", "Side only"};
    if (ImGui::Combo(app::ui::field("Apply EQ to", app::ui::comboWidth(targets)).c_str(), &eq.target, targets, 3))
      paramsDirty = true;
    if (ImGui::IsItemHovered())
      tooltipAtMouse("Mid/side (D37): EQ the centre (M = (L+R)/2) or the width\n"
                        "(S = (L-R)/2) only. Switching fades the EQ out and back in.");
    ImGui::Separator();
    if (eq.mode == EqMode::Graphic) eqGraphic(width);
    if (eq.mode == EqMode::Parametric) eqParametric();
    if (eq.mode == EqMode::Match) eqMatch();
    ImGui::TextDisabled("max boost %+.1f dB", eq.on ? eqMaxDb : 0.0);
    if (!eqNote.empty()) app::ui::caption(eqNote.c_str());
  }

  // The limiter's mode sets its latency, so it is rebuilt (with its matched
  // dry delay) under the active stream's lock: a structural change.
  void rebuildLimiter() {
    SDL_AudioStream* s = e().mode.load() == kMic ? mic : play;
    if (s) SDL_LockAudioStream(s);
    e().truePeakMode = lim.truePeak;
    auto li = Limiter::create(LimiterParams{lim.ceilingDb, app::kLimiterLookaheadMs,
                                            lim.releaseMs, lim.truePeak},
                              SampleRateHz{rate});
    if (li.ok()) {
      e().lim = std::move(li).value();
      for (auto& d : e().limDry) d.resize(e().lim->latencyFrames());
      e().haveParams = false;
    }
    if (s) SDL_UnlockAudioStream(s);
    paramsDirty = true;
  }

  void sliderD(const char* label, double& v, float lo, float hi, const char* fmt, bool logs = false) {
    float f = static_cast<float>(v);
    if (panelSlider(label, &f, lo, hi, fmt, logs ? ImGuiSliderFlags_Logarithmic : 0)) {
      v = static_cast<double>(f);
      paramsDirty = true;
    }
  }

  void panelDynamics() {
    ImGui::SeparatorText("Compressor");
    app::ui::caption("Lower the threshold to reduce loud peaks. GR shows how much gain is being removed.");
    if (ImGui::Checkbox("On##comp", &compOn)) paramsDirty = true;
    static const char* det[] = {"Peak", "RMS"};
    int dm = comp.detector == LevelDetector::Rms ? 1 : 0;
    app::ui::sameLineIfFits(app::ui::comboWidth(det) + ImGui::CalcTextSize("Detector").x +
                            ImGui::GetStyle().ItemInnerSpacing.x);
    if (panelCombo("Detector", &dm, det)) {
      comp.detector = dm == 1 ? LevelDetector::Rms : LevelDetector::Peak;
      paramsDirty = true;
    }
    sliderD("Threshold", comp.thresholdDb, -60.0f, 0.0f, "%.1f dB");
    sliderD("Ratio", comp.ratio, 1.0f, 20.0f, "%.1f : 1", true);
    sliderD("Knee", comp.kneeDb, 0.0f, 24.0f, "%.1f dB");
    sliderD("Attack", comp.attackMs, 0.1f, 200.0f, "%.1f ms", true);
    sliderD("Release", comp.releaseMs, 5.0f, 2000.0f, "%.0f ms", true);
    if (ImGui::Checkbox("Auto makeup", &autoMakeup)) paramsDirty = true;
    if (!autoMakeup) {
      app::ui::sameLineIfFits(13.0f * ImGui::GetFontSize());
      sliderD("Makeup", comp.makeupDb, -12.0f, 24.0f, "%+.1f dB");
    }
    grBar("GR", compOn ? static_cast<double>(e().compGrDb.load()) : 0.0);
    {
      // Static curve: output level vs input level (dB), makeup included.
      ImDrawList* d = ImGui::GetWindowDrawList();
      const float side = std::min(ImGui::GetContentRegionAvail().x, 13.0f * ImGui::GetFontSize());
      const ImVec2 p0 = ImGui::GetCursorScreenPos();
      ImGui::InvisibleButton("curve", ImVec2(side, side));
      const ImVec2 p1(p0.x + side, p0.y + side);
      d->AddRectFilled(p0, p1, IM_COL32(14, 12, 30, 255));
      // x: input -60..0 dB; y: output -60..+30 dB (room for makeup).
      const float y0db = yOfDb(0.0, p0.y, side, -60.0, 30.0);
      d->AddLine(ImVec2(p0.x, p1.y), ImVec2(p1.x, y0db), IM_COL32(255, 255, 255, 40));
      d->AddLine(ImVec2(p0.x, y0db), ImVec2(p1.x, y0db), IM_COL32(255, 255, 255, 25));
      const double mk = autoMakeup ? autoMakeupDb(comp) : comp.makeupDb;
      std::vector<ImVec2> pts;
      for (int i = 0; i <= 120; ++i) {
        const double x = -60.0 + 60.0 * i / 120.0;
        pts.emplace_back(p0.x + side * static_cast<float>((x + 60.0) / 60.0),
                         yOfDb(compressorCurveDb(comp, x) + mk, p0.y, side, -60.0, 30.0));
      }
      d->AddPolyline(pts.data(), static_cast<int>(pts.size()), IM_COL32(245, 150, 40, 255), ImDrawFlags_None, 2.0f);
      const float xt = p0.x + side * static_cast<float>((comp.thresholdDb + 60.0) / 60.0);
      d->AddLine(ImVec2(xt, p0.y), ImVec2(xt, p1.y), IM_COL32(120, 200, 255, 90));
      d->AddText(ImVec2(p0.x + 3.0f, p0.y + 2.0f), IM_COL32(220, 220, 230, 200), "Output vs input (dB)");
    }
    ImGui::SeparatorText("Look-ahead limiter");
    ImGui::PushID("lim");
    if (ImGui::Checkbox("On", &limOn)) paramsDirty = true;
    app::ui::sameLineIfFits(app::ui::checkWidth("True peak"));
    if (ImGui::Checkbox("True peak", &lim.truePeak)) rebuildLimiter();
    if (ImGui::IsItemHovered())
      tooltipAtMouse("Detect on the 4x interpolated signal (BS.1770 true peak) so\n"
                        "inter-sample peaks are held near the ceiling too (measured\n"
                        "residual <= 0.2 dB). Adds %zu samples of latency.",
                        Limiter::kTruePeakExtra);
    ImGui::TextDisabled("latency %.2f ms",
                        e().lim ? static_cast<double>(e().lim->latencyFrames()) * 1e3 / rate : 0.0);
    sliderD("Ceiling", lim.ceilingDb, -12.0f, 0.0f, "%.1f dBFS");
    sliderD("Release", lim.releaseMs, 5.0f, 500.0f, "%.0f ms", true);
    grBar("GR", limOn ? static_cast<double>(e().limGrDb.load()) : 0.0);
    app::ui::caption(lim.truePeak ? "Inter-sample peaks stay within about 0.2 dB of the ceiling."
                                  : "The ceiling limits sample peaks. Inter-sample peaks can exceed it.");
    ImGui::PopID();

    ImGui::SeparatorText("De-esser (dynamic EQ)");
    ImGui::PushID("deess");
    if (ImGui::Checkbox("On", &deessOn)) paramsDirty = true;
    const float maxDeess = std::min(12000.f, static_cast<float>(0.45 * rate));
    float f = std::min(static_cast<float>(deess.frequency.value()), maxDeess);
    if (panelSlider("Frequency", &f, std::min(2000.f,maxDeess/2), maxDeess, "%.0f Hz",
                    ImGuiSliderFlags_Logarithmic | ImGuiSliderFlags_AlwaysClamp)) {
      deess.frequency = FrequencyHz{std::min(static_cast<double>(f), 0.45 * rate)};
      paramsDirty = true;
    }
    sliderD("Threshold", deess.thresholdDb, -60.0f, 0.0f, "%.1f dB");
    sliderD("Ratio", deess.ratio, 1.0f, 20.0f, "%.1f : 1", true);
    sliderD("Range", deess.rangeDb, 0.0f, 24.0f, "%.1f dB");
    sliderD("Q", deess.q, 0.5f, 8.0f, "%.2f", true);
    grBar("Cut", deessOn ? static_cast<double>(e().deessGrDb.load()) : 0.0);
    ImGui::PopID();

    ImGui::SeparatorText("Multiband compressor");
    ImGui::PushID("mb");
    if (ImGui::Checkbox("On", &mbOn)) paramsDirty = true;
    panelSlider("Low split", &mbLowHz, 60.0f, 600.0f, "%.0f Hz", ImGuiSliderFlags_Logarithmic);
    if (ImGui::IsItemDeactivatedAfterEdit()) rebuildMultiband();
    panelSlider("High split", &mbHighHz, 1000.0f, 8000.0f, "%.0f Hz", ImGuiSliderFlags_Logarithmic);
    if (ImGui::IsItemDeactivatedAfterEdit()) rebuildMultiband();
    static const char* bandNames[] = {"Low", "Mid", "High"};
    for (std::size_t b = 0; b < 3; ++b) {
      ImGui::PushID(static_cast<int>(b));
      if (ImGui::Checkbox(bandNames[b], &mb.bandOn[b])) paramsDirty = true;
      app::ui::sameLineIfFits(8.0f * ImGui::GetFontSize());
      grBar("GR", mbOn ? static_cast<double>(e().mbGrDb[b].load()) : 0.0);
      sliderD("Threshold", mb.band[b].thresholdDb, -60.0f, 0.0f, "%.0f dB");
      sliderD("Ratio", mb.band[b].ratio, 1.0f, 20.0f, "%.1f", true);
      ImGui::PopID();
    }
    app::ui::caption("The three LR4 bands have a flat combined magnitude response when neutral.");
    ImGui::PopID();
  }

  // Multiband splits are structural (filter design), rebuilt under the lock.
  void rebuildMultiband() {
    if (!(mbHighHz > 1.5f * mbLowHz)) mbHighHz = 1.6f * mbLowHz;
    SDL_AudioStream* st = e().mode.load() == kMic ? mic : play;
    if (st) SDL_LockAudioStream(st);
    e().mbLowHz = static_cast<double>(mbLowHz);
    e().mbHighHz = static_cast<double>(mbHighHz);
    MultibandParams mp = mb;
    mp.lowSplitHz = e().mbLowHz;
    mp.highSplitHz = std::min(e().mbHighHz, 0.4 * rate);
    auto m = MultibandCompressor::create(mp, SampleRateHz{rate});
    if (m.ok()) {
      e().mb = std::move(m).value();
      e().haveParams = false;
    }
    if (st) SDL_UnlockAudioStream(st);
    paramsDirty = true;
  }

  void panelTransform() {
    ImGui::TextWrapped("Change the key or speed. Render works from the original recording. Try 75%% tempo to practice more slowly.");
    ImGui::RadioButton("PSOLA (voice or solo)", &method, 0);
    ImGui::RadioButton("Classic phase vocoder", &method, 1);
    ImGui::RadioButton("PGHI phase vocoder", &method, 2);
    ImGui::RadioButton("Hybrid", &method, 3);
    panelSlider("Pitch", &shiftSemis, -12.0f, 12.0f, "%+.1f semitones");
    panelSlider("Tempo", &tempoPct, 50.0f, 200.0f, "%.0f %%");
    if (!fileReady()) app::ui::caption("Choose Recording, then Open WAV or Demo to enable Render.");
    ImGui::BeginDisabled(busy() || !fileReady() || original.empty());
    if (ImGui::Button("Render")) startTransform();
    app::ui::sameLineIfFits(app::ui::buttonWidth("Revert to original"));
    if (ImGui::Button("Revert to original")) {
      auto o = original;
      if (installTrack(std::move(o), originalFrames, originalRate, originalName)) status = "Reverted: " + originalName;
    }
    ImGui::EndDisabled();
    if (busy() && job->kind == Job::Transform) ImGui::TextDisabled("rendering...");
    ImGui::Separator();
    static const char* notes[] = {
        "PSOLA works best with one voice or solo instrument. Try a vocoder for chords.",
        "Classic works well on sustained tones. For clearer drum hits, try PGHI or Hybrid.",
        "PGHI keeps attacks clearer when changing the tempo. Try it on piano or plucked strings.",
        "Hybrid processes drum hits and sustained tones separately. Try it on a full mix."};
    ImGui::TextWrapped("%s", notes[std::clamp(method, 0, 3)]);
    if (method > 0) app::ui::caption("Large pitch shifts may also change the character of a voice.");
  }

  void panelSettings() {
    ImGui::SeparatorText("Smooth cuts");
    panelSlider("Crossfade", &fadeMs, 1.0f, 100.0f, "%.0f ms");
    if (ImGui::IsItemDeactivatedAfterEdit()) rebuildReader();
    static const char* curves[] = {"Linear", "Raised cosine", "Equal power"};
    if (panelCombo("Curve", &fadeCurve, curves)) rebuildReader();
    if (ImGui::IsItemHovered())
      tooltipAtMouse("Use linear for correlated signals and equal power for uncorrelated signals.");
    ImGui::TextWrapped("Seeks, loop seams and A-B loops crossfade over this time; play/pause ramps "
                       "5 ms; EQ, compressor and limiter switches crossfade 20 ms.");
    ImGui::SeparatorText("Analyzer");
    int bpo = bandsPerOctave == 3 ? 1 : 0;
    if (ImGui::RadioButton("1/3 octave", bpo == 1)) bpo = 1;
    app::ui::sameLineIfFits(app::ui::checkWidth("octave"));
    if (ImGui::RadioButton("octave", bpo == 0)) bpo = 0;
    if ((bpo == 1 ? 3 : 1) != bandsPerOctave) {
      bandsPerOctave = bpo == 1 ? 3 : 1;
      rebuildAnalyzer();
    }
    panelSlider("Floor", &dbFloor, -140.0f, -40.0f, "%.0f dB");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      rebuildAnalyzer();
      refreshOverviewPixels();
    }
    ImGui::SeparatorText("Export");
    ImGui::Checkbox("Normalize loudness", &exportNormalize);
    ImGui::BeginDisabled(!exportNormalize);
    {
      const char* names[4];
      for (int i = 0; i < 4; ++i) names[i] = kExportTargets[i].name;
      panelCombo("Target", &exportTarget, names);
      if (exportTarget == 0) app::ui::caption("Spotify, YouTube, Tidal and Amazon");
      panelSlider("True-peak ceiling", &exportCeilingDb, -6.0f, 0.0f, "%.1f dBTP");
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered())
      tooltipAtMouse("Gain to the target integrated loudness (BS.1770-5), then the\n"
                        "true-peak limiter at the ceiling if needed; the result reports\n"
                        "honestly if the target cannot be reached under the ceiling.");
    ImGui::Checkbox("Linear-phase EQ", &exportLinearPhase);
    if (ImGui::IsItemHovered())
      tooltipAtMouse("D37: the same EQ magnitude as an 8191-tap symmetric FIR (exact linear\n"
                        "phase, no phase smear; pre-ringing instead). Export only: live\n"
                        "playback stays minimum-phase. Latency is compensated.");
    ImGui::BeginDisabled(busy() || !fileReady());
    static const SDL_DialogFileFilter wav[] = {{"WAV audio", "wav"}};
    if (ImGui::Button("Export WAV (24-bit)...")) showDialog(Pending::ExportWav, wav);
    if (ImGui::IsItemHovered())
      tooltipAtMouse("Renders the whole stereo track through the same engine code you hear\n"
                        "(EQ, compressor, volume, limiter), aligned to the source.");
    app::ui::sameLineIfFits(app::ui::buttonWidth("Export A-B..."));
    ImGui::BeginDisabled(!validSelection());
    if (ImGui::Button("Export A-B..."))
      showDialog(Pending::ExportWav, wav, ExportRange{static_cast<std::size_t>(markA), static_cast<std::size_t>(markB)});
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      tooltipAtMouse("Set A before B to export that section as a standalone 24-bit stereo WAV. Loop can be off.");
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    if (busy() && job->kind == Job::Export) {
      const float progress = job->renderProgress.load();
      ImGui::ProgressBar(progress, ImVec2(-1.0f, 0), progress >= 1.0f ? "Finishing export..." : nullptr);
      ImGui::BeginDisabled(job->cancelled.load());
      if (ImGui::Button("Cancel export")) job->cancelled.store(true);
      ImGui::EndDisabled();
    }
    if (!lastExport.empty()) ImGui::TextWrapped("%s", lastExport.c_str());
    ImGui::BeginDisabled(!overview);
    if (ImGui::Button("Save spectrogram SVG...")) {
      static const SDL_DialogFileFilter filters[] = {{"SVG image", "svg"}};
      showDialog(Pending::ExportSvg, filters);
    }
    ImGui::EndDisabled();
  }

  void exportSvg(const std::string& path) {
    if (!overview) return;
    PlotStyle st;
    st.dbMin = static_cast<double>(dbFloor);
    st.dbMax = 0.0;
    st.width = 1100;
    st.height = 460;
    st.title = "Spectrogram: " + trackName;
    auto svg = svgSpectrogram(*overview, FrequencyHz{std::min(20000.0, 0.5 * rate)}, 900, 300, st);
    const auto p = withExtension(path, ".svg");
    if (!svg.ok()) {
      status = "SVG export failed.";
      return;
    }
    app::ExportFile file;
    const bool saved = file.prepare(p) && writeTextFile(file.path(), svg.value()).ok() && file.publish();
    status = saved ? "Wrote " + p : "Cannot write " + p;
  }

  void selectReference(int index) {
    WavData w;
    if (!referenceDemo.select(index, w)) return;
    if (arrangeView) stopPreview();
    arrangeView = false;
    referenceView = true;
    tunerView = false;
    paramsDirty = true;
    const auto& d = referenceDemo.data;
    referenceKind = d.kind == "speech" ? 2 : d.mode == "pitch" ? 1 : 0;
    loadWav(w, d.id);
  }

  void drawReferencePlot(double position, bool chordPlot) {
    const auto& d = referenceDemo.data;
    const auto& m = referenceDemo.measured;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float line = ImGui::GetTextLineHeight(), pad = 0.5f * line;
    const ImVec2 size(ImGui::GetContentRegionAvail().x, (chordPlot ? 9.5f : 11.5f) * line);
    const float margin = ImGui::CalcTextSize("Fresh result").x + 3 * pad;
    const float left = origin.x + margin, width = size.x - margin - pad;
    if (width <= 0) return;
    ImGui::InvisibleButton(chordPlot ? "reference-chords" : "reference-notes", size);
    auto* draw = ImGui::GetWindowDrawList();
    const float top = origin.y + pad, bottom = origin.y + size.y - 2 * line;
    auto x = [&](double t) { return left + static_cast<float>(std::clamp(t / d.duration, 0.0, 1.0)) * width; };
    const ImU32 refColor = IM_COL32(105, 212, 182, 255), actualColor = IM_COL32(115, 170, 255, 255);
    draw->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(22, 29, 35, 255), 5);
    char label[32];
    std::snprintf(label, sizeof label, "%.1fs", d.duration);
    const float tickW = ImGui::CalcTextSize(label).x;
    const int ticks = std::clamp(static_cast<int>(width / (tickW + pad)), 1, 6);
    for (int i = 0; i < ticks; ++i) {
      const double time = ticks > 1 ? d.duration * i / (ticks - 1) : 0.0;
      std::snprintf(label, sizeof label, "%.1fs", time);
      draw->AddLine(ImVec2(x(time), top), ImVec2(x(time), bottom), IM_COL32(50, 61, 70, 255));
      const float textW = ImGui::CalcTextSize(label).x;
      if (textW <= width)
        draw->AddText(ImVec2(x(time) - textW * static_cast<float>(time / d.duration), bottom + pad),
                      IM_COL32(180, 191, 200, 255), label);
    }
    if (chordPlot) {
      const float rowH = (bottom - top) / 3;
      const float textY = top + (rowH - line) / 2;
      draw->AddText(ImVec2(origin.x + pad, textY), refColor, "Reference");
      draw->AddText(ImVec2(origin.x + pad, textY + rowH), actualColor, "Fresh result");
      draw->AddText(ImVec2(origin.x + pad, textY + 2 * rowH), IM_COL32(200, 200, 200, 255), "Comparison");
      const auto segment = [&](double start, double end, int row, ImU32 color, const char* name) {
        const float y = top + row * rowH;
        draw->AddRectFilled(ImVec2(x(start), y + pad / 2), ImVec2(x(end), y + rowH - pad / 2), color);
        // Short segments still expose their full names on hover.
        if (x(end) - x(start) >= ImGui::CalcTextSize(name).x + pad)
          draw->AddText(ImVec2(x(start) + pad / 2, textY + row * rowH), IM_COL32(10, 22, 35, 255), name);
      };
      for (const auto& c : d.chords) segment(c.start, c.end, 0, refColor, c.label.c_str());
      const auto& cells = referenceDemo.result.comparisons;
      for (std::size_t i = 0; i < cells.size();) {
        const auto& c = cells[i];
        double end = c.end;
        std::size_t next = i + 1;
        while (next < cells.size() && cells[next].actual == c.actual && cells[next].label == c.label && std::abs(cells[next].start - end) < 1e-8)
          end = cells[next++].end;
        segment(c.start, end, 1, actualColor, app::reference::actualName(c).c_str());
        i = next;
      }
      for (const auto& c : cells) {
        const auto color = c.expected < 0 ? IM_COL32(97, 103, 111, 255) : c.expected == c.actual ? refColor : IM_COL32(226, 104, 102, 255);
        draw->AddRectFilled(ImVec2(x(c.start), bottom - rowH + pad), ImVec2(x(c.end), bottom - pad), color);
      }
    } else {
      auto y = [&](double midi) { return bottom - pad - static_cast<float>((std::clamp(midi, 36.0, 96.0) - 36) / 60) * (bottom - top - line); };
      draw->AddText(ImVec2(origin.x + pad, top), refColor, "C7");
      draw->AddText(ImVec2(origin.x + pad, (top + bottom - line) / 2), actualColor, "Pitch");
      draw->AddText(ImVec2(origin.x + pad, bottom - line), refColor, "C2");
      for (const auto& n : d.notes)
        draw->AddRectFilled(ImVec2(x(n.start), y(n.midi) - 2), ImVec2(x(n.end), y(n.midi) + 2), refColor);
      for (const auto& p : m.pitch)
        if (p.estimate.voiced) draw->AddCircleFilled(ImVec2(x(p.timeSeconds), y(69 + 12 * std::log2(p.estimate.frequencyHz / 440))), 1.5f, actualColor);
    }
    draw->AddLine(ImVec2(x(position), top), ImVec2(x(position), bottom), IM_COL32(255, 220, 125, 255), 2);
    if (ImGui::IsItemHovered()) {
      const double time = std::clamp(static_cast<double>((ImGui::GetIO().MousePos.x - left) / width) * d.duration, 0.0, d.duration);
      if (ImGui::BeginTooltip()) {
        ImGui::Text("%.3f s - click to seek", time);
        if (chordPlot) {
          ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 25 * line);
          for (const auto& c : d.chords)
            if (time >= c.start && time < c.end) ImGui::Text("Reference: %s", c.label.c_str());
          for (const auto& c : referenceDemo.result.comparisons)
            if (time >= c.start && time < c.end) ImGui::Text("Fresh result: %s", app::reference::actualName(c).c_str());
          ImGui::PopTextWrapPos();
        }
        ImGui::EndTooltip();
      }
      if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) seek(time);
    }
  }

  void drawReferenceDemo() {
    auto& b = referenceDemo;
    app::ui::heading("Reference recordings");
    ImGui::BeginDisabled(b.busy());
    if (ImGui::Button("Open reference suite...")) {
      openFileDialog(Pending::ReferenceSuite);
    }
    ImGui::EndDisabled();
    const char* caption = "Expected notes and words, compared with the actual reading";
    app::ui::sameLineIfFits(ImGui::CalcTextSize(caption).x);
    app::ui::caption(caption);
    if (ImGui::CollapsingHeader("Saved collection results")) ImGui::TextWrapped("%s", b.summary.c_str());
    if (!b.error.empty()) {
      ImGui::PushTextWrapPos();
      ImGui::TextColored(ImVec4(1, .55f, .5f, 1), "%s", b.error.c_str());
      ImGui::PopTextWrapPos();
    }
    if (b.entries.empty()) {
      ImGui::TextWrapped("This optional view needs a prepared collection. Open reference-suite.tsv from its folder and keep the recordings beside it.");
      ImGui::TextWrapped("For an ordinary WAV file, go to Analyzer. For a score or instrument, use Arrange or Music & tuner.");
      if (ImGui::Button("Go to Analyzer")) selectView(0);
      return;
    }
    ImGui::Separator();
    ImGui::BeginDisabled(b.busy());
    const char* kinds[] = {"Guitar chords", "Guitar pitch", "Spoken words"};
    for (int kind = 0; kind < 3; ++kind) {
      if (kind) app::ui::sameLineIfFits(app::ui::checkWidth(kinds[kind]));
      if (ImGui::RadioButton(kinds[kind], referenceKind == kind)) {
        for (std::size_t i = 0; i < b.entries.size(); ++i) {
          const auto& entry = b.entries[i];
          const int k = entry.kind == "speech" ? 2 : entry.mode == "pitch" ? 1 : 0;
          if (kind == k) { selectReference(static_cast<int>(i)); break; }
        }
      }
    }
    const char* preview = b.selected >= 0 ? b.data.id.c_str() : "Choose a recording";
    const float previewW = ImGui::CalcTextSize(preview).x + ImGui::GetFrameHeight() +
                           2 * ImGui::GetStyle().FramePadding.x + 1;
    std::string picker;
    if (previewW > ImGui::GetContentRegionAvail().x) {
      ImGui::TextWrapped("Recording: %s", preview);
      preview = "Change recording";
      picker = "##Recording";
      ImGui::SetNextItemWidth(app::ui::buttonWidth(preview) + ImGui::GetFrameHeight());
    } else {
      picker = app::ui::field("Recording", previewW);
    }
    if (ImGui::BeginCombo(picker.c_str(), preview)) {
      for (std::size_t i = 0; i < b.entries.size(); ++i) {
        const auto& entry = b.entries[i];
        const int kind = entry.kind == "speech" ? 2 : entry.mode == "pitch" ? 1 : 0;
        if (kind != referenceKind) continue;
        const int index = static_cast<int>(i);
        ImGui::PushID(index);
        if (app::ui::wrappedSelectable(entry.id.c_str(), b.selected == index)) selectReference(index);
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    app::ui::sameLineIfFits(app::ui::buttonWidth("Run recognition again"));
    if (ImGui::Button("Run recognition again") && b.selected >= 0) selectReference(b.selected);
    ImGui::EndDisabled();
    if (b.selected < 0) return;
    const auto& d = b.data;
    const double position = static_cast<double>(e().shownPos.load()) / rate;
    if (ImGui::Button(e().playing.load() ? "Pause" : "Play", ImVec2(app::ui::buttonWidth("Pause"), 0)))
      setPlaying(!e().playing.load());
    app::ui::sameLineIfFits(app::ui::buttonWidth("Stop"));
    if (ImGui::Button("Stop")) stopPlayback();
    app::ui::sameLineIfFits(app::ui::buttonWidth("Next mismatch"));
    if (ImGui::Button("Next mismatch")) {
      double target = -1;
      for (const auto& c : b.result.comparisons)
        if (c.expected >= 0 && c.expected != c.actual) { if (target < 0) target = c.start; if (c.start > position + .1) { target = c.start; break; } }
      if (target >= 0) seek(target);
    }
    char elapsed[64];
    std::snprintf(elapsed, sizeof elapsed, "%.2f / %.2f s", position, d.duration);
    app::ui::sameLineIfFits(ImGui::CalcTextSize(elapsed).x);
    ImGui::TextUnformatted(elapsed);
    float pos = static_cast<float>(position);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##reference-position", &pos, 0, static_cast<float>(d.duration), "%.3f s")) seek(pos);
    ImGui::TextWrapped("%s", d.stats.c_str());
    if (d.mode == "chords") ImGui::TextWrapped("MMathEn recognizes chord quality and bass locally. The timeline score below compares major/minor only.");
    ImGui::PushTextWrapPos();
    if (b.busy()) ImGui::TextUnformatted("Analyzing the original WAV on a worker thread...");
    else if (b.ready && d.kind != "speech") {
      if (b.result.eligible > 0) ImGui::TextColored(ImVec4(.45f, .8f, 1, 1), "%s: %.1f%% %s on %.2f %s", b.measured.engine.c_str(), 100 * b.result.accuracy(), d.mode == "chords" ? "major/minor agreement" : "within 50 cents", b.result.eligible, d.mode == "chords" ? "supported seconds" : "eligible frames");
      else ImGui::TextUnformatted("Fresh result: not scored - no supported reference segments.");
    }
    ImGui::PopTextWrapPos();
    ImGui::Separator();
    if (d.mode == "chords") {
      const app::reference::Chord* expected = nullptr;
      const app::reference::Comparison* actual = nullptr;
      for (const auto& c : d.chords) if (position >= c.start && position < c.end) expected = &c;
      for (const auto& c : b.result.comparisons) if (position >= c.start && position < c.end) actual = &c;
      ImGui::TextWrapped("Reference: %s    Fresh chord: %s", expected ? expected->label.c_str() : "unannotated",
                         actual ? app::reference::actualName(*actual).c_str() : "uncovered / analyzing");
      ImGui::PushTextWrapPos();
      if (actual) ImGui::TextColored(actual->expected < 0 ? ImVec4(.7f, .7f, .7f, 1) : actual->expected == actual->actual ? ImVec4(.5f, 1, .75f, 1) : ImVec4(1, .55f, .5f, 1), "%s", actual->expected < 0 ? "UNSCORED: chord outside the major/minor vocabulary" : actual->expected == actual->actual ? "MATCH under major/minor rules" : "MISMATCH under major/minor rules");
      ImGui::PopTextWrapPos();
      drawReferencePlot(position, true);
      if (ImGui::CollapsingHeader("Compare chord shapes / notes")) {
        ImGui::TextWrapped("Example voicings in standard guitar tuning. The reference shape uses the supported major/minor reduction, so extensions may be omitted; finger positions are not measured.");
        const int shapeColumns = ImGui::GetContentRegionAvail().x >= 600 * app::ui::unit() ? 2 : 1;
        if (ImGui::BeginTable("reference-shapes", shapeColumns)) {
          ImGui::TableNextColumn(); ImGui::TextUnformatted("Expected triad");
          ImGui::PushID("expected-shape");
          if (const auto* shape = app::tuner::shapeForState(expected ? expected->state : -1))
            app::tuner::diagram(*shape, 290 * app::ui::unit());
          else ImGui::TextWrapped("No supported shape available");
          ImGui::PopID();
          ImGui::TableNextColumn(); ImGui::TextUnformatted("Detected triad");
          ImGui::PushID("detected-shape");
          if (const auto* shape = app::tuner::shapeForState(actual ? actual->actual : -1))
            app::tuner::diagram(*shape, 290 * app::ui::unit());
          else ImGui::TextWrapped("No supported shape available");
          ImGui::PopID();
          ImGui::EndTable();
        }
      }
    } else if (b.ready && !b.measured.pitch.empty()) {
      const auto& points = b.measured.pitch;
      const auto it = std::lower_bound(points.begin(), points.end(), position, [](const PitchFrame& p, double t) { return p.timeSeconds < t; });
      std::size_t index = it == points.end() ? points.size() - 1 : static_cast<std::size_t>(it - points.begin());
      if (index && std::abs(points[index - 1].timeSeconds - position) < std::abs(points[index].timeSeconds - position)) --index;
      const auto& p = points[index];
      const bool covered = std::abs(p.timeSeconds - position) <= 256 / b.measured.rate;
      if (covered && p.estimate.voiced) ImGui::TextWrapped("Fresh YIN pitch: %.2f Hz (%s)", p.estimate.frequencyHz, noteText(p.estimate.frequencyHz).c_str());
      else ImGui::TextWrapped("%s", covered ? "Fresh YIN pitch: unvoiced" : "Fresh YIN pitch: uncovered");
      if (d.kind != "speech" && covered && d.pitch[index].hz > 0) {
        app::ui::sameLineIfFits(ImGui::CalcTextSize("Reference 00000.00 Hz").x);
        ImGui::TextWrapped("Reference %.2f Hz", d.pitch[index].hz);
        if (p.estimate.voiced) {
          app::ui::sameLineIfFits(ImGui::CalcTextSize("Error +00000.0 cents").x);
          ImGui::TextWrapped("Error %+.1f cents", 1200 * std::log2(p.estimate.frequencyHz / d.pitch[index].hz));
        }
      } else {
        const char* unavailable = "Pitch reference: not available for this window";
        app::ui::sameLineIfFits(ImGui::CalcTextSize(unavailable).x);
        app::ui::caption(unavailable);
      }
    }
    std::string sounding;
    for (const auto& n : d.notes) if (position >= n.start && position < n.end) {
      const auto name = midiToLabel(static_cast<int>(std::lround(n.midi)));
      if (!sounding.empty()) sounding += ", ";
      if (name.ok()) sounding += name.value();
    }
    if (d.kind == "guitar") {
      if (d.notes.empty()) ImGui::TextWrapped("Individual note pitches and timings are not annotated for this recording.");
      else ImGui::TextWrapped("Annotated notes sounding: %s", sounding.empty() ? "none" : sounding.c_str());
    }
    if (!d.notes.empty() || d.kind == "speech") drawReferencePlot(position, false);
    app::ui::caption(d.mode == "chords" ? "Green: all annotated notes. Red: chord mismatch. Gray: unscored. Click a plot to seek." : d.kind == "speech" ? "Blue: fresh voice-pitch estimate. No verified speech-pitch reference. Click to seek." : "Green: annotated notes. Blue: fresh voiced pitch. Only isolated note windows are scored. Click to seek.");
    if (d.kind == "speech") {
      ImGui::TextWrapped("Published transcript: %s", d.transcript.c_str());
      ImGui::TextWrapped("Whisper base.en (saved separate recognizer): %s", d.estimate.c_str());
      std::string word;
      for (const auto& w : d.words) if (position >= w.start && position < w.end) word = w.text;
      ImGui::PushTextWrapPos();
      ImGui::TextColored(ImVec4(.5f, .8f, 1, 1), "Current word (estimated timing): %s", word.empty() ? "--" : word.c_str());
      ImGui::PopTextWrapPos();
      if (ImGui::CollapsingHeader("Word-by-word errors")) {
        for (const auto& edit : d.edits) if (edit.operation != "match")
          ImGui::TextWrapped("%s: expected [%s], recognized [%s]", edit.operation.c_str(), edit.expected.c_str(), edit.actual.c_str());
      }
    }
    if (!d.notes.empty() && ImGui::CollapsingHeader("Reference note timings")) {
      const float available = ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize;
      const float padding = 2 * ImGui::GetStyle().CellPadding.x;
      const bool compact = available < 5 * (ImGui::CalcTextSize("String index").x + padding);
      const char* headers[] = {"Start (s)", "End (s)", compact ? "MIDI" : "MIDI pitch",
                               compact ? "Hz" : "Hz from MIDI", compact ? "String" : "String index"};
      char duration[32];
      std::snprintf(duration, sizeof duration, "%.6f", d.duration);
      const char* values[] = {duration, duration, "127.0000", "12543.854", "5"};
      float widths[5], tableW = 0;
      for (int i = 0; i < 5; ++i) {
        widths[i] = std::max(ImGui::CalcTextSize(headers[i]).x, ImGui::CalcTextSize(values[i]).x) + 1;
        tableW += widths[i] + padding;
      }
      const auto flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_ScrollX |
                         ImGuiTableFlags_SizingStretchProp;
      if (ImGui::BeginTable("reference-timings", 5, flags, ImVec2(0, 12 * ImGui::GetFontSize()),
                            std::max(tableW, available))) {
        for (int i = 0; i < 5; ++i) ImGui::TableSetupColumn(headers[i], ImGuiTableColumnFlags_WidthStretch, widths[i]);
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();
        for (const auto& n : d.notes) {
          ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::Text("%.6f", n.start);
          ImGui::TableNextColumn(); ImGui::Text("%.6f", n.end);
          ImGui::TableNextColumn(); ImGui::Text("%.4f", n.midi);
          ImGui::TableNextColumn(); ImGui::Text("%.3f", 440 * std::pow(2, (n.midi - 69) / 12));
          ImGui::TableNextColumn(); ImGui::Text("%d", n.string);
        }
        ImGui::EndTable();
      }
    }
    if (ImGui::CollapsingHeader("Test scope and sources")) {
      if (d.id.starts_with("PD-"))
        ImGui::TextWrapped("WBOSITG (2008), acoustic guitar recordings released into the public domain by their author. https://commons.wikimedia.org/wiki/File:A-major.ogg and the linked B-G recordings. The uploader names each chord; individual notes, bass inversions and precise timing are not independently annotated. Audio, source pages and file hashes are saved with the collection.");
      else if (d.kind == "guitar")
        ImGui::TextWrapped("GuitarSet 1.1.0: Xi, Bittner, Pauwels, Ye, Bello (2018), CC BY 4.0. https://zenodo.org/records/3371780. Performed chords are semi-automatic, manually verified annotations with lead-sheet roots and boundaries; not perfect physical truth.");
      else
        ImGui::TextWrapped("LibriSpeech: Panayotov, Chen, Povey, Khudanpur (2015), LibriVox readers, CC BY 4.0. https://www.openslr.org/12. Words have published transcripts; word timing and speech pitch do not have verified reference labels.");
      ImGui::TextWrapped("Chord scores use duration-weighted major/minor rules. Unsupported chords and uncovered edges receive no credit. Pitch is scored only on full windows containing one annotated note, within 50 cents; missed voices count as errors. Viterbi is offline, not a live latency test. This is a small demonstration collection, not broad accuracy certification.");
    }
  }

  static std::string timeLabel(double seconds) {
    const auto cs = std::llround(seconds * 100.0);
    char text[40];
    std::snprintf(text, sizeof text, "%02lld:%02lld.%02lld", cs / 6000, cs / 100 % 60, cs % 100);
    return text;
  }

  void drawSeekBar() {
    if (!fileReady() || waveform.empty()) return;
    app::ui::sameLineIfFits(190.0f * app::ui::unit());
    const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x);
    ImGui::InvisibleButton("##waveform", ImVec2(width, ImGui::GetFrameHeight()));
    const auto p = ImGui::GetItemRectMin(), q = ImGui::GetItemRectMax();
    const bool hovered = ImGui::IsItemHovered();
    const bool dragging = ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    const float fraction = std::clamp((ImGui::GetMousePos().x - p.x) / width, 0.0f, 1.0f);
    if (hovered || dragging) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      const double time = fraction * trackSeconds;
      if (ImGui::IsItemClicked() || (dragging && ImGui::GetIO().MouseDelta.x != 0.0f)) seek(time);
      tooltipAtMouse("%s   Drag to seek", timeLabel(time).c_str());
    }
    auto* d = ImGui::GetWindowDrawList();
    const auto x = [&](std::uint64_t frame) {
      return p.x + width * static_cast<float>(static_cast<double>(frame) / static_cast<double>(e().trackFrames));
    };
    d->AddRectFilled(p, q, ImGui::GetColorU32(hovered ? ImGuiCol_FrameBgHovered : ImGuiCol_FrameBg), 5.0f);
    const auto marker = IM_COL32(255, 190, 93, 255);
    if (validSelection())
      d->AddRectFilled({x(markA), p.y}, {x(markB), q.y}, IM_COL32(255, 190, 93, 35));
    const float cursor = x(e().shownPos.load());
    const float mid = (p.y + q.y) * 0.5f;
    const int columns = std::clamp(static_cast<int>(width * 0.5f), 1, static_cast<int>(waveform.size()));
    const float step = width / static_cast<float>(columns);
    std::size_t i = 0;
    for (int col = 0; col < columns; ++col) {
      const auto end = static_cast<std::size_t>(col + 1) * waveform.size() / static_cast<std::size_t>(columns);
      float peak = 0.0f;
      for (; i < end; ++i) peak = std::max(peak, waveform[i]);
      const float h = std::max(1.0f, (mid - p.y - 2.0f) * peak);
      const float left = p.x + step * static_cast<float>(col);
      d->AddRectFilled({left, mid - h}, {left + step - 0.5f, mid + h},
                       left < cursor ? ImGui::GetColorU32(app::ui::accent) : IM_COL32(112, 143, 168, 255));
    }
    for (const auto mark : {markA, markB})
      if (mark >= 0) d->AddLine({x(mark), p.y}, {x(mark), q.y}, marker, 2.0f);
    if (hovered) d->AddLine({p.x + width * fraction, p.y}, {p.x + width * fraction, q.y}, IM_COL32_WHITE);
    d->AddLine({cursor, p.y}, {cursor, q.y}, IM_COL32_WHITE, 2.0f);
  }

  void setMark(long long& mark) {
    mark = static_cast<long long>(e().shownPos.load());
    setLoopMarks();
  }

  void drawSelection() {
    if (markA < 0 && markB < 0) return;
    const auto label = [&](long long mark) {
      return mark < 0 ? std::string("--:--.--") : timeLabel(static_cast<double>(mark) / fileRate);
    };
    std::string text = "A " + label(markA) + "    B " + label(markB);
    if (validSelection()) {
      text += "    " + timeLabel(static_cast<double>(markB - markA) / fileRate);
      if (!loop) text += " selected";
      else if (e().loopA.load() >= 0) text += " loop";
      else text += " selected. Loop needs at least " + std::to_string(2 * fadeFrames(fileRate)) + " frames.";
    } else if (markA >= 0 && markB >= 0) {
      text += "    Set B after A.";
    }
    app::ui::sameLineIfFits(ImGui::CalcTextSize(text.c_str()).x);
    ImGui::PushTextWrapPos();
    ImGui::TextColored(ImVec4(1.0f, .76f, .4f, 1.0f), "%s", text.c_str());
    ImGui::PopTextWrapPos();
  }

  void playbackKeys() {
    const auto& io = ImGui::GetIO();
    if (arrangeView || builderView || !fileReady() || io.WantTextInput || ImGui::IsAnyItemActive() || io.KeyCtrl || io.KeyAlt || io.KeySuper ||
        ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) return;
    if (ImGui::IsKeyPressed(ImGuiKey_Space, false) && !io.NavVisible) setPlaying(!e().playing.load());
    const double step = io.KeyShift ? 0.1 : 5.0;
    const double position = static_cast<double>(e().shownPos.load()) / fileRate;
    if (ImGui::IsKeyPressed(ImGuiKey_J)) seek(position - step);
    if (ImGui::IsKeyPressed(ImGuiKey_L)) seek(position + step);
    if (!referenceView && ImGui::IsKeyPressed(ImGuiKey_A, false)) setMark(markA);
    if (!referenceView && ImGui::IsKeyPressed(ImGuiKey_B, false)) setMark(markB);
  }

  void drawTransport() {
    const auto& style = ImGui::GetStyle();
    int mode = e().mode.load();
    if (ImGui::RadioButton("Recording", mode != kMic) && mode != kFile) returnToFile();
    app::ui::sameLineIfFits(app::ui::checkWidth("Microphone"));
    ImGui::BeginDisabled(busy());
    if (ImGui::RadioButton("Microphone", mode == kMic) && mode != kMic) {
      refreshMics();
      startMic(micChoice);
    }
    ImGui::EndDisabled();
    mode = e().mode.load();
    if (mode != kMic) {
      app::ui::sameLineIfFits(app::ui::buttonWidth("Open WAV...") + style.ItemSpacing.x + app::ui::buttonWidth("Demo"));
      ImGui::BeginDisabled(busy());
      if (ImGui::Button("Open WAV...")) openFileDialog(Pending::Open);
      ImGui::SameLine();
      if (ImGui::Button("Demo")) loadDemo();
      ImGui::EndDisabled();
      app::ui::sameLineIfFits(app::ui::buttonWidth("Shortcuts"));
      if (ImGui::Button("Shortcuts")) help.open(app::help::Keys);
      drawSelection();
      ImGui::Spacing();
      const bool playing = e().playing.load();
      ImGui::BeginDisabled(!fileReady());
      if (ImGui::Button(playing ? "Pause" : "Play", ImVec2(app::ui::buttonWidth("Pause"), 0))) setPlaying(!playing);
      ImGui::SameLine();
      if (ImGui::Button("Stop")) stopPlayback();
      app::ui::sameLineIfFits(app::ui::checkWidth("Loop"));
      if (ImGui::Checkbox("Loop", &loop)) e().loop.store(loop);
      if (ImGui::IsItemHovered()) tooltipAtMouse("Repeat between A and B, or the whole recording if no valid loop is set.");
      app::ui::sameLineIfFits(app::ui::buttonWidth("Set A"));
      if (app::ui::button("Set A", markA >= 0)) setMark(markA);
      app::ui::sameLineIfFits(app::ui::buttonWidth("Set B"));
      if (app::ui::button("Set B", markB >= 0)) setMark(markB);
      app::ui::sameLineIfFits(app::ui::buttonWidth("Clear A-B"));
      ImGui::BeginDisabled(markA < 0 && markB < 0);
      if (ImGui::Button("Clear A-B")) {
        markA = markB = -1;
        setLoopMarks();
      }
      ImGui::EndDisabled();
      const auto elapsed = timeLabel(static_cast<double>(e().shownPos.load()) / rate) + " / " + timeLabel(trackSeconds);
      app::ui::sameLineIfFits(ImGui::CalcTextSize(elapsed.c_str()).x);
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(elapsed.c_str());
      drawSeekBar();
      ImGui::EndDisabled();
    }
    if (mic || (retryMic && !audioError.empty())) {
      const bool useDefault = micChoice == SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
      const std::string cur = !mic ? "Choose input" : useDefault ? "System default" : deviceName(mic);
      const float extraW = ImGui::CalcTextSize("Device").x + style.ItemInnerSpacing.x +
                           style.ItemSpacing.x + app::ui::buttonWidth("Refresh");
      const float deviceW = app::ui::buttonWidth(cur.c_str()) + ImGui::GetFrameHeight();
      app::ui::sameLineIfFits(std::max(300.0f * app::ui::unit(), deviceW) + extraW);
      const float width = std::max(ImGui::GetContentRegionAvail().x - extraW,
                                   app::ui::buttonWidth("System default") + ImGui::GetFrameHeight());
      const bool longName = deviceW > width;
      ImGui::SetNextItemWidth(std::min(width, std::max(300.0f * app::ui::unit(), deviceW)));
      if (ImGui::BeginCombo("Device", longName ? "Change input" : cur.c_str())) {
        if (ImGui::Selectable("System default", useDefault)) startMic();
        for (std::size_t i = 0; i < micNames.size(); ++i) {
          ImGui::PushID(static_cast<int>(i));
          if (app::ui::wrappedSelectable(micNames[i].c_str(), micChoice == micIds[i])) startMic(micIds[i]);
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      app::ui::sameLineIfFits(app::ui::buttonWidth("Refresh"));
      if (ImGui::Button("Refresh")) refreshMics();
      if (mic) {
        if (useDefault || longName) app::ui::caption(deviceName(mic));
        const bool stalled = now() - lastInput > 1.0;
        char level[48];
        std::snprintf(level, sizeof level, "Input peak %.1f dBFS", inputPeakDb);
        const float width = std::min(ImGui::GetContentRegionAvail().x, app::ui::buttonWidth("Input peak -120.0 dBFS"));
        const float fill = static_cast<float>(std::clamp((inputPeakDb + 90.0) / 90.0, 0.0, 1.0));
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImGui::GetStyleColorVec4(ImGuiCol_SliderGrab));
        ImGui::ProgressBar(fill, ImVec2(width, 0),
                           stalled ? "No input frames" : inputFrames ? level : "Starting microphone");
        ImGui::PopStyleColor();
        const char* hint = stalled ? "Check the device or reconnect the microphone."
                           : inputFrames >= app::kMicRate && inputPeakDb < -65.0
                               ? "Very quiet. Check the microphone connection and input level." : nullptr;
        if (hint) {
          app::ui::sameLineIfFits(ImGui::CalcTextSize(hint).x);
          app::ui::caption(hint);
        }
      }
    }
    if (!audioError.empty()) {
      ImGui::PushTextWrapPos();
      ImGui::TextColored(ImVec4(1, .65f, .42f, 1), "%s", audioError.c_str());
      ImGui::PopTextWrapPos();
    }
  }

  // Auditions temporarily take over the output. The recording, original
  // samples, playback position, loop points and processing stay intact.
  bool playPhrase(std::vector<double>& mono, int rateHz) {
    SDL_AudioSpec spec{};
    if (mono.empty() || rateHz <= 0 || !SDL_GetAudioStreamFormat(play, &spec, nullptr) || spec.freq <= 0)
      return false;
    // swapPreview upsamples in the callback. For a lower-rate source file,
    // downsample the phrase with SDL's filtered converter before locking.
    if (rateHz > spec.freq) {
      const SDL_AudioSpec from{SDL_AUDIO_F32, 1, rateHz}, to{SDL_AUDIO_F32, 1, spec.freq};
      if (mono.size() > std::numeric_limits<int>::max()/sizeof(float)) return false;
      const std::vector<float> input(mono.begin(), mono.end());
      Uint8* output = nullptr;
      int bytes = 0;
      if (!SDL_ConvertAudioSamples(&from, reinterpret_cast<const Uint8*>(input.data()),
            static_cast<int>(input.size()*sizeof(float)), &to, &output, &bytes)) return false;
      const std::unique_ptr<Uint8, decltype(&SDL_free)> buffer(output, SDL_free);
      if (bytes <= 0 || !output) return false;
      const auto* samples = reinterpret_cast<const float*>(output);
      mono.assign(samples, samples + bytes/sizeof(float));
      rateHz = spec.freq;
    }
    SDL_LockAudioStream(play);
    e().swapPreview(mono, spec.freq, false, false, rateHz);
    SDL_UnlockAudioStream(play);
    return true;
  }

  void drawBuilder() {
    if (!e().previewing.load()) builder.playbackEnded();
    builder.draw();
    if (builder.trackEditCancelled()) {
      selectView(3);
      return;
    }
    if (builder.wantStop()) stopPreview();
    if (auto audio = builder.takeAudio()) {
      const auto frames = audio->mono.size();
      if (playPhrase(audio->mono, static_cast<int>(app::audition::kRate))) {
        builderFrames = frames;
      } else {
        fileNotice = "Could not preview the player. Check your audio device.";
      }
    }
    if (auto p = builder.takeTrackPlayer()) {
      if (arrangement.applyPlayer(p->instrument, p->values)) selectView(3);
      else fileNotice = "Could not apply the player to this part.";
    }
  }

  void selectView(int requested) {
    if (builderView && requested != 4) builder.cancelPlayback();
    if (arrangeView != (requested == 3) || builderView != (requested == 4) ||
        (tunerView && requested != 1)) stopPreview();
    builderView = requested == 4;
    if (requested == 0) showStart=true;
    arrangeView = requested == 3;
    tunerView = requested == 1;
    referenceView = requested == 2;
    paramsDirty = true;
    if (referenceView) {
      if (mic) returnToFile();
      if (referenceDemo.entries.empty()) {
        const char* base = SDL_GetBasePath();
        const auto nearby = std::filesystem::path(base ? base : "") / "reference-suite.tsv";
        const auto local = std::filesystem::path("build_real_audio") / "reference-suite.tsv";
        if (std::filesystem::exists(nearby)) referenceDemo.open(nearby.string());
        else if (std::filesystem::exists(local)) referenceDemo.open(local.string());
        else {
          // Explorer launches may have a different working directory.
          for (auto parent = std::filesystem::path(base ? base : "").parent_path();
               !parent.empty() && parent != parent.parent_path(); parent = parent.parent_path()) {
            const auto suite = parent / "build_real_audio/reference-suite.tsv";
            if (std::filesystem::exists(suite)) { referenceDemo.open(suite.string()); break; }
          }
        }
      }
      if (!referenceDemo.entries.empty() && !referenceDemo.busy()) selectReference(std::max(0, referenceDemo.selected));
    }
  }

  bool showStart=true;

  bool atStart() const {
    return showStart && !builderView && !arrangeView && !tunerView && !referenceView && !mic &&
           !retryMic && !fileReady() && audioError.empty();
  }

  static constexpr std::array panelHelp{app::help::Equalizer,app::help::Dynamics,app::help::Pitch,
                                        app::help::Repair,app::help::Export};

  int currentHelp() const {
    using namespace app::help;
    if (builderView) return Builder;
    if (arrangeView) return Orchestra;
    if (referenceView) return References;
    if (tunerView) return mic || tunerPanel.instrument==app::tuner::General ? Tuning : Instruments;
    if (atStart()) return Start;
    return panelHelp[activePanel];
  }

  void openFileDialog(Pending kind) {
    static const SDL_DialogFileFilter score[] = {{"MMathEn arrangement", "mmusic"}};
    static const SDL_DialogFileFilter suite[] = {{"Reference suite", "tsv"}};
    static const SDL_DialogFileFilter audio[] = {{"WAV audio", "wav;wave"}};
    showDialog(kind,kind==Pending::ReferenceSuite ? suite : kind==Pending::Open ? audio : score);
  }

  void fileKeys() {
    const auto& io=ImGui::GetIO();
    if (!io.KeyCtrl || io.KeyAlt || io.KeySuper || io.KeyShift || io.WantTextInput ||
        ImGui::IsAnyItemActive() || ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup) ||
        busy() || referenceDemo.busy()) return;
    if (ImGui::IsKeyPressed(ImGuiKey_O,false))
      openFileDialog(arrangeView ? Pending::OpenScore : referenceView ? Pending::ReferenceSuite : Pending::Open);
    else if (arrangeView && ImGui::IsKeyPressed(ImGuiKey_S,false)) openFileDialog(Pending::SaveScore);
  }

  void drawStart() {
    using namespace app::ui;
    const float u=unit();
    const auto& style=ImGui::GetStyle();
    const auto available=ImGui::GetContentRegionAvail();
    const float width=std::min(available.x,990*u);
    const auto x=ImGui::GetCursorPosX()+.5f*(available.x-width);
    const float margin=std::clamp((available.y-510*u)*.25f,0.f,90*u);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY()+margin);
    ImGui::SetCursorPosX(x);
    if (ImGui::BeginChild("start",{width,0},ImGuiChildFlags_None,ImGuiWindowFlags_NoBackground)) {
      heading("What would you like to do?",28);
      caption("Drop a WAV recording or an editable .mmusic score anywhere on this window.");
      ImGui::Spacing();
      const bool wide=width>740*u;
      const float column=wide ? std::floor((width-style.ItemSpacing.x-style.ScrollbarSize)/2) : 0;
      const auto flags=ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize;
      if (ImGui::BeginChild("compose",{column,0},flags)) {
        ImGui::TextColored(accent,"MAKE MUSIC");
        heading("Build an arrangement",21);
        ImGui::TextWrapped("Start with the four-part example, choose Orchestra for 20 parts, or choose Blank to write your own.");
        if (button("Arrange",true)) selectView(3);
        sameLineIfFits(buttonWidth("Open score..."));
        if (ImGui::Button("Open score...")) openFileDialog(Pending::OpenScore);
        ImGui::Separator();
        heading("Play or tune",21);
        ImGui::TextWrapped("Try sounds on the piano keys, or select Microphone in the tuner to check your pitch.");
        if (ImGui::Button("Play piano")) {
          const auto old=tunerPanel.pitchRange();
          tunerPanel.selectInstrument(app::tuner::Piano);
          if (old!=tunerPanel.pitchRange()) {
            hist.assign(app::precisionHistorySize(rate,tunerPanel.pitchRange()),0);
            histPos=0; resetTuner();
          }
          tunerPanel.music.playOnClick=true;
          selectView(1);
        }
        sameLineIfFits(buttonWidth("Open tuner"));
        if (ImGui::Button("Open tuner")) selectView(1);
      }
      ImGui::EndChild();
      if (wide) ImGui::SameLine();
      if (ImGui::BeginChild("recordings",{column,0},flags)) {
        ImGui::TextColored(accent,"WORK WITH AUDIO");
        heading("Explore a recording",21);
        ImGui::TextWrapped("Listen, loop a phrase, adjust the sound and export a copy. Try the built-in demo without a file.");
        if (button("Open WAV...",true)) openFileDialog(Pending::Open);
        sameLineIfFits(buttonWidth("Play demo"));
        if (ImGui::Button("Play demo")) loadDemo();
        ImGui::Separator();
        heading("Check a live signal",21);
        ImGui::TextWrapped("See the microphone level and spectrum. Live input stays out of the speakers.");
        if (ImGui::Button("Use microphone")) { refreshMics(); startMic(micChoice); }
        sameLineIfFits(buttonWidth("Analyzer controls"));
        if (ImGui::Button("Analyzer controls")) showStart=false;
      }
      ImGui::EndChild();
      ImGui::Spacing();
      if (ImGui::Button("Getting started")) help.open(app::help::Start);
      sameLineIfFits(buttonWidth("Keyboard shortcuts"));
      if (ImGui::Button("Keyboard shortcuts")) help.open(app::help::Keys);
      sameLineIfFits(buttonWidth("No sound?"));
      if (ImGui::Button("No sound?")) help.open(app::help::Sound);
      if (status!=startMessage) ImGui::TextWrapped("%s",status.c_str());
    }
    ImGui::EndChild();
  }

  void drawHeader() {
    const float u = app::ui::unit();
    app::ui::heading("MMathEn", 22);
    static constexpr const char* views[] = {"Analyzer", "Music & tuner", "Reference recordings", "Arrange", "Player Builder"};
    int view = builderView ? 4 : arrangeView ? 3 : referenceView ? 2 : tunerView ? 1 : 0;
    int requested = -1;
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float remaining = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x - ImGui::GetItemRectMax().x;
    float navWidth = 0.0f;
    for (const char* name : views) navWidth += gap + app::ui::buttonWidth(name);
    if (navWidth + gap + app::ui::buttonWidth("Help  F1") <= remaining) {
      for (int i = 0; i < IM_ARRAYSIZE(views); ++i) {
        ImGui::SameLine();
        if (app::ui::button(views[i], view == i)) requested = i;
      }
    } else {
      const float comboW = app::ui::comboWidth(views);
      app::ui::sameLineIfFits(comboW);
      ImGui::SetNextItemWidth(comboW);
      if (ImGui::Combo("##view", &view, views, IM_ARRAYSIZE(views))) requested = view;
    }
    if (requested>=0) selectView(requested);
    app::ui::sameLineIfFits(app::ui::buttonWidth("Help  F1"));
    if (ImGui::Button("Help  F1")) help.open(currentHelp());
    const float muteW = app::ui::buttonWidth("Unmute sound");
    const float controlsW = muteW + 130.0f * u + 2.0f * gap + ImGui::CalcTextSize("MUTED").x;
    const float left = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - controlsW;
    if (ImGui::GetItemRectMax().x + gap <= ImGui::GetWindowPos().x + left) ImGui::SameLine(left);
    const bool silent = SDL_GetAudioStreamGain(play) == 0;
    if (silent) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.50f, .23f, .11f, 1));
    if (ImGui::Button(silent ? "Unmute sound" : "Mute sound", ImVec2(muteW, 0))) {
      output.muted = !silent;
      if (silent && output.volume == 0) output.volume = .5f;
      if (!output.apply(play)) status = std::string("Sound control failed: ") + SDL_GetError();
    }
    if (silent) ImGui::PopStyleColor();
    app::ui::sameLineIfFits(130 * u);
    ImGui::SetNextItemWidth(130 * u);
    float percent = output.volume * 100;
    if (ImGui::SliderFloat("##output-volume", &percent, 0, 100, "%.0f%%", ImGuiSliderFlags_AlwaysClamp)) {
      output.volume = percent / 100; output.muted = false;
      if (!output.apply(play)) status = std::string("Volume change failed: ") + SDL_GetError();
    }
    if (ImGui::IsItemHovered()) tooltipAtMouse("Output: %s\nListening volume. Analysis and exported audio are unchanged.", deviceName(play));
    if (silent) {
      app::ui::sameLineIfFits(ImGui::CalcTextSize("MUTED").x);
      ImGui::TextColored(ImVec4(1, .68f, .38f, 1), "MUTED");
    }
    ImGui::Separator();
  }

  void showDialog(Pending kind, const SDL_DialogFileFilter* filters,
                  std::optional<ExportRange> range = std::nullopt) {
    if (dialogOpen || overwrite || builder.dialogOpen()) return;
    dialogOpen = true;
    fileNotice.clear();
    auto* dialog = new Dialog{choices, {kind, trackGeneration, range, {}}};
    if (kind == Pending::SaveScore || kind == Pending::ExportMix) {
      dialog->request.generation = scoreGeneration;
      dialog->request.requestedScore = arrangement.score;
    }
    if (kind == Pending::ExportSvg || kind == Pending::ExportWav ||
        kind == Pending::SaveScore || kind == Pending::ExportMix)
      SDL_ShowSaveFileDialog(onChosen, dialog, window, filters, 1, nullptr);
    else
      SDL_ShowOpenFileDialog(onChosen, dialog, window, filters, 1, nullptr, false);
  }

  // SDL can call back from another thread or even after shutdown. Queue
  // cancellation as well so a cancelled Save never resumes a pending Open.
  static void SDLCALL onChosen(void* user, const char* const* list, int) {
    std::unique_ptr<Dialog> dialog(static_cast<Dialog*>(user));
    auto queue = dialog->queue.lock();
    if (!queue) return;
    dialog->request.failed = !list;
    if (list && list[0]) dialog->request.path = list[0];
    std::lock_guard<std::mutex> lock(queue->mutex);
    queue->ready.push_back(std::move(dialog->request));
  }

  bool isPlayerFile(const std::filesystem::path& path) const {
    const auto& players = builder.playersPath();
    return app::sameFile(path, players) || app::sameFile(path, std::filesystem::path(players) += ".bak");
  }

  void applyChoice(Choice item, bool confirmed = false) {
    if (item.path.empty()) {
      if (item.kind == Pending::SaveScore) incoming.reset();
      if (item.failed) fileNotice = "The file picker could not open. Check your desktop file dialog service.";
      return;
    }
    if (item.kind == Pending::Open) return loadPath(item.path);
    if (item.kind == Pending::OpenScore) return openScore(item.path);
    if (item.kind == Pending::ReferenceSuite) {
      if (!referenceDemo.busy() && referenceDemo.open(item.path)) selectReference(0);
      return;
    }
    if (item.kind == Pending::SaveScore || item.kind == Pending::ExportMix) {
      if (item.generation != scoreGeneration || item.requestedScore != arrangement.score) {
        incoming.reset();
        fileNotice = "The score changed. Choose Save or Export again for the current score.";
        return;
      }
    } else if (item.generation != trackGeneration || !fileReady()) {
      fileNotice = status = "The source changed. Choose a file again for this recording.";
      return;
    }
    if (item.kind == Pending::Reference) return startMatchAnalysis(item.path);

    // The picker only confirmed the path it returned, not a different file
    // that happens to have the extension we are about to append.
    const char* suffix = item.kind == Pending::SaveScore ? ".mmusic" :
                         item.kind == Pending::ExportSvg ? ".svg" : ".wav";
    const auto path = withExtension(item.path, suffix);
    if (isPlayerFile(path)) {
      incoming.reset();
      fileNotice = "Choose another destination. That file stores your players or their backup.";
      return;
    }
    if (incoming && app::sameFile(incoming->path, path)) {
      incoming.reset();
      fileNotice = "The new score is at that location. Save your draft to a different file first.";
      return;
    }
    if (!confirmed && path != item.path) {
      std::error_code ec;
      if (std::filesystem::exists(path, ec) || ec) {
        item.path = path;
        overwrite = std::move(item);
        return;
      }
    }
    if (item.kind == Pending::SaveScore) {
      if (!app::music::saveArrangement(arrangement.score, path)) {
        incoming.reset();
        fileNotice = "Could not save this score. Choose a writable file.";
        return;
      }
      arrangement.saved = arrangement.score;
      scorePath = path;
      arrangement.message = "Saved " + baseName(path);
      acceptScore();
    } else if (busy()) {
      fileNotice = "Finish the current job, then choose Export again.";
    } else if (item.kind == Pending::ExportMix) startMix(path);
    else if (item.kind == Pending::ExportSvg) exportSvg(path);
    else if (item.kind == Pending::ExportWav) startExport(path, item.range);
  }

  void filePrompts() {
    if (!dialogOpen && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) {
      if (overwrite) ImGui::OpenPopup("Replace existing file?");
      else if (incoming) ImGui::OpenPopup("Open another score?");
    }
    const float width = std::min(490.f * app::ui::unit(), .93f * ImGui::GetIO().DisplaySize.x);
    ImGui::SetNextWindowSize({width,0});
    if (ImGui::BeginPopupModal("Replace existing file?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      if (overwrite) {
        ImGui::TextWrapped("Adding the file extension would replace this file:");
        ImGui::TextWrapped("%s", overwrite->path.c_str());
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
          incoming.reset();
          overwrite.reset();
          ImGui::CloseCurrentPopup();
        }
        app::ui::sameLineIfFits(app::ui::buttonWidth("Replace file"));
        if (ImGui::Button("Replace file") && overwrite) {
          auto choice = std::move(*overwrite);
          overwrite.reset();
          ImGui::CloseCurrentPopup();
          applyChoice(std::move(choice), true);
        }
      } else ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
    ImGui::SetNextWindowSize({width,0});
    if (ImGui::BeginPopupModal("Open another score?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      if (incoming) {
        ImGui::TextWrapped("Save your changes before opening %s?", baseName(incoming->path).c_str());
        if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
          incoming.reset();
          ImGui::CloseCurrentPopup();
        }
        app::ui::sameLineIfFits(app::ui::buttonWidth("Save and open..."));
        if (ImGui::Button("Save and open...") && incoming) {
          ImGui::CloseCurrentPopup();
          openFileDialog(Pending::SaveScore);
        }
        app::ui::sameLineIfFits(app::ui::buttonWidth("Discard and open"));
        if (ImGui::Button("Discard and open") && incoming) {
          acceptScore();
          ImGui::CloseCurrentPopup();
        }
      } else ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
    if (!fileNotice.empty()) {
      if (ImGui::Button("Dismiss")) fileNotice.clear();
      app::ui::sameLineIfFits(200.f * app::ui::unit());
      ImGui::TextWrapped("%s",fileNotice.c_str());
    }
  }

  void drawArrangement() {
    using Action = app::music::ArrangePanel::Action;
    int playing = -1;
    const bool preview = e().previewing.load();
    if (preview && playingBeats) {
      SDL_LockAudioStream(play);
      if (e().previewing.load() && e().toneFrames() > 0) {
        playing = playingGrid.tickAt(playingFirstTick,playingFirstTick+2*playingBeats,
                                     double(e().tonePos)/e().toneFrames());
        if (!e().stopFrames) e().repeatTone = arrangement.repeat;
      }
      SDL_UnlockAudioStream(play);
    }
    if (mic) {
      ImGui::TextColored(app::ui::accent,"Microphone active");
      app::ui::sameLineIfFits(app::ui::buttonWidth("Disconnect"));
      if (ImGui::Button("Disconnect")) returnToFile();
    } else if (fileReady() && e().playing.load()) {
      if (ImGui::Button("Pause recording")) e().playing.store(false);
      app::ui::sameLineIfFits(app::ui::buttonWidth("Recording resumes after the mix."));
      app::ui::caption("Recording resumes after the mix.");
    }
    static const SDL_DialogFileFilter wav[] = {{"WAV audio", "wav"}};
    const bool rendering = job && job->kind==Job::Arrange;
    const bool repeat = arrangement.repeat;
    const auto action = arrangement.draw(rendering, preview, playing, rendering ? job->renderProgress.load() : 0,
                                         playing>=0 ? playingGrid.tempo[playing] : 0);
    if (playing>=0 && repeat!=arrangement.repeat) {
      SDL_LockAudioStream(play);
      if (!e().stopFrames) e().repeatTone=arrangement.repeat;
      SDL_UnlockAudioStream(play);
    }
    switch (action) {
      case Action::Play: startMix(); break;
      case Action::Stop:
        if (rendering) job->cancelled.store(true);
        stopPreview();
        break;
      case Action::Save: openFileDialog(Pending::SaveScore); break;
      case Action::Open: openFileDialog(Pending::OpenScore); break;
      case Action::Export: showDialog(Pending::ExportMix,wav); break;
      case Action::Listen: startMix({},true); break;
      case Action::EditPlayer: {
        const auto& part=arrangement.score.parts[arrangement.track];
        if (app::music::modeled(part.model()) &&
            builder.editTrack(app::music::playerInstrument(part.model()),part.player)) selectView(4);
        else arrangement.message="Could not open the track in Player Builder.";
        break;
      }
      case Action::None: break;
    }
  }

  void frame(double dt) {
    std::vector<Choice> todo;
    {
      std::lock_guard<std::mutex> lock(choices->mutex);
      todo.swap(choices->ready);
    }
    for (auto& item : todo) {
      dialogOpen = false;
      applyChoice(std::move(item));
    }
    pollJob();
    builder.update();
    referenceDemo.poll();
    if (paramsDirty) publish();
    pumpAudio(dt);
    const ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl && (!io.WantTextInput || help.visible) && !io.KeyAlt && !io.KeySuper) {
      if (ImGui::IsKeyPressed(ImGuiKey_Equal) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd))
        textZoom = std::min(150,textZoom+10);
      if (ImGui::IsKeyPressed(ImGuiKey_Minus) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract))
        textZoom = std::max(90,textZoom-10);
      if (ImGui::IsKeyPressed(ImGuiKey_0)) textZoom = 100;
    }
    ImGui::GetStyle().FontScaleMain = textZoom * .01f;
    const bool popup=ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup);
    const bool choosingFile = incoming || overwrite || dialogOpen || builder.dialogOpen();
    if (!popup && !confirmClose && !choosingFile && ImGui::IsKeyPressed(ImGuiKey_F1,false)) help.open(currentHelp());
    if (!help.requested && !confirmClose && !choosingFile) {
      fileKeys();
      playbackKeys();
    }

    ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("mmathEn", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    drawHeader();
    if (confirmClose) help.requested=false;
    help.draw(textZoom);
    if (help.goToTopic) {
      const auto panel=std::find(panelHelp.begin(),panelHelp.end(),help.selected);
      if (panel!=panelHelp.end() || help.selected==app::help::Playback) {
        selectView(0);
        showStart=false;
        if (panel!=panelHelp.end()) {
          activePanel=static_cast<int>(panel-panelHelp.begin());
          selectPanel=true;
        }
      } else if (help.selected==app::help::Tuning || help.selected==app::help::Instruments) {
        selectView(1);
      } else if (help.selected==app::help::Builder) {
        selectView(4);
      } else {
        selectView(3);
      }
    }
    filePrompts();
    // A single decision covers both documents. Approving a player discard
    // must never bypass an unsaved arrangement (or vice versa).
    if (confirmClose) {
      ImGui::OpenPopup("Unsaved changes");
      confirmClose = false;
    }
    if (ImGui::BeginPopupModal("Unsaved changes",nullptr,ImGuiWindowFlags_AlwaysAutoResize)) {
      const bool scoreChanged = arrangement.score != arrangement.saved;
      const bool playersChanged = builder.anyUnsaved();
      if (scoreChanged) ImGui::TextUnformatted("Your score has unsaved changes.");
      if (playersChanged) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::min(420.0f * app::ui::unit(), io.DisplaySize.x*.8f));
        ImGui::Text("Unsaved players: %s", builder.unsavedPlayers().c_str());
        ImGui::PopTextWrapPos();
      }
      if (scoreChanged && ImGui::Button("Return to score")) {
        selectView(3);
        ImGui::CloseCurrentPopup();
      }
      if (playersChanged && ImGui::Button("Return to Player Builder")) {
        selectView(4);
        ImGui::CloseCurrentPopup();
      }
      if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
      if (!playersChanged) ImGui::SameLine();
      if (ImGui::Button(playersChanged && scoreChanged ? "Discard both and close" : "Discard and close"))
        discardAndQuit = true;
      ImGui::EndPopup();
    }
    if (builderView) {
      drawBuilder();
      ImGui::End();
      return;
    }
    if (arrangeView) {
      if (ImGui::BeginChild("arrangement")) drawArrangement();
      ImGui::EndChild();
      ImGui::End();
      return;
    }
    if (referenceView) {
      if (ImGui::BeginChild("reference")) drawReferenceDemo();
      ImGui::EndChild();
      ImGui::End();
      return;
    }
    if (atStart()) {
      drawStart();
      ImGui::End();
      return;
    }
    drawTransport();
    ImGui::Separator();
    if (tunerView) {
      const auto previousRange=tunerPanel.pitchRange();
      tunerPanel.microphone = e().mode.load() == kMic;
      tunerPanel.music.previewing = e().previewing.load() || modelPreview.pending();
      tunerPanel.refined = streamingTuner.refined;
      tunerPanel.draw(tune, tuneLevelDb, e().mode.load() == kMic || (e().mode.load() == kFile && e().playing.load()));
      if(previousRange!=tunerPanel.pitchRange()) {
        hist.assign(app::precisionHistorySize(rate,tunerPanel.pitchRange()),0);
        histPos=0; resetTuner();
      }
      if (tunerPanel.music.stopRequested) {
        stopPreview();
        tunerPanel.music.stopRequested = false;
      }
      if(!tunerPanel.music.audition.empty()) {
        previewNotes(tunerPanel.music.audition, tunerPanel.music.arpeggiate, tunerPanel.music.strum);
        tunerPanel.music.audition.clear();
        tunerPanel.music.arpeggiate = false;
        tunerPanel.music.strum = false;
      }
      if (auto w = modelPreview.poll(tunerPanel.performance.voice)) {
        if (!playPhrase(w->samples, static_cast<int>(w->rate.value())))
          tunerPanel.music.previewError = "Cannot preview this note. Try a different pitch.";
      }
      ImGui::End();
      return;
    }

    const auto& style = ImGui::GetStyle();
    const float u = app::ui::unit();
    const ImVec2 available = ImGui::GetContentRegionAvail();
    char info[160];
    std::snprintf(info, sizeof info, "%.0f Hz, Hann %zu (%.2f Hz bins), hop %zu (%.0f frames/s)", rate,
                  frameSize, rate / static_cast<double>(frameSize), hop, rate / static_cast<double>(hop));
    const bool splitStatus = ImGui::CalcTextSize(status.c_str()).x + ImGui::CalcTextSize("  |  ").x +
                             ImGui::CalcTextSize(info).x > available.x;
    const std::string footer = status + (splitStatus ? "\n" : "  |  ") + info;
    const float statusH = ImGui::CalcTextSize(footer.c_str(), nullptr, false, available.x).y + style.ItemSpacing.y;

    // Reserve space for all tab names. Shrink their padding before moving plots below the controls.
    static constexpr const char* tabs[] = {"EQ", "Dynamics", "Pitch/Time", "Repair", "Settings"};
    const int count = IM_ARRAYSIZE(tabs);
    float labelsW = (count - 1) * style.ItemInnerSpacing.x;
    for (const char* name : tabs) labelsW += ImGui::CalcTextSize(name).x + 1.0f;
    const float meterW = std::max(46.0f * u, ImGui::CalcTextSize("dBFS").x + 4.0f);
    const float minLeft = meterW + style.ItemSpacing.x +
                          std::max(300.0f * u + style.ScrollbarSize, labelsW + count * style.ItemInnerSpacing.x);
    const bool stacked = available.x < minLeft + style.ItemSpacing.x + 290.0f * u;
    const float leftW = stacked ? available.x : std::max(minLeft, std::min(530.0f * u, available.x * 0.42f));
    const float bodyH = std::max(235.0f * u, available.y - statusH);
    ImGui::BeginChild("left", ImVec2(leftW, stacked ? std::max(310.0f * u, bodyH * 0.48f) : bodyH));
    ImGui::BeginChild("tabs", ImVec2(leftW - meterW - style.ItemSpacing.x, 0.0f));
    const float tabPad = (ImGui::GetContentRegionAvail().x - labelsW) / (2.0f * count);
    if (tabPad < 1.0f) {
      ImGui::SetNextItemWidth(-1.0f);
      ImGui::Combo("##panel", &activePanel, tabs, count);
      selectPanel = true;
    } else {
      ImGui::PushStyleVarX(ImGuiStyleVar_FramePadding, std::min(std::floor(tabPad), style.FramePadding.x));
      if (ImGui::BeginTabBar("panels")) {
        const int requested = selectPanel ? activePanel : -1;
        for (int i = 0; i < count; ++i) {
          if (ImGui::BeginTabItem(tabs[i], nullptr, requested == i ? ImGuiTabItemFlags_SetSelected : 0)) {
            activePanel = i;
            ImGui::EndTabItem();
          }
        }
        ImGui::EndTabBar();
        selectPanel = false;
      }
      ImGui::PopStyleVar();
    }
    // Scroll each panel independently so navigation stays reachable.
    if (ImGui::BeginChild(tabs[activePanel])) {
      switch (activePanel) {
        case 0: panelEq(ImGui::GetContentRegionAvail().x); break;
        case 1: panelDynamics(); break;
        case 2: panelTransform(); break;
        case 3: panelRepair(); break;
        case 4: panelSettings(); break;
      }
    }
    ImGui::EndChild();
    ImGui::EndChild();
    ImGui::SameLine();
    ImGui::BeginChild("meters", ImVec2(meterW, 0.0f));
    ImGui::TextUnformatted("dBFS");
    drawVMeter("level", ImVec2(meterW - 4.0f, std::max(60.0f, ImGui::GetContentRegionAvail().y)), meterRmsDb,
               meterPeakDb, -60.0, 0.0, now() < clipLightUntil);
    ImGui::EndChild();
    ImGui::EndChild();
    if (!stacked) ImGui::SameLine();

    ImGui::BeginChild("right", ImVec2(0.0f, stacked ? std::max(400.0f * u, bodyH * 0.52f) : bodyH));
    drawLoudness();
    const float w = ImGui::GetContentRegionAvail().x;
    const float gapY = ImGui::GetStyle().ItemSpacing.y;
    float avail = ImGui::GetContentRegionAvail().y;
    if (e().mode.load() == kFile && overview) {
      const float overviewH = std::max(72.0f, 5.5f * ImGui::GetTextLineHeight());
      drawOverview(ImVec2(w, overviewH));
      avail -= overviewH + gapY;
    }
    drawBars(ImVec2(w, std::max(100.0f * u, avail * 0.38f - gapY)));
    drawSpectrum(ImVec2(w, std::max(80.0f * u, avail * 0.32f - gapY)), dt);
    drawSpectrogram(ImVec2(w, std::max(80.0f * u, ImGui::GetContentRegionAvail().y)));
    ImGui::EndChild();

    app::ui::caption(footer.c_str());
    ImGui::End();
  }
};

void printUsage() {
  std::puts(R"(MMathEn desktop
Usage
  mmathen [recording.wav] [options]
  mmathen [--arrange | --symphony] [score.mmusic] [--export mix.wav]
  mmathen --reference-demo reference-suite.tsv [--reference-track N]
  mmathen --builder [instrument-key] [--builder-play] [--players FILE] [--builder-load NAME]

Press F1 in the app for searchable help. Drop a WAV or score on the window to open it.
  --arrange      Open the four-part starter score or a supplied .mmusic file
  --symphony     Start with Northwind, a 20-part orchestral score
  --mic          Use the microphone for analysis or tuning
  --mute         Start with listening muted
  --calibration  Show device calibration in Music & tuner
  -h, --help     Print this guide and exit

Instruments
  --tuner  --piano  --orchestra  --guitar  --bass  --ukulele  --violin
  --viola  --cello  --mandolin  --mandola  --double-bass

Player Builder
  --builder [KEY]   Open a modeled instrument, such as cello, drum_kit or alto_sax
  --builder-play    Render and preview a phrase without replacing the recording
  --players FILE    Use a separate player library
  --builder-load NAME    Open a saved player by name or instrument:name

Recording controls
  --tab eq|dyn|fx|repair|set        --eqmode graphic|parametric|match
  --preset N    Graphic preset 0 to 5     --seek SECONDS
  --comp        Enable compressor          --truepeak    Enable true-peak limiting
  --flat        Disable EQ, compressor and limiter
  --shift SEMITONES   --tempo PERCENT    --method psola|pv|pghi|hybrid
  --match reference.wav    --normalize    --linear

Rendering
  --export FILE.wav          Write a 24-bit stereo WAV
  --export-range FROM TO     Export seconds FROM to TO of a recording
  --capture FILE.png         Save a screenshot and FILE.png.txt, then exit
  --seconds S                Wait S seconds for capture after processing
  Use --capture for an unattended export. Without a source, Analyzer captures use the demo.
  Choose separate paths for sources, exports, screenshots and their text reports.
  Recording effects apply to WAV recordings only. --mic cannot be combined with a file.

Examples
  mmathen --piano
  mmathen --builder cello --builder-play
  mmathen --mandolin --mic
  mmathen --symphony --export Northwind.wav --capture score.png
  mmathen take.wav --export clip.wav --export-range 2 7 --capture clip.png)");
}

}  // namespace

int main(int argc, char* argv[]) {
  std::string capturePath, openPath, matchPath, exportPath, referencePath;
  int referenceTrack = 0, instrumentArg=0;
  bool referenceTrackSet = false;
  bool arrangeArg=false, symphonyArg=false;
  bool builderArg=false, builderPlay=false;
  std::string builderKey, builderLoad, playersArg;
  mmathen::PlayerInstrument builderInstrument{};
  double captureSeconds = 3.0, seekAt = -1.0;
  std::optional<std::pair<double, double>> exportSeconds;
  bool mute = false, useMic = false, compArg = false, transformArg = false, flatArg = false, truePeakArg = false,
       normalizeArg = false, linearArg = false, tunerArg = false, calibrationArg = false;
  int presetArg = -1, tabArg = -1, eqModeArg = -1, methodArg = -1;
  float shiftArg = 0.0f, tempoArg = 100.0f;
  const auto invalid=[](const std::string& argument, const char* expected) {
    std::fprintf(stderr, "MMathEn: %s %s. Run with --help for examples.\n",argument.c_str(),expected);
    return 1;
  };
  const auto number=[](std::string_view text, auto& value) {
    if (text.starts_with('+')) {
      text.remove_prefix(1);
      if (text.starts_with('-')) return false;
    }
    const auto end=text.data()+text.size();
    const auto parsed=std::from_chars(text.data(),end,value);
    return parsed.ec==std::errc{} && parsed.ptr==end && std::isfinite(value);
  };
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    if (a=="-h" || a=="--help") { printUsage(); return 0; }
    const std::string_view next = i+1<argc ? argv[i+1] : "";
    const bool more = !next.empty() && !next.starts_with("--") && next!="-h";
    static constexpr std::string_view arguments[]{"--capture","--reference-demo","--reference-track",
      "--players","--builder-load","--seconds","--preset","--tab","--eqmode","--seek","--match","--shift","--tempo","--method","--export"};
    if (!more && std::find(std::begin(arguments),std::end(arguments),a)!=std::end(arguments))
      return invalid(a,"needs a value");
    if (a == "--capture" && more) {
      capturePath = argv[++i];
    } else if (a == "--reference-demo" && more) {
      referencePath = argv[++i];
    } else if (a == "--reference-track" && more) {
      referenceTrackSet = true;
      if (!number(argv[++i],referenceTrack) || referenceTrack<0) return invalid(a,"needs a nonnegative track index");
    } else if (a == "--seconds" && more) {
      if (!number(argv[++i],captureSeconds) || captureSeconds<0) return invalid(a,"needs a nonnegative time");
    } else if (a == "--preset" && more) {
      if (!number(argv[++i],presetArg) || presetArg<0 || presetArg>=int(app::kGraphicPresets.size()))
        return invalid(a,"needs a preset number from 0 to 5");
    } else if (a == "--tab" && more) {
      const std::string t = argv[++i];
      tabArg = t == "dyn" ? 1 : t == "fx" ? 2 : t == "set" ? 4 : t == "repair" ? 3 : t == "eq" ? 0 : -1;
      if (tabArg<0) return invalid(a,"expects eq, dyn, fx, repair or set");
    } else if (a == "--eqmode" && more) {
      const std::string t = argv[++i];
      eqModeArg = t == "parametric" ? 1 : t == "match" ? 2 : t == "graphic" ? 0 : -1;
      if (eqModeArg<0) return invalid(a,"expects graphic, parametric or match");
    } else if (a == "--seek" && more) {
      if (!number(argv[++i],seekAt) || seekAt<0) return invalid(a,"needs a nonnegative time");
    } else if (a == "--match" && more) {
      matchPath = argv[++i];
    } else if (a == "--shift" && more) {
      if (!number(argv[++i],shiftArg)) return invalid(a,"needs a pitch change in semitones");
      transformArg = true;
    } else if (a == "--tempo" && more) {
      if (!number(argv[++i],tempoArg) || tempoArg<=0) return invalid(a,"needs a positive tempo percentage");
      transformArg = true;
    } else if (a == "--method" && more) {
      const std::string m = argv[++i];
      methodArg = m == "pv" ? 1 : m == "pghi" ? 2 : m == "hybrid" ? 3 : m == "psola" ? 0 : -1;
      if (methodArg<0) return invalid(a,"expects psola, pv, pghi or hybrid");
    } else if (a == "--export-range") {
      if (i + 2 >= argc) {
        std::fprintf(stderr, "--export-range requires start and end times in seconds.\n");
        return 1;
      }
      const char* from = argv[++i];
      const char* to = argv[++i];
      char *fromEnd = nullptr, *toEnd = nullptr;
      const double first = std::strtod(from, &fromEnd), end = std::strtod(to, &toEnd);
      if (fromEnd == from || *fromEnd || toEnd == to || *toEnd || !std::isfinite(first) ||
          !std::isfinite(end) || first < 0.0 || end <= first) {
        std::fprintf(stderr, "Expected a nonnegative start time and a later end time.\n");
        return 1;
      }
      exportSeconds.emplace(first, end);
    } else if (a == "--export" && more) {
      exportPath = argv[++i];
    } else if (a == "--linear") {
      linearArg = true;
    } else if (a == "--normalize") {
      normalizeArg = true;
    } else if (a == "--truepeak") {
      truePeakArg = true;
    } else if (a == "--flat") {
      flatArg = true;
    } else if (a == "--comp") {
      compArg = true;
    } else if (a == "--symphony") {
      arrangeArg = symphonyArg = true;
    } else if (a == "--arrange") {
      arrangeArg = true;
    } else if (a == "--builder") {
      builderArg = true;
      if (more && !next.starts_with("-")) {
        builderKey = argv[++i];
        if (!mmathen::playerInstrumentFromKey(builderKey, builderInstrument))
          return invalid(builderKey, "is not a Player Builder instrument key");
      }
    } else if (a == "--builder-play") {
      builderArg = builderPlay = true;
    } else if (a == "--players") {
      playersArg = argv[++i];
    } else if (a == "--builder-load") {
      builderArg = true;
      builderLoad = argv[++i];
    } else if (a == "--mic") {
      useMic = true;
    } else if (const int instrument = app::tuner::instrumentForOption(a); instrument >= 0) {
      tunerArg = true;
      instrumentArg = instrument;
    } else if (a == "--calibration") {
      calibrationArg = tunerArg = true;
    } else if (a == "--mute") {
      mute = true;
    } else {
      if (a=="--" && i+1<argc && openPath.empty() && i+2==argc) openPath=argv[++i];
      else if (a.starts_with("-")) return invalid(a,"is not a recognized option");
      else if (!openPath.empty()) return invalid(a,"is a second input file. Open one file at a time");
      else openPath=a;
    }
  }

  if (!SDL_strcasecmp(std::filesystem::path(openPath).extension().string().c_str(),".mmusic")) arrangeArg=true;
  const bool effects = compArg || truePeakArg || flatArg || presetArg >= 0 || eqModeArg >= 0;
  const bool offline = exportSeconds || transformArg || !matchPath.empty() || normalizeArg || linearArg;
  if (builderArg && (arrangeArg || tunerArg || useMic || !referencePath.empty() || effects ||
                      offline || tabArg >= 0 || methodArg >= 0 || seekAt >= 0 || !exportPath.empty()))
    return invalid("--builder", "accepts player options and an optional recording only");
  if (!builderLoad.empty() && !builderKey.empty())
    return invalid("--builder-load", "selects the instrument from the saved player. Omit the --builder key");
  if (referenceTrackSet && referencePath.empty())
    return invalid("--reference-track", "requires --reference-demo FILE");
  if (useMic && (!openPath.empty() || !referencePath.empty() || !exportPath.empty() || offline || seekAt >= 0))
    return invalid("--mic", "cannot be combined with an input file, export or offline recording commands");
  if (!referencePath.empty() && (!openPath.empty() || tunerArg || effects || offline || !exportPath.empty() ||
                                 tabArg >= 0 || methodArg >= 0))
    return invalid("--reference-demo", "requires a single suite without recording or instrument options");
  if (arrangeArg && (offline || effects || useMic || !referencePath.empty() || methodArg >= 0 ||
                     tabArg >= 0 || seekAt >= 0 || tunerArg || (!openPath.empty() &&
                     SDL_strcasecmp(std::filesystem::path(openPath).extension().string().c_str(),".mmusic")))) {
    return invalid("--arrange", "accepts a .mmusic score and --export, without recording or instrument options");
  }
  if (flatArg && (compArg || truePeakArg || presetArg > 0 || linearArg || !matchPath.empty()))
    return invalid("--flat", "disables processing. Remove the conflicting effects");
  if (presetArg >= 0 && (eqModeArg > 0 || !matchPath.empty()))
    return invalid("--preset", "requires Graphic EQ without --match");
  if (exportSeconds && exportPath.empty()) {
    std::fprintf(stderr, "--export-range also needs --export FILE.\n");
    return 1;
  }
  if (!exportPath.empty()) exportPath = withExtension(std::move(exportPath), ".wav");
  const std::string reportPath = capturePath.empty() ? "" : capturePath + ".txt";
  const auto libraryPath = playersArg.empty() ? mmathen::defaultPlayersPath() : std::filesystem::path(playersArg);
  auto backupPath = libraryPath;
  backupPath += ".bak";
  if (app::sameFile(libraryPath, backupPath))
    return invalid("--players", "requires separate library and backup files");
  for (const auto& path : {openPath, matchPath, referencePath, exportPath, capturePath, reportPath}) {
    if (app::sameFile(path, libraryPath) || app::sameFile(path, backupPath))
      return invalid("--players", "requires a library and backup separate from inputs and outputs");
  }
  if (!playersArg.empty()) {
    std::error_code ec;
    if ((std::filesystem::exists(libraryPath, ec) && !std::filesystem::is_regular_file(libraryPath,ec)) || ec)
      return invalid("--players", "needs a readable file or a new filename");
  }
  const std::string* outputs[]{&exportPath, &capturePath, &reportPath};
  for (const auto* output : outputs) {
    if (output->empty()) continue;
    for (const auto* input : {&openPath, &matchPath, &referencePath}) {
      if (app::sameFile(*input, *output))
        return invalid(*output, "would replace an input. Choose separate paths");
    }
  }
  if (app::sameFile(exportPath,capturePath) || app::sameFile(exportPath,reportPath) ||
      app::sameFile(capturePath,reportPath))
    return invalid("--capture", "needs separate paths for the export, screenshot and report");

  app::ExportFile imageFile, reportFile;
  if (!capturePath.empty()) {
    if (!imageFile.prepare(capturePath)) {
      std::fprintf(stderr, "Cannot create screenshot at %s\n", capturePath.c_str());
      return 2;
    }
    if (!reportFile.prepare(reportPath)) {
      std::fprintf(stderr, "Cannot create capture report at %s\n", reportPath.c_str());
      return 2;
    }
  }
  const auto startupError = [](const char* reason, SDL_Window* parent = nullptr) {
    const std::string message = reason;
    std::fprintf(stderr, "MMathEn: %s\n", message.c_str());
#ifdef __linux__
    // Opening a second X11 connection for a dialog also fails without a display.
    if (SDL_WasInit(SDL_INIT_VIDEO))
#endif
      SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "MMathEn", message.c_str(), parent);
    SDL_Quit();
    return 1;
  };
  SDL_SetHint(SDL_HINT_AUDIO_DEVICE_STREAM_ROLE, "Music");
  if (!SDL_Init(SDL_INIT_VIDEO)) return startupError(SDL_GetError());
  if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) return startupError(SDL_GetError());
  const float scale = SDL_GetDisplayContentScale(SDL_GetPrimaryDisplay());
  const float s = scale > 0.0f ? scale : 1.0f;
  auto appPtr = std::make_unique<App>();
  App& a = *appPtr;
  a.tunerView = tunerArg;
  a.builder.setPlayersPath(libraryPath);
  // Dialog callbacks are consumed on the UI thread. Recheck protected
  // locations there, since the open recording or score may have changed.
  a.builder.allowWrite = [&a, openPath, matchPath, referencePath, exportPath, capturePath, reportPath]
      (const std::filesystem::path& path) {
    for (const auto* input : {&openPath, &matchPath, &referencePath, &exportPath, &capturePath, &reportPath})
      if (app::sameFile(path,*input)) return false;
    return !app::sameFile(path,a.scorePath) && !app::sameFile(path,a.recordingPath) &&
           (!a.job || !app::sameFile(path,a.job->destination)) &&
           (!a.incoming || !app::sameFile(path,a.incoming->path));
  };
  if (!builderKey.empty()) a.builder.select(builderInstrument);
  if (!builderLoad.empty() && !a.builder.loadByName(builderLoad)) {
    std::fprintf(stderr, "Cannot load player: %s\n",a.builder.loadError().c_str());
    appPtr.reset();
    SDL_Quit();
    return 1;
  }
  a.tunerPanel.selectInstrument(instrumentArg);
  a.tunerPanel.showCalibration = calibrationArg;
  a.window = SDL_CreateWindow("MMathEn: music, piano, tuning & sound", static_cast<int>(1500 * s),
                              static_cast<int>(900 * s), SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
  if (!a.window) return startupError(SDL_GetError());
  a.builder.window = a.window;
  a.renderer = SDL_CreateRenderer(a.window, nullptr);
  if (!a.renderer) return startupError(SDL_GetError(), a.window);
  SDL_SetRenderVSync(a.renderer, 1);
  a.gramTex = SDL_CreateTexture(a.renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, App::kGramW,
                                App::kGramH);
  if (a.gramTex) SDL_SetTextureScaleMode(a.gramTex, SDL_SCALEMODE_LINEAR);

  auto ring = SpscRing::create(std::size_t{1} << 17);
  if (!ring.ok()) return startupError("Could not create the audio buffer.", a.window);
  a.e().ring = std::move(ring).value();
  if (!a.e().buildProcessors(48000.0)) return startupError("Could not initialize audio processing.", a.window);
  a.resetParametric();
  const SDL_AudioSpec spec{SDL_AUDIO_F32, 2, 48000};
  a.play = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, app::playCallback, a.engine.get());
  if (!a.play) return startupError(SDL_GetError(), a.window);
  a.output.muted = mute;
  if (!a.output.apply(a.play) || !SDL_ResumeAudioStreamDevice(a.play))
    return startupError(SDL_GetError(), a.window);

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  const std::filesystem::path systemFont("C:/Windows/Fonts/segoeui.ttf");
  if (std::filesystem::exists(systemFont)) io.Fonts->AddFontFromFileTTF(systemFont.string().c_str(), 16);
  else io.Fonts->AddFontDefaultVector();
  app::ui::theme(s);
  ImGui_ImplSDL3_InitForSDLRenderer(a.window, a.renderer);
  ImGui_ImplSDLRenderer3_Init(a.renderer);

  a.setSourceRate(48000.0);
  if (presetArg >= 0)
    a.eq.gains = app::kGraphicPresets[std::min(static_cast<std::size_t>(presetArg), app::kGraphicPresets.size() - 1)];
  if (tabArg >= 0) a.activePanel = tabArg;
  if (eqModeArg >= 0) a.eq.mode = static_cast<EqMode>(eqModeArg);
  if (eqModeArg == 1) {  // a visible parametric example for captures
    a.eq.pbands[0].on = true;
    a.eq.pbands[0].freq = 60.0f;
    a.eq.pbands[1].gain = 4.0f;
    a.eq.pbands[2].gain = -6.0f;
    a.eq.pbands[2].q = 2.0f;
    a.eq.pbands[3].gain = 3.0f;
    a.eq.pbands[4].gain = 5.0f;
  }
  if (compArg) {
    a.compOn = true;
    a.comp.thresholdDb = -30.0;
    a.comp.ratio = 6.0;
  }
  if (flatArg) {  // every stage off: an export must equal its source
    a.eq.on = false;
    a.compOn = false;
    a.limOn = false;
  }
  a.exportNormalize = normalizeArg;
  a.exportLinearPhase = linearArg;
  if (truePeakArg) {
    a.lim.truePeak = true;
    a.rebuildLimiter();
  }
  if (methodArg >= 0) a.method = methodArg;
  a.shiftSemis = shiftArg;
  a.tempoPct = tempoArg;
  if (arrangeArg) {
    a.arrangeView = true;
    if (symphonyArg) a.arrangement.saved=a.arrangement.score=app::music::symphony();
    if (!openPath.empty()) {
      const auto score=app::music::openArrangement(openPath);
      if (score) {
        a.scorePath = openPath;
        a.arrangement.saved=a.arrangement.score=*score;
      }
      else {
        a.arrangement.message="Cannot open this score. Showing the example.";
        a.lastJobFailed=true;
        std::fprintf(stderr,"Cannot open %s\n", openPath.c_str());
      }
    }
    if (!exportPath.empty() && !a.lastJobFailed) a.startMix(exportPath);
    exportPath.clear();
  } else if (!referencePath.empty()) {
    a.referenceView = true;
    a.paramsDirty = true;
    if (a.referenceDemo.open(referencePath)) a.selectReference(referenceTrack);
  } else if (useMic) {
    a.refreshMics();
    a.startMic();
  } else if (!openPath.empty()) {
    a.loadPath(openPath);
  } else if (!capturePath.empty() && !builderArg) {
    a.loadDemo();
  }
  if (builderArg) {
    a.selectView(4);
    if (builderPlay) a.builder.play();
  }
  const auto pending = [&] { return transformArg || !matchPath.empty() || !exportPath.empty(); };

  double start = a.now(), last = start;
  bool seekDone = false, running = true;
  int rc = 0;
  while (running) {
    SDL_Event ev;
    while (SDL_PollEvent(&ev)) {
      ImGui_ImplSDL3_ProcessEvent(&ev);
      if (ev.type == SDL_EVENT_QUIT) running = false;
      if (ev.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && ev.window.windowID == SDL_GetWindowID(a.window))
        running = false;
      if (ev.type == SDL_EVENT_DROP_FILE && ev.drop.data) a.loadPath(ev.drop.data);
      if ((ev.type == SDL_EVENT_AUDIO_DEVICE_ADDED || ev.type == SDL_EVENT_AUDIO_DEVICE_REMOVED ||
           ev.type == SDL_EVENT_AUDIO_DEVICE_FORMAT_CHANGED) && ev.adevice.recording) {
        a.recordingDeviceChanged(ev.adevice);
      }
    }
    if (!running && (a.arrangement.score != a.arrangement.saved || a.builder.anyUnsaved())) {
      running = true;
      a.confirmClose = !a.incoming && !a.overwrite && !a.dialogOpen && !a.builder.dialogOpen();
      if (SDL_GetWindowFlags(a.window) & SDL_WINDOW_MINIMIZED) SDL_RestoreWindow(a.window);
    }
    if (!running) break;
    if (SDL_GetWindowFlags(a.window) & SDL_WINDOW_MINIMIZED) {
      SDL_Delay(10);
      a.pollJob();
      a.pumpAudio(0.01);
      continue;
    }
    // Match the rendered audio. Never export an unprocessed fallback after a
    // requested operation failed, or overwrite its diagnostic with success.
    if (pending() && !a.busy()) {
      if (!a.fileReady() || a.lastJobFailed) {
        a.lastJobFailed = true;
        transformArg = false;
        matchPath.clear();
        exportPath.clear();
      } else if (transformArg) {
        a.startTransform();
        transformArg = false;
      } else if (!matchPath.empty()) {
        a.startMatchAnalysis(matchPath);
        matchPath.clear();
      } else if (!a.paramsDirty) {
        if (!exportSeconds) {
          a.startExport(exportPath);
        } else if (exportSeconds->second > a.trackSeconds) {
          a.status = "Export range extends past the end of the recording.";
          a.lastJobFailed = true;
        } else {
          const auto frameAt = [&](double sec) { return static_cast<std::size_t>(std::llround(sec * a.fileRate)); };
          a.startExport(exportPath, App::ExportRange{frameAt(exportSeconds->first), frameAt(exportSeconds->second)});
        }
        exportPath.clear();
      }
    }
    const double t = a.now();
    const double dt = std::clamp(t - last, 0.0, 0.1);
    last = t;
    if (!seekDone && seekAt >= 0.0 && !a.busy() && !pending() &&
        t - start >= std::min(1.0, captureSeconds * 0.5)) {
      a.seek(seekAt);
      seekDone = true;
    }
    if (a.busy() || a.referenceDemo.busy() || a.builder.busy() || a.modelPreview.pending()) start = t;  // captures wait for background jobs

    ImGui_ImplSDLRenderer3_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
    a.frame(dt);
    if (a.discardAndQuit) running = false;
    ImGui::Render();
    SDL_SetRenderScale(a.renderer, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
    SDL_SetRenderDrawColor(a.renderer, 10, 9, 20, 255);
    SDL_RenderClear(a.renderer);
    ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), a.renderer);

    if (!capturePath.empty() && !pending() && !a.busy() && !a.referenceDemo.busy() &&
        !a.builder.busy() && !a.modelPreview.pending() && t - start >= captureSeconds) {
      SDL_Surface* shot = SDL_RenderReadPixels(a.renderer, nullptr);
      SDL_IOStream* png = shot ? SDL_IOFromFile(imageFile.path().c_str(), "wb") : nullptr;
      bool saved = png && SDL_SavePNG_IO(shot, png, false) && SDL_FlushIO(png);
      if (png && !SDL_CloseIO(png)) saved = false;
      if (shot) SDL_DestroySurface(shot);
      const int sections = static_cast<int>(a.designSections().size());
      bool reported = false;
      if (SDL_IOStream* f = SDL_IOFromFile(reportFile.path().c_str(), "wb")) {
        reported = true;
        const auto report = [&](const char* format, auto... args) {
          if (!reported) return;
          char* line = nullptr;
          const int length = SDL_asprintf(&line, format, args...);
          reported = length > 0 && SDL_WriteIO(f, line, static_cast<std::size_t>(length)) ==
                                    static_cast<std::size_t>(length);
          SDL_free(line);
        };
        report(
                     "saved=%d\nstatus=%s\nrate=%.0f\ntrackSeconds=%.3f\nanalysisFrames=%llu\n"
                     "position=%llu\nclips=%llu\neqSections=%d\neqMaxDb=%.3f\ncompGrDb=%.2f\n"
                     "limGrDb=%.2f\nrmsDb=%.2f\npeakDb=%.2f\ntuneHz=%.3f\ntuneVoiced=%d\n"
                     "matchErrDb=%.3f\nintegratedLufs=%.2f\nmomentaryLufs=%.2f\ntruePeakDbtp=%.2f\n",
                     saved ? 1 : 0, a.status.c_str(), a.rate, a.trackSeconds,
                     static_cast<unsigned long long>(a.framesAnalysed),
                     static_cast<unsigned long long>(a.e().shownPos.load()),
                     static_cast<unsigned long long>(a.e().clips.load()), sections, a.eqMaxDb,
                     static_cast<double>(a.e().compGrDb.load()), static_cast<double>(a.e().limGrDb.load()),
                     a.meterRmsDb, a.meterPeakDb, a.tune.frequencyHz, a.tune.voiced ? 1 : 0,
                     a.match ? a.match->predictedErrorDb : -1.0,
                     a.loudness ? a.loudness->integratedLufs() : kLoudnessFloor,
                     a.loudness ? a.loudness->momentaryLufs() : kLoudnessFloor,
                     a.loudness ? a.loudness->truePeakDbtp() : kLoudnessFloor);
        if (a.referenceView) report("referenceTrack=%s\nreferenceReady=%d\nreferenceEngine=%s\nreferenceAccuracy=%.15f\nreferenceEligible=%.15f\nreferenceError=%s\n", a.referenceDemo.data.id.c_str(), a.referenceDemo.ready ? 1 : 0, a.referenceDemo.measured.engine.c_str(), a.referenceDemo.result.accuracy(), a.referenceDemo.result.eligible, a.referenceDemo.error.c_str());
        report("helpOpen=%d\nhelpTopic=%s\nhelpResults=%d\nwelcome=%d\n",
            a.help.visible ? 1 : 0,a.help.results.count ? app::help::topics[a.help.selected].title : "",
            a.help.results.count,a.atStart() ? 1 : 0);
        report("builderView=%d\nbuilderFrames=%llu\n", a.builderView ? 1 : 0,
               static_cast<unsigned long long>(a.builderFrames));
        report("arrangeView=%d\n",a.arrangeView ? 1 : 0);
        if (a.arrangeView) report("arrangeStatus=%s\nbpm=%d\nbars=%d\n",
            a.arrangement.message.c_str(),a.arrangement.score.bpm,a.arrangement.score.bars);
        if (a.arrangeView) report("tracks=%d\ntrack=%d\ntick=%d\n",
            a.arrangement.score.tracks(),a.arrangement.track,a.arrangement.tick);
        if (a.tunerView) {
          const auto& panel = a.tunerPanel;
          for (const auto& item : app::music::voices)
            if (item.voice == panel.performance.voice) report("previewVoice=%s\n",item.name);
          const auto& reading = panel.last;
          const auto tuning = panel.strings.tuning;
          const int stringNumber = reading.string < 0 || tuning < 0 ? 0 :
              app::tuner::tunings[tuning].strings - reading.string;
          report("instrument=%s\ntuning=%s\ntargetHz=%.6f\ntargetString=%d\ntargetCents=%.4f\n",
                       app::tuner::instruments[panel.instrument].name,
                       tuning < 0 || panel.strings.chromatic ? "Chromatic" : app::tuner::tunings[tuning].name,
                       reading.targetHz, stringNumber, reading.deviation);
        }
        const float gain = SDL_GetAudioStreamGain(a.play);
        report("outputGain=%.6f\noutputMuted=%d\nsourceMode=%d\ntunerView=%d\n", gain, gain == 0.0f ? 1 : 0, a.e().mode.load(), a.tunerView ? 1 : 0);
        report("audioDriver=%s\noutputDevice=%s\ninputDevice=%s\ninputFrames=%llu\ninputPeakDb=%.2f\naudioError=%s\n",
                     SDL_GetCurrentAudioDriver(), App::deviceName(a.play), App::deviceName(a.mic),
                     static_cast<unsigned long long>(a.inputFrames), a.inputPeakDb, a.audioError.c_str());
        SDL_AudioSpec deviceSpec{};
        if (SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(a.play), &deviceSpec, nullptr))
          report("outputFormat=%u\noutputChannels=%d\noutputRate=%d\n", static_cast<unsigned>(deviceSpec.format), deviceSpec.channels, deviceSpec.freq);
        if (!SDL_FlushIO(f)) reported = false;
        if (!SDL_CloseIO(f)) reported = false;
      }
      if (saved && reported) {
        saved = imageFile.publish();
        if (saved) reported = reportFile.publish();
      }
      if (!saved) std::fprintf(stderr, "Cannot save screenshot at %s\n", capturePath.c_str());
      if (!reported) std::fprintf(stderr, "Cannot save capture report at %s\n", reportPath.c_str());
      const bool sourceOk = arrangeArg || (builderArg && openPath.empty()) || (useMic ? a.mic && a.inputFrames && a.now() - a.lastInput <= 1.0 : a.fileReady());
      if (!saved || !reported) rc = 2;
      else if (!sourceOk || !a.audioError.empty()) rc = 3;
      else if (a.lastJobFailed || (builderPlay && (!a.builderFrames || a.builder.failed()))) rc = 4;
      running = false;
    }
    SDL_RenderPresent(a.renderer);
  }

  a.builder.shutdown();
  if (a.job) a.job->cancelled.store(true);
  if (a.referenceDemo.busy()) a.referenceDemo.worker.wait();
  if (a.job && a.job->thread.joinable()) a.job->thread.join();
  a.stopMic();
  SDL_DestroyAudioStream(a.play);
  ImGui_ImplSDLRenderer3_Shutdown();
  ImGui_ImplSDL3_Shutdown();
  ImGui::DestroyContext();
  if (a.gramTex) SDL_DestroyTexture(a.gramTex);
  if (a.overviewTex) SDL_DestroyTexture(a.overviewTex);
  SDL_DestroyRenderer(a.renderer);
  SDL_DestroyWindow(a.window);
  appPtr.reset();
  SDL_Quit();
  return rc;
}

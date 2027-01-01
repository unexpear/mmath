#include "instrument_voice.h"
#include "model_voice.h"
#include <mmathen/dsp/biquad.h>

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace app::music {
namespace bank {
extern const std::uint64_t samples[];
extern const std::uint64_t frames;
}

namespace {
constexpr int bankRate = 24000;
struct Recording {
  Voice voice;
  int midi, start, frames;
  const double* synthesized = nullptr;
  int rate() const { return synthesized ? 48000 : bankRate; }
};
constexpr Recording recordings[] = {
#include "samples/index.inc"
};

const Recording* nearest(Voice voice, int midi, const Recording* skip=nullptr,
                         const Recording* secondSkip=nullptr) {
  const Recording* best = nullptr;
  for (const auto& r : recordings) {
    if (&r==skip || &r==secondSkip) continue;
    if (r.voice == voice && (!best || std::abs(r.midi - midi) < std::abs(best->midi - midi)))
      best = &r;
  }
  return best;
}

double sample(const Recording& r, int frame) {
  if (frame < 0 || frame >= r.frames) return 0;
  if (r.synthesized) return r.synthesized[frame];
  const int i = r.start + frame;
  const auto word = bank::samples[i / 4];
  return static_cast<std::int16_t>(word >> (16 * (3 - i % 4))) / 32768.0;
}

// When pitching up or playing on a low-rate stream, low-pass before decimation.
// Tabulate the windowed sinc once so no trig is needed in the sample loop.
double resample(const Recording& r, double pos, double stride) {
  const int i = static_cast<int>(pos);
  if (stride <= 1.0) {
    const double t = pos - i;
    const double a = sample(r,i-1), b = sample(r,i), c = sample(r,i+1), d = sample(r,i+2);
    return b + .5*t*((c-a) + t*((2*a-5*b+4*c-d) + t*(3*(b-c)+d-a)));
  }
  constexpr int radius = 10, phases = 512;
  static const auto kernel = [] {
    std::array<double, radius*phases+1> table{};
    table[0] = 1;
    for (int k = 1; k < radius*phases; ++k) {
      const double x = std::numbers::pi * k / phases;
      table[k] = std::sin(x) / x * (.5 + .5*std::cos(x / radius));
    }
    return table;
  }();
  const double scale = .9 / stride;
  const int first = std::max(0, static_cast<int>(std::ceil(pos - radius / scale)));
  const int last = std::min(r.frames-1, static_cast<int>(pos + radius / scale));
  double sum = 0;
  for (int j = first; j <= last; ++j) {
    const int phase = static_cast<int>(std::abs(pos-j) * scale * phases + .5);
    sum += sample(r,j) * kernel[phase];
  }
  return sum * scale;
}

struct Envelope {
  double attack, release, swell;  // seconds, seconds, fractional change in level
};

Envelope envelope(Voice voice) {
  switch (voice) {
    case Voice::ModelViolin: case Voice::ModelViola: case Voice::ModelCello: case Voice::ModelBass:
    case Voice::Violin: case Voice::Violins: case Voice::Viola:
    case Voice::Cello: case Voice::DoubleBass: return {.018, .155, .055};
    case Voice::ModelFlute: case Voice::ModelClarinet: case Voice::ModelAltoSax:
    case Voice::Piccolo: case Voice::Flute: case Voice::Oboe:
    case Voice::Clarinet: case Voice::Bassoon: return {.009, .075, .042};
    case Voice::ModelTrumpet: case Voice::ModelTrombone:
    case Voice::Trumpet: case Voice::Horn:
    case Voice::Trombone: case Voice::Tuba: return {.006, .105, .036};
    default: return {0, .16, 0};
  }
}

// Some recorded attacks take several hundred milliseconds to speak. Keep
// enough of the original bow or breath for the requested note length.
int attackStart(const Recording& r, int lead) {
  const int block = r.rate() / 100;
  for (int start = 0; start + block <= std::min(r.frames,r.rate() / 2); start += block) {
    double energy = 0;
    for (int i = start; i < start + block; ++i) {
      const double v = sample(r,i);
      energy += v*v;
    }
    if (energy > block * .045 * .045) return std::max(0, start - lead);
  }
  return 0;
}

struct Loop {
  int begin, end, fade;
  double correlation;
};

// Look for a similar waveform in the body of the recording, away from
// both the attack and the release. Search one pitch period at several
// locations to match vibrato as well as the phase of the partials.
Loop findLoop(const std::vector<double>& audio, double period, bool alternate) {
  const int n = static_cast<int>(audio.size());
  const int fade = std::clamp(static_cast<int>(6*period), n/80, n/26);
  const int end = alternate ? n*82/100 : n*90/100;
  const int base = alternate ? n*29/100 : n*43/100;
  Loop best{base,end,fade,-1};
  const auto compare = [&](int begin) {
    double dot = 0, power = 0;
    // Bound the search cost independently of the output rate.
    constexpr int taps = 121;
    for (int k = 0; k < taps; ++k) {
      const int i = k*fade/taps;
      const double a = audio[begin+i], b = audio[end+i];
      dot += a*b;
      power += a*a + b*b;
    }
    const double match = 2*dot / (power + 1e-15);
    if (match > best.correlation) best = {begin,end,fade,match};
  };
  const int step = std::max(1,static_cast<int>(period/64));
  for (int j = 0; j < 4; ++j)
    for (int k = 0; k <= period; k += step) compare(base + j*(n/36) + k);
  const int coarse = best.begin;
  for (int k = 1; k < step; ++k) { compare(coarse-k); compare(coarse+k); }
  return best;
}

double ease(double t) { return t*t*(3-2*t); }

double sampleStride(const Recording& r, int midi, double a4, double rate) {
  return r.rate() / rate * (a4 / 440.0) * std::exp2((midi - r.midi) / 12.0);
}

constexpr double takes[] = {0, .55, -.85, .3, -.45, .95, -.2, .7, -.65};
int takeOffset(int rate, int variation, bool sustain) {
  return variation ? static_cast<int>((1+takes[variation])*rate*(sustain ? .004 : .0007)) : 0;
}

// Shape each player's sound before its release envelope. Filter state stays
// local to the note, even for chords, octave doubles and overlapping attacks.
struct ToneColor {
  mmathen::Biquad shelf, resonance;
  double attack, gain, decay;

  double apply(double value) {
    shelf.processBlock(&value,&value,mmathen::FrameCount{1});
    resonance.processBlock(&value,&value,mmathen::FrameCount{1});
    const double level=gain;
    gain*=decay;
    return value*level;
  }
};

std::optional<ToneColor> toneColor(Voice voice, double hz, double touch, mmathen::SampleRateHz rate) {
  using namespace mmathen;
  const auto corner=[&](double f) { return FrequencyHz{std::min(.43*rate.value(),f)}; };
  switch (voice) {
    case Voice::FeltPiano:
      // A softer impact spreads the hammer transient. Harder strikes
      // recover some high partials while keeping the rounded attack.
      return ToneColor{Biquad(makeHighShelf(corner(420+hz+540*touch),-19+7*touch,.65,rate).value()),
                       Biquad(makeLowpass(corner(2200+1.5*hz+1500*touch),.68,rate).value()),
                       .010-.007*touch,.91,std::exp(-.42/rate.value())};
    case Voice::MutedStrings:
      // Reduce the bridge's upper-mid projection as well as bow noise.
      return ToneColor{Biquad(makeHighShelf(corner(1150+.65*hz),-13+4*touch,.62,rate).value()),
                       Biquad(makePeaking(corner(2750),-5,.92,rate).value()),.009,.94,1};
    case Voice::MutedTrumpet:
      // The bell mute weakens the low partials and emphasizes a band
      // above them. The band stays fixed as the player changes pitch.
      return ToneColor{Biquad(makeLowShelf(corner(980),-9,.68,rate).value()),
                       Biquad(makePeaking(corner(1850),4+3*touch,1.65,rate).value()),.001,.86,1};
    case Voice::DampedHarp:
      // Keep the pick transient, then damp the string under the hand.
      return ToneColor{Biquad(makeHighShelf(corner(1100+hz),-6,.68,rate).value()),
                       Biquad(makePeaking(corner(680),2,.8,rate).value()),0,1,std::exp(-(14-4*touch)/rate.value())};
    // The low winds use higher recordings played back more slowly. Keep
    // the broad bore and bell resonances in the same band across roots.
    case Voice::AltoFlute:
      return ToneColor{Biquad(makeHighShelf(corner(910),-11+6*touch,.68,rate).value()),
                       Biquad(makePeaking(corner(335),3.1,.76,rate).value()),
                       .017-.011*touch,.92,1};
    case Voice::EnglishHorn:
      return ToneColor{Biquad(makeHighShelf(corner(2080),-9+5*touch,.72,rate).value()),
                       Biquad(makePeaking(corner(810),4.5,1.13,rate).value()),
                       .014-.009*touch,.72,1};
    case Voice::BassClarinet:
      return ToneColor{Biquad(makeLowShelf(corner(330),3-.9*touch,.67,rate).value()),
                       Biquad(makePeaking(corner(1480),1+4*touch,1.1,rate).value()),
                       .019-.013*touch,.81,1};
    case Voice::Contrabassoon:
      return ToneColor{Biquad(makeHighShelf(corner(1350),-5+6*touch,.74,rate).value()),
                       Biquad(makePeaking(corner(360),3.8,1.2,rate).value()),
                       .026-.017*touch,.74,1};
    default: return {};
  }
}

// Each player wanders around its original playback position by less
// than a third of a millisecond. This keeps pitch centered even across
// loop changes. Interpolate the motion between control points.
struct Intonation {
  double phase, speed, depth;
  double offset=0, step=0;

  double advance(int frame, double rate) {
    constexpr int block=64;
    if (frame%block==0) {
      const double t=(frame+block)/rate;
      const double wave=std::sin(phase+t*speed)+.16*std::sin(2*phase+t*(26+speed));
      const double target=rate*depth*ease(std::min(1.,t/.18))*wave;
      step=(target-offset)/block;
    }
    const double current=offset;
    offset+=step;
    return current;
  }
};

int playNote(mmathen::WavData& out, const Recording& r, int midi, double a4, double touch,
             int start, int length, double gain, bool arranged, int variation,
             double dampSeconds=0, Voice color=Voice::Sine, Intonation* motion=nullptr) {
  const double rate = out.rate.value();
  const double stride = sampleStride(r,midi,a4,rate);
  length = std::min(length, static_cast<int>(out.frames)-start);
  if (color==Voice::DampedHarp) length=std::min(length,static_cast<int>(rate*dampedHarpSeconds(touch)));
  if (length < 3) return 0;
  const auto shape = envelope(r.voice);
  const bool sustain = (arranged || r.synthesized) && shape.swell > 0;
  // Deterministic changes to the attack, level and brightness keep repeated
  // notes distinct without shifting their pitch or moving their beat.
  const double accent = takes[variation];
  const double frequency = tuner::frequency(midi,a4);
  auto tone=toneColor(color,frequency,touch,out.rate);
  int offset = 0;
  if (sustain) {
    const double lead = std::min(.09*rate,.22*length) * (1-.16*accent);
    offset = attackStart(r,static_cast<int>(lead*stride));
  }
  offset += takeOffset(r.rate(),variation,sustain);
  const int available = static_cast<int>((r.frames-offset)/stride);
  const double period = rate/frequency;
  // A short recording must still fit the overlap and the phase search.
  if (!sustain || available < 80 || available < 12*period) length = std::min(length,available);
  if (length < 3) return 0;
  // Short notes end before the cached player's own damper. Apply the
  // selected mute speed in real time, independent of transposition.
  const double tail = dampSeconds>0 ? dampSeconds : shape.release;
  const int release = std::min(length / 3, static_cast<int>(rate * (arranged ? tail : .16)));
  gain *= 1 + .042*accent;
  // A lighter touch softens the attack and damps upper partials. Air and bow
  // noise, hammer attacks and string decay come from the recordings themselves.
  const double cutoff = std::min(.45 * rate, (1400 + 11500 * touch * touch + frequency)*(1+.13*accent));
  const double smooth = 1 - std::exp(-2 * std::numbers::pi * cutoff / rate);
  const double rise = (sustain ? shape.attack : .0003) + .003 * (1-touch) + (tone ? tone->attack : 0.);
  const double attack = 1.0 / std::min(length / 3.0,rate * rise * (1-.24*accent));
  // Resample just once even for a long note at a large transposition.
  std::vector<double> body;
  std::array<Loop,2> loops{};
  if (length > available) {
    body.resize(available);
    for (int j = 0; j < available; ++j) body[j] = resample(r,offset+j*stride,stride);
    loops = {findLoop(body,period,false), findLoop(body,period,true)};
  }
  const Recording cached{r.voice,midi,0,static_cast<int>(body.size()),body.data()};
  int position = 0, path = variation % 2;
  // Let players on the same pitch swell at slightly different rates.
  const double speed = 1.9 + .08*(static_cast<int>(r.voice)%7) + .07*(midi%7) + .2*accent;
  double filtered = 0, pressure = 1, delta = 0;
  for (int j = 0; j < length; ++j) {
    const double shift=motion ? motion->advance(j,rate) : 0.;
    double v;
    if (body.empty()) {
      const double frame=motion ? std::clamp(j+shift,0.,double(available-1)) : j;
      v = resample(r,offset+frame*stride,stride);
    }
    else {
      const auto at=[&](int i) { return motion ? resample(cached,i+shift,1.) : body[i]; };
      const auto& loop = loops[path];
      v = at(position);
      if (position >= loop.end) {
        const int k = position - loop.end;
        const double t = ease(static_cast<double>(k)/loop.fade);
        // Correlated waveforms need less gain at the midpoint than noise.
        const double power = 1 - 2*t*(1-t)*(1-std::max(0.,loop.correlation));
        v = (v*(1-t) + at(loop.begin+k)*t) / std::sqrt(power);
        if (k+1 == loop.fade) { position = loop.begin+k; path ^= 1; }
      }
      ++position;
    }
    if (sustain && j%256 == 0) {
      const double seconds = (j+256)/rate;
      const double target = 1 + shape.swell * (.75*std::sin(seconds*speed) + .25*std::sin(seconds*1.37));
      delta = (target-pressure)/256;
    }
    pressure += delta;
    filtered += smooth * (v - filtered);
    double env = std::min(1.0, j * attack);
    if (j >= length - release) env *= ease(static_cast<double>(length - 1 - j) / release);
    out.samples[start+j] += gain * (tone ? tone->apply(filtered) : filtered) * env * pressure;
  }
  return length;
}

struct Calibration {
  Voice recording;
  int first;
  std::string_view pitches;
  double modelGain;
};
constexpr Calibration calibrations[] = {
#include "samples/voice_routes.inc"
};
static_assert(std::size(calibrations)==std::size(voicePairs));

struct Route {
  char source;
  double modelGain;
};

Route automaticRoute(Voice recording, int key) {
  for (const auto& c : calibrations) {
    if (c.recording==recording && key>=c.first &&
        static_cast<std::size_t>(key-c.first)<c.pitches.size())
      return {c.pitches[key-c.first],c.modelGain};
  }
  return {'r',1.};
}

// Resolve each key independently, including chord tones. The calibration is
// for the built-in players. Explicit sounds and edited players bypass it.
// Share the Auto lead decision with the arranger's held-note indicators.
bool needsRecording(double requested, double recording, double model) {
  return std::min(requested,recording)>model+.05;
}

int playAutomatic(mmathen::WavData& out, const VoicePair& pair, int midi, double a4,
                  double touch, int start, int length, double gain, int variation) {
  const auto* record=nearest(pair.recording,midi);
  if (!record || static_cast<std::uint64_t>(record->start+record->frames)>bank::frames) return 0;
  const auto recording = [&] {
    return playNote(out,*record,midi,a4,touch,start,length,gain,true,variation);
  };
  const auto [route,trim]=automaticRoute(pair.recording,midi);
  if (route=='r') return recording();
  // If the recording was ruled out by calibration, let the modeled
  // string ring longer instead of switching back to a mistuned sample.
  const bool decay=envelope(pair.model).swell==0;
  const bool extend=route=='m' && decay && length>out.rate.value();
  const auto body=modelRoot(pair.model,midi,{},extend);
  if (!body) return recording();
  const Recording model{pair.model,body->midi,0,static_cast<int>(body->samples.size()),body->samples.data()};
  bool leadModel=route=='M' || route=='m';
  if (route=='M' && decay) {
    // A non-looping model has a short natural decay. Use the recording
    // when the held note would otherwise run off the end of that buffer.
    const auto duration=[&](const Recording& r) {
      return double(r.frames)/r.rate() * (440./a4) * std::exp2((r.midi-midi)/12.);
    };
    const double modeledSeconds=duration(model);
    if (needsRecording(length/out.rate.value(),duration(*record),modeledSeconds)) {
      leadModel=false;
    }
  }
  if (route=='m')
    return playNote(out,model,midi,a4,touch,start,length,gain*trim,true,variation);

  // Blend only compatible attacks. Work on separate notes so the gain
  // estimate never includes a previous key or another note in the chord.
  const auto layer=[&](const Recording& r, double level) {
    mmathen::WavData note;
    note.rate=out.rate;
    note.frames=length;
    note.samples.resize(length);
    note.samples.resize(playNote(note,r,midi,a4,touch,0,length,gain*level,true,variation));
    return std::move(note.samples);
  };
  auto lead=layer(leadModel ? model : *record,leadModel ? trim : 1.);
  auto support=layer(leadModel ? *record : model,leadModel ? 1. : trim);
  const auto count=std::min(lead.size(),support.size());
  double primary=0, secondary=0, dot=0;
  for (std::size_t i=0;i<count;++i) {
    primary+=lead[i]*lead[i];
    secondary+=support[i]*support[i];
    dot+=lead[i]*support[i];
  }
  if (lead.empty() || (primary<1e-12 && secondary>primary)) {
    lead.swap(support);
    std::swap(primary,secondary);
  }
  if (support.size()>lead.size()) {
    const auto fade=std::min(count,static_cast<std::size_t>(out.rate.value()*.015));
    for (std::size_t i=0;i<fade;++i)
      support[count-1-i]*=ease(double(i)/fade);
  }
  // Keep support at least 12 dB down, without amplifying a weak attack.
  // Compensate for correlation so doubling doesn't raise the track level.
  double ratio=0, scale=1;
  if (primary>1e-12 && secondary>1e-12 && dot>-.65*std::sqrt(primary*secondary)) {
    ratio=.25*std::min(1.,std::sqrt(primary/secondary));
    scale=std::sqrt(primary/(primary+2*ratio*dot+ratio*ratio*secondary));
  }
  for (std::size_t i=0;i<lead.size();++i)
    out.samples[start+i]+=scale*(lead[i]+(i<count ? ratio*support[i] : 0.));
  return static_cast<int>(lead.size());
}

// Keep the requested pitch in the foreground. Double it at the octave
// when the second player's register allows, with a small entrance offset.
struct SectionParts {
  Voice lead, second;
  int octave;
};

SectionParts stringParts(int midi) {
  if (midi < 43) return {Voice::DoubleBass, Voice::Cello, 1};
  if (midi < 55) return {Voice::Cello, Voice::DoubleBass, -1};
  if (midi < 67) return {Voice::Viola, Voice::Violins, 0};
  return {Voice::Violins, Voice::Viola, -1};
}

SectionParts woodwindParts(int midi) {
  if (midi < 50) return {Voice::Bassoon, Voice::Clarinet, 1};
  if (midi < 60) return {Voice::Clarinet, Voice::Bassoon, -1};
  if (midi < 72) return {Voice::Oboe, Voice::Clarinet, 0};
  if (midi < 84) return {Voice::Flute, Voice::Oboe, -1};
  return {Voice::Piccolo, Voice::Flute, -1};
}

SectionParts brassParts(int midi) {
  if (midi < 43) return {Voice::Tuba, Voice::Trombone, 1};
  if (midi < 55) return {Voice::Trombone, Voice::Tuba, -1};
  if (midi < 67) return {Voice::Horn, Voice::Trombone, 0};
  return {Voice::Trumpet, Voice::Horn, -1};
}

// The register is where this instrument plays the written note at full
// strength. At either edge of the keyboard one player always carries it.
struct Seat {
  Voice voice;
  int low, high;
  double soft, firm, delayMs;
};

std::span<const Seat> ensemble(Voice voice) {
  static constexpr Seat chamber[] = {
    {Voice::Cello, 21, 58, .90, .76, 5}, {Voice::Viola, 48, 72, .76, .59, 12},
    {Voice::Violin, 55, 108, .64, .94, 0}};
  static constexpr Seat pizzicato[] = {
    {Voice::PizzBass, 21, 47, .78, .91, 8}, {Voice::PizzCello, 36, 65, .94, .72, 0},
    {Voice::PizzViolin, 55, 108, .56, .88, 4}};
  static constexpr Seat reeds[] = {
    {Voice::Bassoon, 21, 69, .91, .75, 10}, {Voice::Oboe, 58, 108, .60, .95, 0}};
  static constexpr Seat brass[] = {
    {Voice::Tuba, 21, 48, .81, .92, 11}, {Voice::Trombone, 36, 64, .53, 1., 0},
    {Voice::Horn, 43, 108, .97, .72, 6}};
  static constexpr Seat trio[] = {
    {Voice::Mandola, 21, 69, .97, .74, 10}, {Voice::Mandolin, 55, 108, .82, .95, 0},
    {Voice::MandolinA50, 55, 108, .65, .84, 5}};
  static constexpr Seat mallets[] = {
    {Voice::Marimba, 21, 80, 1., .78, 0}, {Voice::Xylophone, 67, 108, .29, .90, 4},
    {Voice::Glockenspiel, 79, 108, .28, .54, 7}};
  static constexpr Seat lowStrings[] = {
    {Voice::DoubleBass, 21, 50, .67, .95, 8}, {Voice::Cello, 36, 108, .98, .82, 0}};
  static constexpr Seat hornWinds[] = {
    {Voice::Bassoon, 21, 60, .75, .61, 6}, {Voice::Horn, 39, 72, .49, 1., 12},
    {Voice::Clarinet, 50, 108, .96, .67, 0}};
  // Let the pluck define the attack, then leave the sustain to the flute.
  static constexpr Seat fluteHarp[] = {
    {Voice::Harp, 21, 89, .62, .95, 0}, {Voice::Flute, 60, 108, .96, .84, 9}};
  // Above the violins through G4, then join them in unison at C5.
  static constexpr Seat fluteViolins[] = {
    {Voice::Violins, 21, 86, 1., .79, 0}, {Voice::Flute, 72, 108, .54, .95, 7}};
  switch (voice) {
    case Voice::ChamberStrings: return chamber;
    case Voice::PizzStrings: return pizzicato;
    case Voice::DoubleReeds: return reeds;
    case Voice::LowBrass: return brass;
    case Voice::MandolinTrio: return trio;
    case Voice::Mallets: return mallets;
    case Voice::LowStrings: return lowStrings;
    case Voice::HornWinds: return hornWinds;
    case Voice::FluteHarp: return fluteHarp;
    case Voice::FluteViolins: return fluteViolins;
    default: return {};
  }
}

// Fade from unison into a quieter octave double over five semitones.
// Once the octave is out of register too, let that player drop out.
template <class Play>
bool playEnsemble(std::span<const Seat> seats, int midi, double touch, double seconds,
                  const Play& play) {
  const auto balance = [&](const Seat& seat) {
    const int gap = std::clamp(midi,seat.low,seat.high) - midi;
    const double distance = std::abs(gap);
    const double blend = ease(std::min(1.,distance/5.));
    const double fade = ease(std::clamp((17.-distance)/5.,0.,1.));
    const double weight = std::lerp(seat.soft,seat.firm,touch);
    struct Balance { double unison, support; int pitch; };
    return Balance{weight*(1-blend),weight*.45*blend*fade,midi+(gap>0 ? 12 : -12)};
  };
  double power = 0;
  for (const auto& seat : seats) {
    const auto b = balance(seat);
    power += b.unison*b.unison + b.support*b.support;
  }
  // Keep overall power similar as seats enter, and tighten the timing
  // on short articulations so supporting players finish with the lead.
  const double scale = .90/std::sqrt(power);
  for (const auto& seat : seats) {
    const auto b = balance(seat);
    const double delay = .001*seat.delayMs*std::min(1.,seconds/.100);
    if (!play(seat.voice,midi,scale*b.unison,delay) ||
        !play(seat.voice,b.pitch,scale*b.support,delay)) return false;
  }
  return true;
}

struct Unison {
  Voice source;
  int parts;
  double soft, firm, spacingMs, depthMs;
};

// Transpose neighboring recordings to the same written pitch. The nearest
// one leads. Thin the supporting parts where they would need a large
// transposition, especially across the gap in the upper horn register.
int playUnison(mmathen::WavData& out, Unison group, int midi, double a4, double touch,
               int start, int length, double gain, int variation) {
  const auto* lead=nearest(group.source,midi);
  const auto* second=nearest(group.source,midi,lead);
  const auto* third=nearest(group.source,midi,lead,second);
  if (!lead || !second || !third) return 0;
  if (variation%2 && std::abs(third->midi-midi)<=5) std::swap(second,third);
  const Recording* roots[]={lead,second,third};
  double weight[]={1.,0.,0.};
  double power=1;
  for (int i=1;i<group.parts;++i) {
    const double distance=std::abs(roots[i]->midi-midi);
    const double blend=ease(std::clamp((distance-3.)/9.,0.,1.));
    weight[i]=std::lerp(group.soft,group.firm,touch)*(1-.57*blend)*(i==1 ? 1. : .8);
    power+=weight[i]*weight[i];
  }
  const double scale=.91*gain/std::sqrt(power);
  const double rate=out.rate.value();
  const double spacing=.001*group.spacingMs*std::min(rate,length/.10)*(1-.35*touch);
  int rendered=0;
  for (int i=0;i<group.parts;++i) {
    const auto& r=*roots[i];
    if (static_cast<std::uint64_t>(r.start+r.frames)>bank::frames) return 0;
    const int take=i==0 ? variation : 1+(variation+3*i+midi)%8;
    const int delay=static_cast<int>(std::lround(spacing*i*(1+.15*takes[take])));
    Intonation motion{.67*midi+2.37*i+.93*variation, 4.2+1.18*i+.34*takes[take],
                      .001*group.depthMs*(.7+.3*touch)};
    const int count=playNote(out,r,midi,a4,touch,start+delay,length-delay,scale*weight[i],
                             true,take,0,Voice::Sine,&motion);
    if (count) rendered=std::max(rendered,delay+count);
  }
  return rendered;
}

mmathen::WavData render(const std::vector<int>& notes, double a4, int sampleRate,
                       const Performance& p, bool arpeggiate, bool strum, int requested, int variation) {
  if (notes.empty() || notes.size() > (arpeggiate ? 8u : 6u) || !std::isfinite(a4) || a4 < 430 || a4 > 450 ||
      sampleRate < 8000 || sampleRate > 384000 || !std::isfinite(p.touch) ||
      p.touch < 0 || p.touch > 1 || p.stepMs < 150 || p.stepMs > 900 || (arpeggiate && strum) ||
      requested > 10*sampleRate+sampleRate/10 || variation < 0 || variation > 8) return {};
  const bool arranged = requested > 0;
  const auto seats = ensemble(p.voice);
  const auto* pair=p.automatic ? voicePair(p.voice) : nullptr;
  if (p.automatic && (!pair || p.voice!=pair->recording || !p.player.empty())) return {};
  if (p.voice == Voice::Sine && !arranged)
    return referenceTones(notes, a4, sampleRate, arpeggiate, p.stepMs);

  if (p.voice == Voice::Orchestra) {
    for (float level : p.sections)
      if (!std::isfinite(level) || level < 0 || level > 1) return {};
  }
  const bool drums=unpitched(p.voice);
  for (int midi : notes)
    if (midi < 21 || midi > 108 || (!drums && tuner::frequency(midi, a4) >= sampleRate / 2.0)) return {};

  const auto frames = [=](double seconds) { return static_cast<int>(std::lround(sampleRate * seconds)); };
  const int interval = arpeggiate ? frames(p.stepMs / 1000.0) : strum ? frames(.024) : 0;
  const int duration = arranged ? requested :
      arpeggiate ? frames(.8) + interval * (static_cast<int>(notes.size()) - 1) : 2*sampleRate;
  const double gain = (.26 + .45 * p.touch) / std::sqrt(arpeggiate ? 1.0 : static_cast<double>(notes.size()));
  mmathen::WavData out;
  out.rate = mmathen::SampleRateHz{static_cast<double>(sampleRate)};
  out.channels = 1;
  out.bitsPerSample = 32;
  out.isFloat = true;
  out.frames = static_cast<std::size_t>(duration);
  out.samples.resize(out.frames);
  if (p.voice == Voice::Sine) {
    // Preserve the original 0.3 amplitude at the score's default 75% touch.
    // Reference previews already returned above, with a fixed level.
    const double level = .3 * ((.26 + .45*p.touch) / (.26 + .45*.75));
    const int attack = std::min(duration/3,frames(.015)), release = std::min(duration/3,frames(.2));
    for (int midi : notes) {
      const double omega = 2*std::numbers::pi*tuner::frequency(midi,a4);
      for (int j = 0; j < duration; ++j) {
        const double envelope = std::min({1., double(j)/attack, double(duration-1-j)/release});
        out.samples[j] += level*envelope*std::sin(omega*(double(j)/sampleRate))/notes.size();
      }
    }
    return out;
  }
  int start = 0, rendered = 0;
  for (int midi : notes) {
    // Let the last note use the full release, even at the fastest spacing.
    const bool last = start + frames(.8) == duration;
    const int length = arpeggiate && !last ? interval + frames(.42) : duration - start;
    const auto part = [&](Voice voice, int pitch, double level, double delay) {
      if (level == 0) return true;
      if (pair) {
        const int count=playAutomatic(out,*pair,pitch,a4,p.touch,start,length,gain,variation);
        if (count) rendered=std::max(rendered,start+count);
        return count>0;
      }
      if (modeled(voice)) {
        auto body=modelRoot(voice,pitch,p.player);
        if (!body) return false;
        Recording source{voice,body->midi,0,static_cast<int>(body->samples.size()),body->samples.data()};
        // A transposed pluck or strike can run out of samples before the
        // written release. Render the same player for longer, never loop it.
        if (arranged && !drums && envelope(voice).swell==0 &&
            length*sampleStride(source,pitch,a4,sampleRate)>source.frames-takeOffset(source.rate(),variation,false)) {
          body=modelRoot(voice,pitch,p.player,true);
          if (!body) return false;
          source={voice,body->midi,0,static_cast<int>(body->samples.size()),body->samples.data()};
          // Mallet voices may stop before the shared render buffer ends.
          // Release at the end of the sound instead of fading silent padding.
          while (source.frames>1 && !source.synthesized[source.frames-1]) --source.frames;
        }
        const int count=playNote(out,source,drums ? body->midi : pitch,drums ? 440. : a4,
                                 p.touch,start,length,gain,arranged,variation,body->dampSeconds);
        if (count) rendered=std::max(rendered,start+count);
        return count>0;
      }
      const auto* r = nearest(voice, pitch);
      if (!r || static_cast<std::uint64_t>(r->start + r->frames) > bank::frames) return false;
      const int offset = frames(delay);
      const bool sustainPreview=!seats.empty() || p.voice==Voice::MutedStrings || p.voice==Voice::MutedTrumpet;
      const int count = playNote(out,*r,pitch,a4,p.touch,start+offset,length-offset,
                                 gain*level,arranged || sustainPreview,variation,0,p.voice);
      if (count) rendered = std::max(rendered,start+offset+count);
      return true;
    };
    const auto section = [&](SectionParts pair, double level, double delay) {
      return part(pair.lead, midi, level * .82, delay) &&
             part(pair.second, midi + 12 * pair.octave, level * .48, delay + .009);
    };
    const auto unison = [&](Unison group) {
      const int count=playUnison(out,group,midi,a4,p.touch,start,length,gain,variation);
      if (count) rendered=std::max(rendered,start+count);
      return count>0;
    };
    // Move the recording lookup up by the interval between instruments,
    // then resample to the original concert pitch. Give each note a little
    // air movement after the attack and a release suited to the larger bore.
    const auto wind = [&](Voice source, int intervalUp, double tail, double depthMs) {
      const auto* r=nearest(source,midi+intervalUp);
      if (!r || static_cast<std::uint64_t>(r->start+r->frames)>bank::frames) return false;
      Intonation breath{.71*midi+.92*variation,4.7+1.3*p.touch+.52*takes[variation],
                        .001*depthMs*(.65+.35*p.touch)};
      const int count=playNote(out,*r,midi,a4,p.touch,start,length,gain,true,variation,tail,p.voice,&breath);
      if (count) rendered=std::max(rendered,start+count);
      return count>0;
    };
    bool ready = false;
    switch (p.voice) {
      case Voice::AltoFlute: ready=wind(Voice::Flute,5,.110,.20); break;
      case Voice::EnglishHorn: ready=wind(Voice::Oboe,7,.095,.15); break;
      case Voice::BassClarinet: ready=wind(Voice::Clarinet,12,.125,.11); break;
      case Voice::Contrabassoon: ready=wind(Voice::Bassoon,12,.145,.14); break;
      case Voice::ViolinDuo: ready=unison({Voice::Violin,2,.79,.65,10,.22}); break;
      case Voice::CelloChoir: ready=unison({Voice::Cello,3,.57,.76,7,.20}); break;
      case Voice::FluteDuo: ready=unison({Voice::Flute,2,.55,.79,8,.16}); break;
      case Voice::HornChoir: ready=unison({Voice::Horn,3,.46,.80,6,.13}); break;
      case Voice::FeltPiano: ready = part(Voice::Piano,midi,1,0); break;
      case Voice::MutedTrumpet: ready = part(Voice::Trumpet,midi,1,0); break;
      case Voice::DampedHarp: ready = part(Voice::Harp,midi,1,0); break;
      case Voice::MutedStrings:
      case Voice::Strings: ready = section(stringParts(midi),1,0); break;
      case Voice::Woodwinds: ready = section(woodwindParts(midi),1,0); break;
      case Voice::Brass: ready = section(brassParts(midi),1,0); break;
      case Voice::Orchestra: {
        const Voice percussion = midi < 54 ? Voice::Timpani :
                                 midi < 76 ? Voice::Marimba : Voice::Glockenspiel;
        ready = section(stringParts(midi), p.sections[0] * .78, .003) &&
                section(woodwindParts(midi), p.sections[1] * .78, .012) &&
                section(brassParts(midi), p.sections[2] * .78, .006) &&
                part(percussion, midi, p.sections[3] * .78, 0);
        break;
      }
      default:
        ready = seats.empty() ? part(p.voice,midi,1,0) :
            playEnsemble(seats,midi,p.touch,double(length)/sampleRate,part);
        break;
    }
    if (!ready) return {};
    start += interval;
  }
  if (arranged) {
    out.frames = static_cast<std::size_t>(rendered);
    out.samples.resize(out.frames);
  }
  double peak = 0;
  for (double v : out.samples) peak = std::max(peak, std::abs(v));
  if (peak == 0) return {};
  if (peak > .62)
    for (double& v : out.samples) v *= .62 / peak;
  // High plucks and large upward transpositions can end well before the
  // two-second limit. Resume the user's recording after the actual release.
  while (!arranged && out.frames > 1 && out.samples[out.frames-2] == 0 && out.samples[out.frames-1] == 0)
    --out.frames;
  out.samples.resize(out.frames);
  return out;
}
}  // namespace

double voiceDurationLimit(Voice voice, int key, float touch, bool automatic, int variation, double requested) {
  if (key<21 || key>108 || !std::isfinite(touch) || touch<0 || touch>1 ||
      variation<0 || variation>=int(std::size(takes)) || !std::isfinite(requested) || requested<=0) return 0.;
  const double limit=std::clamp(requested,10.,10.1);
  const auto recorded = [&](Voice source, int pitch, int take) {
    if (envelope(source).swell>0) return limit;
    const auto* r=nearest(source,pitch);
    if (!r) return limit;
    const int available=r->frames-takeOffset(r->rate(),take,false);
    return std::min(limit,available/sampleStride(*r,pitch,440.,1.));
  };
  const auto player = [&](Voice model, bool longDecay) {
    if (envelope(model).swell>0) return limit;
    const double skipped=takeOffset(48000,variation,false)/48000.;
    const double seconds=modelDurationLimit(model,key,longDecay,skipped);
    return std::min(limit,unpitched(model) ? seconds-skipped : seconds);
  };
  if (automatic) {
    const auto* pair=voicePair(voice);
    if (!pair || voice!=pair->recording) return 0.;
    const char route=automaticRoute(voice,key).source;
    if (route=='m') return player(pair->model,requested>1.);
    // Route selection uses the original lengths. Only the selected
    // attack skips frames for humanization.
    if (route=='M' && !needsRecording(requested,recorded(voice,key,0),
                                      modelDurationLimit(pair->model,key,false)))
      return player(pair->model,false);
    return recorded(voice,key,variation);
  }
  if (modeled(voice)) return player(voice,true);
  if (voice==Voice::DampedHarp)
    return std::min(dampedHarpSeconds(touch),recorded(Voice::Harp,key,variation));
  if (voice==Voice::FeltPiano) return recorded(Voice::Piano,key,variation);
  const auto seats=ensemble(voice);
  if (seats.empty()) return recorded(voice,key,variation);
  // Use the same active players, octave doubles and entrance delays as playback.
  double latest=0;
  playEnsemble(seats,key,touch,10.,[&](Voice source, int pitch, double level, double delay) {
    if (level>0) latest=std::max(latest,delay+recorded(source,pitch,variation));
    return true;
  });
  return std::min(limit,latest);
}

mmathen::WavData instrumentTones(const std::vector<int>& notes, double a4, int sampleRate,
                                const Performance& p, bool arpeggiate, bool strum) {
  return render(notes,a4,sampleRate,p,arpeggiate,strum,0,0);
}

mmathen::WavData performanceNote(const std::vector<int>& notes, double a4, int rate,
                                const Performance& p, int frames, int variation, int tailFrames) {
  if (rate<8000 || rate>384000 || frames<3 || frames>10*rate || tailFrames<0 || tailFrames>rate/10) return {};
  return render(notes,a4,rate,p,false,false,frames+tailFrames,variation);
}
}  // namespace app::music

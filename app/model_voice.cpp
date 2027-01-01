#include "model_voice.h"
#include "player_audition.h"

#include <list>
#include <mutex>

namespace app::music {
namespace {
using I = mmathen::PlayerInstrument;

// Keep model pitches within a playable register. A small group of neighboring
// keys shares one generated attack. Drum keys select different kit pieces.
struct Register { I instrument; int low, high; };
constexpr Register registers[] = {
  {I::Violin,60,84}, {I::Viola,48,72}, {I::Cello,36,66}, {I::DoubleBassArco,30,48},
  {I::ClassicalGuitar,48,72}, {I::DoubleBassPizz,42,48}, {I::Harp,36,84},
  {I::Harpsichord,42,78}, {I::ElectricGuitar,42,72}, {I::Piano,30,90},
  {I::Glockenspiel,72,96}, {I::Celesta,60,84}, {I::TubularBells,48,84},
  {I::Handbells,48,84}, {I::SnareDrum,0,0}, {I::DrumKit,0,0}, {I::SleighBells,0,0},
  {I::Flute,66,90}, {I::Clarinet,54,78}, {I::AltoSaxophone,54,72},
  {I::Trumpet,60,78}, {I::Trombone,48,66}
};
constexpr int first = static_cast<int>(Voice::ModelViolin);
static_assert(std::size(registers) == mmathen::kPlayerInstrumentCount);
static_assert(std::size(registers) == static_cast<int>(Voice::ModelTrombone) - first + 1);

bool synthesize(const mmathen::PlayerRig& rig, int midi, std::vector<double>& output, bool longDecay) {
  namespace synth = app::audition::detail;
  constexpr double rate = app::audition::kRate;
  const double seconds = longDecay ? 3. : 1.5;
  const std::vector<mmathen::PartNote> note{{0.,seconds,midi,80.}};
  output.assign(static_cast<std::size_t>(seconds*rate), 0.);
  using F = mmathen::PlayerFamily;
  switch (rig.family()) {
    case F::Bowed: case F::Cello:
      return synth::renderBowed(rig,note,output,nullptr,nullptr);
    case F::Plucked:
      if (rig.instrument==I::ClassicalGuitar)
        return synth::renderGuitar(rig,note,output,seconds,nullptr,nullptr);
      if (rig.instrument==I::DoubleBassPizz)
        return synth::renderBassPizz(rig,note,output,nullptr,nullptr);
      return synth::renderPlucked(rig,note,output,nullptr,nullptr);
    case F::Struck:
      if (rig.instrument==I::Piano) {
        // Player Builder's piano demo adds left-hand chords. Each score
        // attack must excite just one key, even when building a chord.
        const auto notes=mmathen::performPiano(synth::expressed(note,rig),rig.struck);
        if (notes.empty()) return false;
        const auto speed=mmathen::pianoSpeedFor(rig.struck,notes.front().velocity);
        auto key=mmathen::PianoNoteVoice::create(midi,speed,mmathen::SampleRateHz{rate},1.0,0.);
        return key.ok() && std::move(key).value().renderAdd(output.data(),output.size()).ok();
      }
      return synth::renderStruck(rig,note,output,nullptr,nullptr);
    case F::Kit:
      return synth::renderKit(rig,note,output,nullptr,nullptr);
    case F::Shaken:
      return synth::renderSleighNote(rig,note.front(),output);
    case F::Wind:
      return synth::renderWind(rig,note,false,output);
  }
  return false;
}

bool normalize(ModelRoot& body, double reference) {
  auto& samples=body.samples;
  auto& peak=body.peak;
  for (const auto v : samples) {
    if (!std::isfinite(v)) return false;
    peak=std::max(peak,std::abs(v));
  }
  if (peak < 1e-16) return false;
  // Align breath lead-ins with the beat while retaining the articulation.
  auto start=std::find_if(samples.begin(),samples.end(),[=](double x){ return std::abs(x)>.005*peak; });
  if (start-samples.begin()>120) samples.erase(samples.begin(),start-120);
  if (samples.size()<2400) return false;
  // Use the same gain as the built-in player for this register, so that
  // a lighter mallet or pluck also sounds quieter. Limit extreme boosts.
  const double scale=reference>0 ? std::max(reference,peak*.5) : peak;
  for (auto& x : samples) x=.75*(x/scale);
  return true;
}
} // namespace

Voice playerVoice(mmathen::PlayerInstrument instrument) {
  for (std::size_t i=0;i<std::size(registers);++i)
    if (registers[i].instrument==instrument) return static_cast<Voice>(first+static_cast<int>(i));
  return Voice::Sine;
}

mmathen::PlayerInstrument playerInstrument(Voice model) {
  return modeled(model) ? registers[static_cast<int>(model)-first].instrument
                        : static_cast<I>(-1);
}

bool samePlayer(Voice model, const PlayerSettings& a, const PlayerSettings& b) {
  if (!modeled(model)) return false;
  const auto instrument=playerInstrument(model);
  return a==b || mmathen::clampValues(instrument,a)==mmathen::clampValues(instrument,b);
}

bool validPlayer(Voice voice, const PlayerSettings& player) {
  if (player.empty()) return true;
  if (!modeled(voice)) return false;
  const auto fields=mmathen::playerFields(registers[static_cast<int>(voice)-first].instrument);
  if (player.size()>fields.size()) return false;
  for (const auto& [key,x] : player) {
    if (!std::isfinite(x)) return false;
    const auto f=std::find_if(fields.begin(),fields.end(),[&](const auto& a){return key==a.key;});
    if (f==fields.end() || (x!=f->defaultValue && mmathen::clampFieldValue(*f,x)!=x)) return false;
  }
  return true;
}

static int modelKey(Voice voice, int midi) {
  const auto reg=registers[static_cast<int>(voice)-first];
  int root=std::clamp((midi+3)/6*6,reg.low,reg.high);
  // Avoid using the sharp resonance of the modeled guitar at F#3 as a tuning reference.
  if (voice==Voice::ModelGuitar && root==54) root=midi<54 ? 48 : 60;
  if (voice==Voice::ModelKit) root=app::audition::percussion::kitKey(midi);
  if (voice==Voice::ModelSnare || voice==Voice::ModelSleigh) root=60;
  return root;
}

double modelDurationLimit(Voice voice, int midi, bool longDecay, double skipped) {
  // Match the individual strike buffers in renderKit and renderStruck.
  // Kit pieces are selected by key, never pitch-shifted.
  if (voice==Voice::ModelSnare) return .6;
  if (voice==Voice::ModelKit) {
    switch (modelKey(voice,midi)) {
      case 36: return .8;
      case 38: return .6;
      case 42: return .12;
      case 46: return .65;
      case 49: return 1.5;
      default: return 1.;
    }
  }
  if (unpitched(voice)) return 1.5;
  if (voice<Voice::ModelGuitar || voice>Voice::ModelHandbells) return 10.;
  const double seconds=!longDecay ? 1.5 : voice==Voice::ModelCelesta ? 1.6 :
      voice==Voice::ModelGlockenspiel ? 1.8 : voice==Voice::ModelChimes ? 2.5 : 3.;
  return (seconds-skipped) * std::exp2((modelKey(voice,midi)-midi)/12.);
}

std::shared_ptr<const ModelRoot> modelRoot(Voice voice, int midi, const PlayerSettings& player, bool longDecay) {
  if (!modeled(voice) || !validPlayer(voice,player)) return {};
  const auto reg=registers[static_cast<int>(voice)-first];
  const int root=modelKey(voice,midi);

  // Share immutable renders across preview, mix and export workers. No audio
  // callback enters this cache. Only lookup and publication take the lock.
  struct Entry {
    Voice voice;
    PlayerSettings settings;
    bool longDecay;
    std::shared_ptr<const ModelRoot> body;
  };
  static std::mutex mutex;
  static std::list<Entry> recent;
  {
    std::lock_guard lock(mutex);
    for (auto it=recent.begin();it!=recent.end();++it) {
      if (it->voice==voice && it->body->midi==root && it->longDecay==longDecay && it->settings==player) {
        recent.splice(recent.begin(),recent,it);
        return recent.front().body;
      }
    }
  }
  double reference=0;
  if (!player.empty()) {
    const auto standard=modelRoot(voice,midi,{},longDecay);
    if (!standard || player==mmathen::defaultValues(reg.instrument)) return standard;
    reference=standard->peak;
  }
  const auto rig=mmathen::makePlayer(reg.instrument,player);
  auto result=std::make_shared<ModelRoot>();
  result->midi=root;
  if (rig.family()==mmathen::PlayerFamily::Plucked) {
    result->dampSeconds=rig.plucked.fingerDampSec>0 ? rig.plucked.fingerDampSec :
      mmathen::defaultValues(reg.instrument).at("fingerDampSec");
  }
  if (!synthesize(rig,root,result->samples,longDecay) || !normalize(*result,reference)) return {};
  std::lock_guard lock(mutex);
  recent.push_front({voice,player,longDecay,result});
  // Retain at most 96 seconds of roots even when caching extended decays.
  static int used=0;
  used+=longDecay ? 2 : 1;
  while (used>64) {
    used-=recent.back().longDecay ? 2 : 1;
    recent.pop_back();
  }
  return result;
}
} // namespace app::music

#pragma once

#include "music_explorer.h"
#include <map>

namespace mmathen { enum class PlayerInstrument; }

namespace app::music {
enum class Voice {
  Sine, Piano,
  Orchestra, Strings, Woodwinds, Brass,
  Violin, Violins, Viola, Cello, DoubleBass, PizzViolin, PizzCello, PizzBass,
  Piccolo, Flute, Oboe, Clarinet, Bassoon,
  Trumpet, Horn, Trombone, Tuba,
  Timpani, Glockenspiel, Xylophone, Marimba, Chimes,
  Harp, Mandolin, MandolinA50, Mandola, Steel, Nylon, Bass, Ukulele,
  ModelViolin, ModelViola, ModelCello, ModelBass, ModelGuitar, ModelPizzBass,
  ModelHarp, ModelHarpsichord, ModelElectricGuitar, ModelPiano, ModelGlockenspiel,
  ModelCelesta, ModelChimes, ModelHandbells, ModelSnare, ModelKit, ModelSleigh,
  ModelFlute, ModelClarinet, ModelAltoSax, ModelTrumpet, ModelTrombone,
  ChamberStrings, PizzStrings, DoubleReeds, LowBrass, MandolinTrio, Mallets,
  LowStrings, HornWinds, FluteHarp, FluteViolins,
  FeltPiano, MutedStrings, MutedTrumpet, DampedHarp,
  ViolinDuo, CelloChoir, FluteDuo, HornChoir,
  AltoFlute, EnglishHorn, BassClarinet, Contrabassoon
};
struct VoiceInfo { Voice voice; const char* name; };
inline constexpr VoiceInfo voices[] = {
  {Voice::Sine, "Pure tone"}, {Voice::Piano, "Grand piano"},
  {Voice::Orchestra, "Full orchestra"}, {Voice::Strings, "String ensemble"},
  {Voice::Woodwinds, "Woodwind ensemble"}, {Voice::Brass, "Brass ensemble"},
  {Voice::Violin, "Solo violin"}, {Voice::Violins, "Violin section"},
  {Voice::Viola, "Viola section"}, {Voice::Cello, "Cello section"},
  {Voice::DoubleBass, "Double bass"}, {Voice::PizzViolin, "Pizzicato violins"},
  {Voice::PizzCello, "Pizzicato cellos"}, {Voice::PizzBass, "Pizzicato bass"},
  {Voice::Piccolo, "Piccolo"}, {Voice::Flute, "Flute"}, {Voice::Oboe, "Oboe"},
  {Voice::Clarinet, "Clarinet"}, {Voice::Bassoon, "Bassoon"},
  {Voice::Trumpet, "Trumpet"}, {Voice::Horn, "French horn"},
  {Voice::Trombone, "Tenor trombone"}, {Voice::Tuba, "Tuba"},
  {Voice::Timpani, "Timpani"}, {Voice::Glockenspiel, "Glockenspiel"},
  {Voice::Xylophone, "Xylophone"}, {Voice::Marimba, "Marimba"}, {Voice::Chimes, "Tubular bells"},
  {Voice::Harp, "Concert harp"}, {Voice::Mandolin, "Mandolin"}, {Voice::MandolinA50, "Mandolin A-50"},
  {Voice::Mandola, "Mandola"}, {Voice::Steel, "Steel guitar"}, {Voice::Nylon, "Nylon guitar"},
  {Voice::Bass, "Electric bass"}, {Voice::Ukulele, "Tenor ukulele"},
  {Voice::ModelViolin, "Model violin"}, {Voice::ModelViola, "Model viola"},
  {Voice::ModelCello, "Model cello"}, {Voice::ModelBass, "Model double bass"},
  {Voice::ModelGuitar, "Model nylon guitar"}, {Voice::ModelPizzBass, "Model pizzicato bass"},
  {Voice::ModelHarp, "Model harp"}, {Voice::ModelHarpsichord, "Model harpsichord"},
  {Voice::ModelElectricGuitar, "Model electric guitar"}, {Voice::ModelPiano, "Model piano"},
  {Voice::ModelGlockenspiel, "Model glockenspiel"}, {Voice::ModelCelesta, "Model celesta"},
  {Voice::ModelChimes, "Model tubular bells"}, {Voice::ModelHandbells, "Model handbells"},
  {Voice::ModelSnare, "Model snare drum"}, {Voice::ModelKit, "Model drum kit"},
  {Voice::ModelSleigh, "Model sleigh bells"}, {Voice::ModelFlute, "Model flute"},
  {Voice::ModelClarinet, "Model clarinet"}, {Voice::ModelAltoSax, "Model alto sax"},
  {Voice::ModelTrumpet, "Model trumpet"}, {Voice::ModelTrombone, "Model trombone"},
  {Voice::ChamberStrings, "Chamber strings"}, {Voice::PizzStrings, "Pizzicato strings"},
  {Voice::DoubleReeds, "Double reeds"}, {Voice::LowBrass, "Low brass"},
  {Voice::MandolinTrio, "Mandolin trio"}, {Voice::Mallets, "Mallet ensemble"},
  {Voice::LowStrings, "Low strings"}, {Voice::HornWinds, "Horn and winds"},
  {Voice::FluteHarp, "Flute and harp"}, {Voice::FluteViolins, "Flute and violins"},
  {Voice::FeltPiano, "Felt piano"}, {Voice::MutedStrings, "Muted strings"},
  {Voice::MutedTrumpet, "Muted trumpet"}, {Voice::DampedHarp, "Damped harp"},
  {Voice::ViolinDuo, "Violin duo"}, {Voice::CelloChoir, "Cello choir"},
  {Voice::FluteDuo, "Flute duo"}, {Voice::HornChoir, "Horn choir"},
  {Voice::AltoFlute, "Alto flute"}, {Voice::EnglishHorn, "English horn"},
  {Voice::BassClarinet, "Bass clarinet"}, {Voice::Contrabassoon, "Contrabassoon"}
};

inline constexpr Voice defaultVoice(int instrument) {
  switch (instrument) {
    case tuner::Piano: return Voice::Piano;
    case tuner::Guitar: return Voice::Steel;
    case tuner::Bass: return Voice::Bass;
    case tuner::Ukulele: return Voice::Ukulele;
    case tuner::Violin: return Voice::Violin;
    case tuner::Viola: return Voice::Viola;
    case tuner::Cello: return Voice::Cello;
    case tuner::Mandolin: return Voice::Mandolin;
    case tuner::Mandola: return Voice::Mandola;
    case tuner::DoubleBass: return Voice::DoubleBass;
    case tuner::Orchestra: return Voice::Orchestra;
    default: return Voice::Sine;
  }
}

inline constexpr const char* sectionNames[] = {"Strings", "Woodwinds", "Brass", "Percussion"};
// An empty map selects the built-in player. Scores snapshot edited controls
// by stable field key, independently of the user's saved player library.
using PlayerSettings = std::map<std::string,double>;
constexpr bool modeled(Voice v) { return v >= Voice::ModelViolin && v <= Voice::ModelTrombone; }
constexpr bool unpitched(Voice v) {
  return v==Voice::ModelKit || v==Voice::ModelSnare || v==Voice::ModelSleigh;
}
Voice playerVoice(mmathen::PlayerInstrument instrument);
mmathen::PlayerInstrument playerInstrument(Voice model);
bool validPlayer(Voice voice, const PlayerSettings& values);
bool samePlayer(Voice model, const PlayerSettings& a, const PlayerSettings& b);

// Stable recorded and modeled IDs remain available for older scores. Each
// pair occupies one entry in the arranger's instrument menu.
struct VoicePair {
  Voice recording, model;
  const char* name;
};
inline constexpr VoicePair voicePairs[] = {
  {Voice::Piano, Voice::ModelPiano, "Grand piano"},
  {Voice::Violin, Voice::ModelViolin, "Solo violin"},
  {Voice::Viola, Voice::ModelViola, "Viola"},
  {Voice::Cello, Voice::ModelCello, "Cello"},
  {Voice::DoubleBass, Voice::ModelBass, "Double bass"},
  {Voice::PizzBass, Voice::ModelPizzBass, "Pizzicato bass"},
  {Voice::Flute, Voice::ModelFlute, "Flute"},
  {Voice::Clarinet, Voice::ModelClarinet, "Clarinet"},
  {Voice::Trumpet, Voice::ModelTrumpet, "Trumpet"},
  {Voice::Trombone, Voice::ModelTrombone, "Tenor trombone"},
  {Voice::Glockenspiel, Voice::ModelGlockenspiel, "Glockenspiel"},
  {Voice::Chimes, Voice::ModelChimes, "Tubular bells"},
  {Voice::Harp, Voice::ModelHarp, "Concert harp"},
  {Voice::Nylon, Voice::ModelGuitar, "Nylon guitar"}
};
constexpr const VoicePair* voicePair(Voice voice) {
  for (const auto& p : voicePairs)
    if (p.recording==voice || p.model==voice) return &p;
  return nullptr;
}

constexpr double dampedHarpSeconds(double touch) { return .36+.16*touch; }
// Maximum arranged length in seconds at A4=440 for explicit and Auto sources.
// Querying the score must not synthesize a player or render any audio.
double voiceDurationLimit(Voice voice, int key, float touch, bool automatic=false,
                          int variation=0, double requested=10.);

struct Performance {
  Voice voice = Voice::Piano;
  float touch = .7f;
  int stepMs = 400;
  std::array<float,4> sections{.9f, .65f, .55f, .35f};
  PlayerSettings player{};
  bool automatic = false;  // use the calibrated pair for each pitch
};

// Render before taking the playback lock. The audio callback only consumes PCM.
mmathen::WavData instrumentTones(const std::vector<int>& notes, double a4, int sampleRate,
                                const Performance& performance, bool arpeggiate = false, bool strum = false);
// Render one arranged note or chord, up to ten seconds. A natural decay can
// end earlier. Variation zero is neutral, 1 through 8 are repeatable takes.
// Reserve up to 100 ms beyond the written hold for legato or a descending slide.
mmathen::WavData performanceNote(const std::vector<int>& notes, double a4, int rate,
                                const Performance& performance, int frames, int variation, int tailFrames=0);
}  // namespace app::music

#pragma once

#include "music_explorer.h"

namespace app::music {
enum class Voice {
  Sine, Piano,
  Orchestra, Strings, Woodwinds, Brass,
  Violin, Violins, Viola, Cello, DoubleBass, PizzViolin, PizzCello, PizzBass,
  Piccolo, Flute, Oboe, Clarinet, Bassoon,
  Trumpet, Horn, Trombone, Tuba,
  Timpani, Glockenspiel, Xylophone, Marimba, Chimes,
  Harp, Mandolin, MandolinA50, Mandola, Steel, Nylon, Bass, Ukulele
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
  {Voice::Bass, "Electric bass"}, {Voice::Ukulele, "Tenor ukulele"}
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
struct Performance {
  Voice voice = Voice::Piano;
  float touch = .7f;
  int stepMs = 400;
  std::array<float,4> sections{.9f, .65f, .55f, .35f};
};

// Render before taking the playback lock. The audio callback only consumes PCM.
mmathen::WavData instrumentTones(const std::vector<int>& notes, double a4, int sampleRate,
                                const Performance& performance, bool arpeggiate = false, bool strum = false);
// Render one arranged note or chord, up to ten seconds. A natural decay can
// end earlier. Variation zero is neutral, 1 through 8 are repeatable takes.
mmathen::WavData performanceNote(const std::vector<int>& notes, double a4, int rate,
                                const Performance& performance, int frames, int variation);
}  // namespace app::music

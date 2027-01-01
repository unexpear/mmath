#include <catch2/catch_test_macros.hpp>
#include "../app/instrument_voice.h"

#include <numeric>

namespace {
using namespace app::music;

double energy(const mmathen::WavData& w, int begin, int end) {
  const auto start = w.samples.begin() + begin;
  return std::inner_product(start, w.samples.begin()+end, start, 0.0) / (end-begin);
}

double component(const mmathen::WavData& w, double hz, int offset = 0) {
  const double phase = 2 * std::numbers::pi * hz / w.rate.value();
  double real = 0, imag = 0;
  for (int i = offset+2400; i < offset+21600; ++i) {
    real += w.samples[i] * std::cos(phase * i);
    imag += w.samples[i] * std::sin(phase * i);
  }
  return std::hypot(real,imag);
}

TEST_CASE("Instrument previews have distinct sounds and bounded output", "[desktop-tuner][voices]") {
  using namespace app::tuner;
  CHECK(defaultVoice(General) == Voice::Sine);
  CHECK(defaultVoice(Guitar) == Voice::Steel);
  CHECK(defaultVoice(Mandolin) == Voice::Mandolin);
  CHECK(defaultVoice(Mandola) == Voice::Mandola);
  CHECK(defaultVoice(DoubleBass) == Voice::DoubleBass);
  CHECK(defaultVoice(Orchestra) == Voice::Orchestra);
  CHECK(defaultVoice(Piano) == Voice::Piano);
  std::vector<std::vector<double>> played;
  for (const auto& [voice,label] : voices) {
    CAPTURE(label);
    const auto note = instrumentTones({60}, 440, 48000, {voice});
    // Short plucks can end before the two-second preview limit.
    REQUIRE(note.frames >= 12000);
    REQUIRE(note.frames <= 96000);
    REQUIRE(note.samples.size() == note.frames);
    CHECK(note.channels == 1);
    CHECK(note.samples.front() == 0);
    CHECK(note.samples.back() == 0);
    CHECK(energy(note,0,std::min(24000,static_cast<int>(note.frames))) > 1e-6);
    for (const auto& old : played) CHECK(note.samples != old);
    played.push_back(note.samples);
    const auto chord = instrumentTones({40,45,50,55,59,64},442,44100,{voice,1});
    REQUIRE(chord.frames > 22050);
    REQUIRE(chord.frames <= 88200);
    CHECK(std::all_of(chord.samples.begin(), chord.samples.end(),
                      [](double v){ return std::isfinite(v) && std::abs(v) <= .620001; }));
  }
}

TEST_CASE("Recorded piano follows the A4 reference and touch at multiple rates", "[desktop-tuner][voices]") {
  for (int rate : {24000, 44100, 48000, 96000}) {
    for (double hz : {430.,450.}) {
      CAPTURE(rate, hz);
      const auto piano = instrumentTones({69}, hz, rate, {Voice::Piano});
      REQUIRE(piano.frames == static_cast<std::size_t>(rate*2));
      CHECK(component(piano,hz) > component(piano,440) * 2);
    }
  }
  const auto soft = instrumentTones({60},440,48000,{Voice::Piano,0});
  const auto firm = instrumentTones({60},440,48000,{Voice::Piano,1});
  CHECK(energy(soft,0,24000) < energy(firm,0,24000));
  CHECK(instrumentTones({60,67},442,48000,{Voice::Sine},true).samples ==
        referenceTones({60,67},442,48000,true).samples);
}

TEST_CASE("Strumming staggers string attacks and arpeggios leave room for the final note", "[desktop-tuner][voices]") {
  const Performance guitar{Voice::Steel};
  const auto down = instrumentTones({40,47,52},440,48000,guitar,false,true);
  const auto up = instrumentTones({52,47,40},440,48000,guitar,false,true);
  const auto chord = instrumentTones({40,47,52},440,48000,guitar);
  REQUIRE(down.frames == 96000);
  CHECK(down.samples != chord.samples);
  CHECK(down.samples != up.samples);
  for (int ms : {150,400,900}) {
    CAPTURE(ms);
    const auto run = instrumentTones({60,64,67},440,48000,{Voice::Piano,.7f,ms},true);
    const int last = 2*ms*48;
    REQUIRE(run.frames == static_cast<std::size_t>(last+38400));
    CHECK(energy(run,last+28800,last+33600) > 1e-7);
    CHECK(run.samples.back() == 0);
  }
}

TEST_CASE("Preview validation rejects invalid notes, controls and sample rates", "[desktop-tuner][voices]") {
  const auto nan = std::numeric_limits<float>::quiet_NaN();
  for (auto voice : {Voice::Sine, Voice::Piano, Voice::Bass}) {
    CHECK(instrumentTones({},440,48000,{voice}).samples.empty());
    CHECK(instrumentTones({40,50,60,61,62,63,64},440,48000,{voice}).samples.empty());
    CHECK(instrumentTones({20},440,48000,{voice}).samples.empty());
    CHECK(instrumentTones({109},440,48000,{voice}).samples.empty());
    CHECK(instrumentTones({108},440,8000,{voice}).samples.empty());
    CHECK(instrumentTones({48},nan,48000,{voice}).samples.empty());
    CHECK(instrumentTones({48},440,48000,{voice,nan}).samples.empty());
    CHECK(instrumentTones({48},440,48000,{voice,.5f,-1},true).samples.empty());
    CHECK(instrumentTones({48},440,0,{voice}).samples.empty());
    CHECK(instrumentTones({48},440,48000,{voice},true,true).samples.empty());
  }
}

TEST_CASE("A short pluck releases the playback device promptly", "[desktop-tuner][voices]") {
  const auto high = instrumentTones({88},440,48000,{Voice::Steel});
  REQUIRE(high.frames == high.samples.size());
  REQUIRE(high.frames > 12000);
  CHECK(high.frames < 48000);
  CHECK(high.samples.back() == 0);
  CHECK(high.samples[high.frames-2] != 0);
}

TEST_CASE("The mandolin bank covers both recorded instruments on all four courses", "[desktop-tuner][voices]") {
  for (int midi : {55,62,69,76}) {
    CAPTURE(midi);
    const auto a = instrumentTones({midi},440,48000,{Voice::Mandolin});
    const auto b = instrumentTones({midi},440,48000,{Voice::MandolinA50});
    const auto steel = instrumentTones({midi},440,48000,{Voice::Steel});
    CHECK(a.samples != b.samples);
    for (const auto* note : {&a,&b}) {
      REQUIRE(note->frames >= 21600);
      CHECK(note->samples != steel.samples);
      const double fundamental = component(*note,app::tuner::frequency(midi));
      CHECK(fundamental > component(*note,app::tuner::frequency(midi-1)));
      CHECK(fundamental > component(*note,app::tuner::frequency(midi+1)));
    }
  }
}

TEST_CASE("Orchestra balance sums independent sections across registers", "[desktop-tuner][voices]") {
  Performance p{Voice::Orchestra};
  p.sections.fill(0);
  CHECK(instrumentTones({60},440,24000,p).samples.empty());
  p.sections[0] = std::numeric_limits<float>::infinity();
  CHECK(instrumentTones({60},440,24000,p).samples.empty());
  for (int midi : {28,47,58,65,76,86}) {
    CAPTURE(midi);
    p.sections = {.35f,.2f,.3f,.4f};
    const auto mix = instrumentTones({midi},440,24000,p);
    REQUIRE(mix.frames > 2400);
    std::vector<double> sum(mix.frames);
    for (std::size_t i = 0; i < p.sections.size(); ++i) {
      auto solo = p;
      solo.sections.fill(0);
      solo.sections[i] = p.sections[i];
      const auto part = instrumentTones({midi},440,24000,solo);
      REQUIRE(part.frames > 2400);
      REQUIRE(part.frames <= sum.size());
      CHECK(energy(part,0,2400) > 1e-10);
      for (std::size_t j = 0; j < part.frames; ++j) sum[j] += part.samples[j];
    }
    double error = 0;
    for (std::size_t j = 0; j < mix.frames; ++j)
      error = std::max(error, std::abs(mix.samples[j]-sum[j]));
    CHECK(error < 1e-12);
  }
}

TEST_CASE("Small ensembles keep short notes audible across registers and react to touch", "[voices][ensemble]") {
  constexpr int rate = 24000, frames = rate/10;
  for (auto voice : {Voice::ChamberStrings, Voice::PizzStrings, Voice::DoubleReeds,
                     Voice::LowBrass, Voice::MandolinTrio, Voice::Mallets,
                     Voice::LowStrings, Voice::HornWinds, Voice::FluteHarp, Voice::FluteViolins}) {
    CHECK_FALSE(modeled(voice));
    CHECK_FALSE(voicePair(voice));
    for (int midi : {28,43,55,60,68,79,96}) {
      CAPTURE(static_cast<int>(voice),midi);
      const auto soft = performanceNote({midi},442,rate,{voice,0},frames,0);
      const auto firm = performanceNote({midi},442,rate,{voice,1},frames,0);
      const auto varied = performanceNote({midi},442,rate,{voice,1},frames,6);
      REQUIRE(soft.frames==frames);
      REQUIRE(firm.frames==frames);
      REQUIRE(varied.frames==frames);
      CHECK(energy(firm,0,frames/2)>1e-6);
      CHECK(energy(firm,0,frames)>energy(soft,0,frames));
      CHECK(varied.samples!=firm.samples);
      CHECK(varied.samples==performanceNote({midi},442,rate,{voice,1},frames,6).samples);
      CHECK(varied.samples.front()==0);
      CHECK(varied.samples.back()==0);
    }
  }
}

TEST_CASE("Double reeds support the bassoon at the octave, then in unison", "[voices][ensemble]") {
  constexpr int rate = 24000, frames = rate/2;
  constexpr int delay = rate/100;
  for (int midi : {50,60}) {
    CAPTURE(midi);
    const auto duo = performanceNote({midi},440,rate,{Voice::DoubleReeds},frames,0);
    const auto oboe = performanceNote({midi==50 ? 62 : 60},440,rate,{Voice::Oboe},frames,0);
    const auto bassoon = performanceNote({midi},440,rate,{Voice::Bassoon},frames-delay,0);
    REQUIRE(duo.frames==frames);
    REQUIRE(oboe.frames==frames);
    REQUIRE(bassoon.frames==frames-delay);
    // Recover each player's level from its own recording. Both recordings
    // should be present with independent attacks and a common release.
    REQUIRE(energy(oboe,0,delay)>0);
    const double high = std::sqrt(energy(duo,0,delay)/energy(oboe,0,delay));
    std::vector<double> low(frames-delay);
    for (int i=delay; i<frames; ++i)
      low[i-delay] = duo.samples[i]-high*oboe.samples[i];
    const double level = std::sqrt(std::inner_product(low.begin(),low.end(),low.begin(),0.) /
                                   ((frames-delay)*energy(bassoon,0,frames-delay)));
    CHECK(high>.1);
    CHECK(level>.1);
    if (midi==50) CHECK(level>high);
    double error = 0;
    for (int i=0; i<frames-delay; ++i)
      error = std::max(error,std::abs(low[i]-level*bassoon.samples[i]));
    CHECK(error<1e-10);
  }
}

TEST_CASE("Flute and harp keep the pluck separate from the held wind", "[voices][ensemble]") {
  constexpr int rate=24000, frames=rate*4, delay=rate*9/1000;
  // At A4 both players sound at the written pitch. The first 9 ms
  // contain only harp. After three seconds only the flute is left.
  double ratio=0;
  for (float touch : {0.f,1.f}) {
    const auto duo=performanceNote({69},440,rate,{Voice::FluteHarp,touch},frames,0);
    const auto harp=performanceNote({69},440,rate,{Voice::Harp,touch},frames,0);
    const auto flute=performanceNote({69},440,rate,{Voice::Flute,touch},frames-delay,0);
    REQUIRE(duo.frames==frames);
    REQUIRE(flute.frames==frames-delay);
    REQUIRE(harp.frames>delay);
    REQUIRE(harp.frames<rate*3);
    const auto pluck=energy(duo,0,delay)/energy(harp,0,delay);
    const auto wind=energy(duo,3*rate,frames)/energy(flute,3*rate-delay,frames-delay);
    CHECK(pluck>.1);
    CHECK(wind>.1);
    CHECK(pluck/wind>ratio);
    ratio=pluck/wind;
  }
}

TEST_CASE("Unison players respond to touch and keep their tuning through loop changes", "[voices][ensemble]") {
  constexpr int rate=24000;
  for (auto voice : {Voice::ViolinDuo,Voice::CelloChoir,Voice::FluteDuo,Voice::HornChoir}) {
    CAPTURE(voice);
    for (double a4 : {430.,450.}) {
      CAPTURE(a4);
      const auto held=performanceNote({69},a4,rate,{voice,1.f},5*rate,5);
      REQUIRE(held.frames==5*rate);
      CHECK(voiceDurationLimit(voice,69,1.f)==10.);
      for (int offset : {0,4*rate}) {
        const double center=component(held,a4,offset);
        CHECK(center>component(held,app::tuner::frequency(68,a4),offset));
        CHECK(center>component(held,app::tuner::frequency(70,a4),offset));
      }
    }
    const auto soft=performanceNote({60},440,rate,{voice,0.f},rate,0);
    const auto firm=performanceNote({60},440,rate,{voice,1.f},rate,0);
    REQUIRE(soft.frames==rate);
    REQUIRE(firm.frames==rate);
    CHECK(energy(firm,0,rate)>2*energy(soft,0,rate));
  }
}

TEST_CASE("Low woodwinds hold the concert pitch after the original recording ends", "[voices][lowwinds]") {
  constexpr int rate=24000;
  for (auto [voice,key] : {std::pair{Voice::AltoFlute,60},std::pair{Voice::EnglishHorn,57},
                          std::pair{Voice::BassClarinet,45},std::pair{Voice::Contrabassoon,33}}) {
    for (double a4 : {430.,450.}) {
      CAPTURE(voice,key,a4);
      const auto held=performanceNote({key},a4,rate,{voice,.78f},7*rate,3);
      REQUIRE(held.frames==7*rate);
      CHECK(voiceDurationLimit(voice,key,.78f)==10.);
      for (int offset : {0,6*rate}) {
        const double center=component(held,app::tuner::frequency(key,a4),offset);
        for (int neighbor : {key-1,key+1})
          CHECK(center>2*component(held,app::tuner::frequency(neighbor,a4),offset));
      }
    }
  }
}

TEST_CASE("Low woodwinds change the spectral balance at the same pitch", "[voices][lowwinds]") {
  // Measure high-frequency energy with a first difference, then cancel
  // the effect of gain by dividing by the energy of the whole note.
  constexpr int rate=24000;
  const auto brightness=[](const mmathen::WavData& w) {
    double high=0;
    for (int i=1;i<rate;++i) {
      const double difference=w.samples[i]-w.samples[i-1];
      high+=difference*difference;
    }
    return high/(rate*energy(w,0,rate));
  };
  for (auto [voice,source] : {std::pair{Voice::AltoFlute,Voice::Flute},
                             std::pair{Voice::EnglishHorn,Voice::Oboe},
                             std::pair{Voice::BassClarinet,Voice::Clarinet},
                             std::pair{Voice::Contrabassoon,Voice::Bassoon}}) {
    CAPTURE(voice);
    const auto original=performanceNote({60},440,rate,{source,.78f},rate,0);
    const auto lower=performanceNote({60},440,rate,{voice,.78f},rate,0);
    REQUIRE(original.frames==rate);
    REQUIRE(lower.frames==rate);
    CHECK(brightness(lower)<.95*brightness(original));
    for (int key : {21,55,107}) {
      CAPTURE(key);
      const auto soft=performanceNote({key},442,8000,{voice,.1f},800,3);
      const auto firm=performanceNote({key},442,8000,{voice,1.f},800,3);
      REQUIRE(soft.frames==800);
      REQUIRE(firm.frames==800);
      CHECK(energy(firm,0,800)>1e-6);
      CHECK(energy(firm,0,800)>energy(soft,0,800));
    }
  }
}

TEST_CASE("Muted instruments change the overtone balance while retaining pitch", "[voices][mutes]") {
  constexpr int rate=48000, midi=64;
  const double hz=app::tuner::frequency(midi);
  for (auto [source,voice] : {std::pair{Voice::Piano,Voice::FeltPiano},
                              std::pair{Voice::Strings,Voice::MutedStrings},
                              std::pair{Voice::Trumpet,Voice::MutedTrumpet},
                              std::pair{Voice::Harp,Voice::DampedHarp}}) {
    CAPTURE(static_cast<int>(voice));
    CHECK_FALSE(modeled(voice));
    CHECK_FALSE(voicePair(voice));
    const auto open=performanceNote({midi},440,rate,{source,.8f},rate,0);
    const auto muted=performanceNote({midi},440,rate,{voice,.8f},rate,0);
    REQUIRE(open.frames>=21600);
    REQUIRE(muted.frames>=21600);
    CHECK(component(muted,hz)>3*component(muted,app::tuner::frequency(midi+1)));
    CHECK(muted.samples.front()==0);
    CHECK(muted.samples.back()==0);
    if (voice==Voice::DampedHarp) {
      CHECK(muted.frames<rate/2);
      CHECK(energy(muted,0,800)>.5*energy(open,0,800));
      CHECK(energy(muted,12000,18000)<.01*energy(open,12000,18000));
    } else {
      // Compare harmonic ratios so that reducing gain alone cannot pass.
      const double original=component(open,4*hz)/component(open,hz);
      const double changed=component(muted,4*hz)/component(muted,hz);
      if (voice==Voice::MutedTrumpet) CHECK(changed>2*original);
      else CHECK(changed<.7*original);
    }
    for (int key : {28,60,84,96}) {
      const auto light=performanceNote({key},442,8000,{voice,0},800,3);
      const auto firm=performanceNote({key},442,8000,{voice,1},800,3);
      REQUIRE(light.frames==800);
      REQUIRE(firm.frames==800);
      CHECK(energy(firm,0,400)>1e-6);
      CHECK(energy(firm,0,800)>energy(light,0,800));
    }
  }
}

TEST_CASE("Bows, winds and brass sustain a whole ten-second phrase without gaps", "[desktop-tuner][voices]") {
  constexpr int rate = 24000, frames = 10 * rate;
  for (auto voice : {Voice::Violin, Voice::Violins, Voice::Viola, Voice::Cello, Voice::DoubleBass,
                     Voice::Piccolo, Voice::Flute, Voice::Oboe, Voice::Clarinet, Voice::Bassoon,
                     Voice::Trumpet, Voice::Horn, Voice::Trombone, Voice::Tuba, Voice::Strings,
                     Voice::Woodwinds, Voice::Brass, Voice::Orchestra,
                     Voice::ChamberStrings, Voice::DoubleReeds, Voice::LowBrass,
                     Voice::LowStrings, Voice::HornWinds, Voice::FluteHarp, Voice::FluteViolins,
                     Voice::MutedStrings, Voice::MutedTrumpet, Voice::ViolinDuo, Voice::CelloChoir,
                     Voice::FluteDuo, Voice::HornChoir, Voice::AltoFlute, Voice::EnglishHorn,
                     Voice::BassClarinet, Voice::Contrabassoon}) {
    CAPTURE(static_cast<int>(voice));
    const int midi = voice == Voice::Piccolo ? 84 : voice == Voice::DoubleBass ? 40 : 60;
    const auto w = performanceNote({midi},442,rate,{voice},frames,3);
    REQUIRE(w.frames == frames);
    REQUIRE(w.samples.size() == w.frames);
    CHECK(w.samples.front() == 0);
    CHECK(w.samples.back() == 0);
    CHECK(std::all_of(w.samples.begin(), w.samples.end(),
                      [](double v){ return std::isfinite(v) && std::abs(v) <= .620001; }));
    for (int j = rate/2; j < frames-rate/4; j += rate/20)
      REQUIRE(energy(w,j,j+rate/20) > 1e-6);
    // Check the looped portion for impulses exceeding the recorded attack.
    double attack = 0, held = 0;
    for (int i = 1; i < frames; ++i) {
      auto& peak = i < 2*rate ? attack : held;
      peak = std::max(peak,std::abs(w.samples[i]-w.samples[i-1]));
    }
    CHECK(held < 1.5 * attack);
  }
}

TEST_CASE("Short attacks speak promptly and alternate takes are repeatable", "[desktop-tuner][voices]") {
  constexpr int rate = 48000, frames = 4320;
  // This clarinet sample has a particularly slow natural onset.
  for (auto voice : {Voice::Clarinet, Voice::Trumpet, Voice::Violin, Voice::Mandolin,
                     Voice::ViolinDuo, Voice::CelloChoir, Voice::FluteDuo, Voice::HornChoir,
                     Voice::AltoFlute, Voice::EnglishHorn, Voice::BassClarinet, Voice::Contrabassoon}) {
    CAPTURE(static_cast<int>(voice));
    const auto original = performanceNote({77},440,rate,{voice},frames,0);
    REQUIRE(original.frames == frames);
    CHECK(energy(original,0,frames/2) > 1e-6);
    for (int take = 1; take <= 8; ++take) {
      const auto alternate = performanceNote({77},440,rate,{voice},frames,take);
      REQUIRE(alternate.frames == frames);
      CHECK(alternate.samples != original.samples);
      CHECK(alternate.samples == performanceNote({77},440,rate,{voice},frames,take).samples);
      CHECK(energy(alternate,0,frames/2) > 1e-6);
    }
  }
}

TEST_CASE("Sustained clarinet follows A4 through repeated transitions", "[desktop-tuner][voices]") {
  constexpr int rate = 48000;
  for (double a4 : {430.,450.}) {
    const auto w = performanceNote({69},a4,rate,{Voice::Clarinet},8*rate,2);
    REQUIRE(w.frames == 8*rate);
    for (int second = 1; second < 8; ++second) {
      CAPTURE(a4, second);
      CHECK(component(w,a4,second*rate) > 2 * component(w,440,second*rate));
    }
  }
}

TEST_CASE("Piano, plucks and struck instruments decay without looping", "[desktop-tuner][voices]") {
  constexpr int rate = 24000;
  for (auto voice : {Voice::Piano, Voice::PizzViolin, Voice::PizzCello, Voice::PizzBass,
                     Voice::Timpani, Voice::Glockenspiel, Voice::Xylophone, Voice::Marimba, Voice::Chimes,
                     Voice::Harp, Voice::Mandolin, Voice::MandolinA50, Voice::Mandola,
                     Voice::Steel, Voice::Nylon, Voice::Bass, Voice::Ukulele,
                     Voice::PizzStrings, Voice::MandolinTrio, Voice::Mallets}) {
    CAPTURE(static_cast<int>(voice));
    const auto note = performanceNote({72},440,rate,{voice},rate*10,1);
    REQUIRE(note.frames > 100);
    REQUIRE(note.frames < rate*4);
    CHECK(note.samples.back() == 0);
    CHECK(note.samples == performanceNote({72},440,rate,{voice},rate*4,1).samples);
  }
}

TEST_CASE("Pure tone follows score dynamics and keeps its fixed reference preview", "[desktop-tuner][voices]") {
  constexpr int rate=44000;
  const Performance light{Voice::Sine,0}, normal{Voice::Sine,.75f}, firm{Voice::Sine,1};
  const auto a=performanceNote({69},440,rate,light,rate,0);
  const auto b=performanceNote({69},440,rate,normal,rate,0);
  const auto c=performanceNote({69},440,rate,firm,rate,0);
  REQUIRE(a.frames==rate);
  REQUIRE(b.frames==rate);
  REQUIRE(c.frames==rate);
  // A steady 440 Hz sine with a 0.3 peak has a mean square of 0.045.
  CHECK(std::abs(energy(b,4400,22000)-.045)<1e-10);
  CHECK(energy(a,4400,22000)<energy(b,4400,22000));
  CHECK(energy(b,4400,22000)<energy(c,4400,22000));
  CHECK(instrumentTones({69},440,rate,light).samples==instrumentTones({69},440,rate,firm).samples);
}

TEST_CASE("Arranged reference notes preserve tuning and reject invalid requests", "[desktop-tuner][voices]") {
  constexpr int rate = 8000, frames = 10*rate;
  const Performance sine{Voice::Sine};
  const auto w = performanceNote({69},442,rate,sine,frames,0);
  REQUIRE(w.frames == frames);
  CHECK(w.samples == performanceNote({69},442,rate,sine,frames,8).samples);
  int cycles = 0;
  for (int j = 1; j < frames; ++j)
    if (w.samples[j-1] <= 0 && w.samples[j] > 0) ++cycles;
  CHECK(cycles == 4420);
  CHECK(performanceNote({108},440,rate,sine,frames,0).samples.empty());
  for (int length : {-1,0,1,frames+1})
    CHECK(performanceNote({60},440,rate,sine,length,0).samples.empty());
  CHECK(performanceNote({60},440,rate,sine,frames,0,rate/10).frames==frames+rate/10);
  for (int tail : {-1,rate/10+1})
    CHECK(performanceNote({60},440,rate,sine,frames,0,tail).samples.empty());
  for (int variation : {-1,9})
    CHECK(performanceNote({60,64,67},440,rate,{Voice::Strings},frames,variation).samples.empty());
}
TEST_CASE("Short arranged plucks use the player's damper at the written release", "[voices][models]") {
  for (auto voice : {Voice::ModelHarp,Voice::ModelHarpsichord,Voice::ModelGuitar,
                     Voice::ModelElectricGuitar,Voice::ModelPizzBass}) {
    CAPTURE(int(voice));
    Performance p{voice};
    const auto play=[&] {
      return performanceNote({voice==Voice::ModelPizzBass ? 43 : 60},440,24000,p,12000,0);
    };
    const auto normal=play();
    p.player={{"fingerDampSec",.003}};
    const auto quick=play();
    p.player={{"fingerDampSec",.15}};
    const auto slow=play();
    REQUIRE(normal.frames==12000);
    REQUIRE(quick.frames==12000);
    REQUIRE(slow.frames==12000);
    CHECK(std::equal(quick.samples.begin(),quick.samples.begin()+8000,slow.samples.begin()));
    CHECK(energy(quick,10800,12000)>energy(normal,10800,12000));
    CHECK(energy(normal,10800,12000)>energy(slow,10800,12000));
    CHECK(quick.samples.back()==0);
    CHECK(slow.samples.back()==0);
  }
}

TEST_CASE("Modeled notes retune cached roots and distinguish kit keys", "[desktop-tuner][voices][models]") {
  const Performance harp{Voice::ModelHarp};
  for (double a4 : {430.,450.}) {
    const auto note=instrumentTones({69},a4,48000,harp);
    REQUIRE(note.frames>21600);
    CHECK(component(note,a4)>2*component(note,440));
  }
  const Performance kit{Voice::ModelKit};
  const auto kick=instrumentTones({60},440,48000,kit);
  const auto snare=instrumentTones({62},440,48000,kit);
  const auto crash=instrumentTones({71},440,48000,kit);
  REQUIRE(kick.frames>0);
  REQUIRE(snare.frames>0);
  REQUIRE(crash.frames>0);
  CHECK(kick.samples!=snare.samples);
  CHECK(snare.samples!=crash.samples);
  CHECK(kick.samples==instrumentTones({36},442,48000,kit).samples);
}

TEST_CASE("Player settings affect dynamics without changing the built-in sound", "[desktop-tuner][voices][models]") {
  Performance custom{Voice::ModelHarp};
  const auto standard=instrumentTones({60},440,48000,custom);
  custom.player={{"velocityScale",.4}};
  const auto soft=instrumentTones({60},440,48000,custom);
  REQUIRE(standard.frames>=12000);
  REQUIRE(soft.frames>=12000);
  CHECK(energy(soft,0,12000)<.4*energy(standard,0,12000));
  CHECK(instrumentTones({60},440,48000,{Voice::ModelHarp}).samples==standard.samples);
  custom.player["velocityScale"]=std::numeric_limits<double>::infinity();
  CHECK(instrumentTones({60},440,48000,custom).samples.empty());
}
TEST_CASE("Automatic sound keeps one instrument per pair and selects each key independently", "[voices][models][auto]") {
  for (const auto& pair : voicePairs) {
    CAPTURE(pair.name);
    REQUIRE(voicePair(pair.model)==&pair);
    REQUIRE(voicePair(pair.recording)==&pair);
    CHECK(playerVoice(playerInstrument(pair.model))==pair.model);
    CHECK_FALSE(modeled(pair.recording));
    Performance p{pair.recording};
    p.automatic=true;
    const auto chord=performanceNote({48,60,67},442,24000,p,6000,3);
    REQUIRE(chord.frames>0);
    CHECK(std::any_of(chord.samples.begin(),chord.samples.end(),[](double x){return std::abs(x)>.001;}));
    CHECK(std::all_of(chord.samples.begin(),chord.samples.end(),[](double x){return std::isfinite(x) && std::abs(x)<=.620001;}));
  }
  Performance v{Voice::Violin,.3f};
  v.automatic=true;
  // The recorded C4 is flat, so Auto uses the model alone on this key.
  const auto selected=performanceNote({60},440,48000,v,24000,0);
  const auto model=performanceNote({60},440,48000,{Voice::ModelViolin,.3f},24000,0);
  REQUIRE(selected.frames==24000);
  REQUIRE(model.frames==selected.frames);
  const auto gain=std::sqrt(energy(selected,0,24000)/energy(model,0,24000));
  REQUIRE(gain>0);
  double difference=0;
  for (int i=0;i<24000;++i) difference+=std::abs(selected.samples[i]-gain*model.samples[i]);
  CHECK(difference<1e-8);
  // G3 supports both layers. Both ends of an isolated note stay silent.
  const auto blend=performanceNote({55},440,48000,v,24000,0);
  const auto recorded=performanceNote({55},440,48000,{Voice::Violin,.3f},24000,0);
  REQUIRE(blend.frames==24000);
  CHECK(blend.samples!=recorded.samples);
  CHECK(blend.samples.front()==0.);
  CHECK(blend.samples.back()==0.);
  CHECK(std::abs(energy(blend,0,24000)/energy(recorded,0,24000)-1)<.01);
  // Outside the calibrated register, the established recording is used.
  CHECK(performanceNote({53},440,48000,v,24000,1).samples==
        performanceNote({53},440,48000,{Voice::Violin,.3f},24000,1).samples);
  v.voice=Voice::Mandolin;
  CHECK(performanceNote({60},440,48000,v,24000,0).samples.empty());
}

TEST_CASE("Automatic plucks preserve recorded tails and low rate kit hits are unpitched", "[voices][models][auto]") {
  Performance harp{Voice::Harp};
  harp.automatic=true;
  const auto note=performanceNote({60},440,48000,harp,144000,0);
  REQUIRE(note.frames>84000);
  CHECK(energy(note,78000,84000)>1e-10);
  CHECK(note.samples.back()==0.);
  Performance bass{Voice::PizzBass};
  bass.automatic=true;
  const auto shortBass=performanceNote({43},440,48000,bass,24000,0);
  const auto held=performanceNote({43},440,48000,bass,144000,0);
  REQUIRE(held.frames>90000);
  CHECK(energy(held,78000,84000)>1e-10);
  CHECK(held.samples!=performanceNote({43},440,48000,{Voice::PizzBass},144000,0).samples);
  CHECK(shortBass.samples==performanceNote({43},440,48000,bass,24000,0).samples);
  for (auto voice : {Voice::ModelSnare,Voice::ModelKit,Voice::ModelSleigh}) {
    const auto high=performanceNote({108},440,8000,{voice},2000,0);
    REQUIRE(high.frames>500);
    CHECK(energy(high,0,500)>1e-10);
  }
}

TEST_CASE("Auto duration follows the selected lead through a long hold", "[voices][models][auto]") {
  constexpr int rate=24000;
  // Extended model, fallback to the longer sample, recorded lead and
  // a key outside the calibration table.
  for (const auto& [voice,key] : {std::pair{Voice::PizzBass,43},std::pair{Voice::Harp,60},
                                  std::pair{Voice::Glockenspiel,84},std::pair{Voice::Piano,96}}) {
    CAPTURE(voice,key);
    Performance p{voice};
    p.automatic=true;
    const auto note=performanceNote({key},440,rate,p,10*rate,0);
    REQUIRE(note.frames>0);
    const double limit=voiceDurationLimit(voice,key,p.touch,true);
    // Model normalization may trim a few milliseconds of initial silence.
    CHECK(std::abs(limit-double(note.frames)/rate)<.005);
  }
  CHECK(voiceDurationLimit(Voice::Violin,60,.75f,true)==10.);
  CHECK(voiceDurationLimit(Voice::Mandolin,60,.75f,true)==0.);
}

TEST_CASE("Explicit voice limits follow pitch, damping and the longest active ensemble seat", "[voices]") {
  constexpr int rate=24000;
  CHECK(voiceDurationLimit(Voice::FeltPiano,60,.75f)==2.35);
  CHECK(std::abs(voiceDurationLimit(Voice::Piano,61,.75f)-2.35*std::exp2(-1./12))<1e-9);
  CHECK(voiceDurationLimit(Voice::MutedStrings,60,.75f)==10.);
  CHECK(voiceDurationLimit(Voice::ModelFlute,72,.75f)==10.);
  CHECK(voiceDurationLimit(Voice::ModelCelesta,72,.75f)==1.6);
  CHECK(voiceDurationLimit(Voice::ModelGlockenspiel,72,.75f)==1.8);
  CHECK(voiceDurationLimit(Voice::ModelChimes,72,.75f)==2.5);
  CHECK(std::abs(voiceDurationLimit(Voice::ModelCelesta,73,.75f)-1.6*std::exp2(-1./12))<1e-9);
  CHECK(voiceDurationLimit(Voice::ModelKit,42,.75f)==.12);
  CHECK(voiceDurationLimit(Voice::ModelKit,46,.75f)==.65);
  CHECK(voiceDurationLimit(Voice::ModelSnare,60,.75f)==.6);
  for (const auto voice : {Voice::DampedHarp,Voice::FeltPiano,Voice::MandolinTrio,
                           Voice::Mallets,Voice::PizzStrings}) {
    for (float touch : {0.f,1.f}) {
      CAPTURE(voice,touch);
      const auto note=performanceNote({61},440,rate,{voice,touch},10*rate,0);
      REQUIRE(note.frames>0);
      CHECK(std::abs(voiceDurationLimit(voice,61,touch)*rate-double(note.frames))<2.);
    }
  }
}

TEST_CASE("Explicit players let long plucks ring and end mallets at their natural release", "[voices][models]") {
  constexpr int rate=48000;
  Performance bass{Voice::ModelPizzBass};
  const auto held=performanceNote({43},440,rate,bass,3*rate,0);
  const auto preview=instrumentTones({43},440,rate,bass);
  REQUIRE(held.frames>2*rate);
  CHECK(held.frames<3*rate);
  CHECK(preview.frames<rate*3/2);
  CHECK(held.samples.back()==0);
  CHECK(energy(held,78000,84000)>1e-8);
  bass.player={{"velocityScale",.4}};
  const auto soft=performanceNote({43},440,rate,bass,3*rate,0);
  REQUIRE(soft.frames==held.frames);
  CHECK(energy(soft,78000,84000)>1e-9);
  CHECK(energy(soft,78000,84000)<.4*energy(held,78000,84000));
  // Celesta stops well before the end of a three-second render buffer.
  const auto celesta=performanceNote({72},440,rate,{Voice::ModelCelesta},3*rate,0);
  REQUIRE(celesta.frames>rate*3/2);
  REQUIRE(celesta.frames<2*rate);
  CHECK(energy(celesta,static_cast<int>(celesta.frames)-4000,static_cast<int>(celesta.frames))>1e-8);
  CHECK(celesta.samples.back()==0);
}
}  // namespace

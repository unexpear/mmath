#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include "../app/precision_tuner.h"
#include "../app/tuner_controls.h"
#include <numbers>
#include <set>

using namespace app::tuner;

TEST_CASE("String tunings follow physical order and the current A4 reference", "[desktop-tuner][strings]") {
  CHECK(instrumentForOption("--unknown") == -1);
  for (int id = 0; id < static_cast<int>(std::size(instruments)); ++id) {
    CAPTURE(id);
    REQUIRE(instrumentForOption(instruments[id].option) == id);
    CHECK(isCourseInstrument(id) == (id == Mandolin || id == Mandola));
    if (id == General || id == Piano || id == Orchestra) CHECK(defaultTuning(id) == -1);
    else {
      REQUIRE(defaultTuning(id) >= 0);
      CHECK(tunings[defaultTuning(id)].instrument == id);
    }
  }

  constexpr double a4 = 442;
  for (int index = 0; index < static_cast<int>(std::size(tunings)); ++index) {
    const auto& t = tunings[index];
    CAPTURE(t.name);
    REQUIRE(t.strings >= 4);
    REQUIRE(t.strings <= static_cast<int>(t.midi.size()));
    const bool library = isCourseInstrument(t.instrument) || std::string_view(t.name) == "Standard E" ||
                         std::string_view(t.name) == "High G" || std::string_view(t.name) == "Low G";
    CHECK(hasChordLibrary(t) == library);
    for (int i = 0; i < t.strings; ++i) {
      CAPTURE(i);
      REQUIRE(t.midi[i] >= 21);
      REQUIRE(t.midi[i] + 12 <= 108);
      const auto open = read(frequency(t.midi[i], a4), true, index, -1, a4, false);
      REQUIRE(open.valid);
      CHECK(open.string == i);
      CHECK(open.targetMidi == t.midi[i]);
      for (int offset = 0; offset <= 12; ++offset) {
        CAPTURE(offset);
        const double hz = frequency(t.midi[i] + offset, a4) * std::exp2(10.0 / 1200);
        const auto locked = read(hz, true, index, i, a4, false, offset);
        REQUIRE(locked.valid);
        CHECK(locked.string == i);
        CHECK(locked.targetMidi == t.midi[i] + offset);
        CHECK(locked.deviation == Catch::Approx(10));
      }
    }
  }
  const int highG = defaultTuning(Ukulele);
  CHECK(read(392, true, highG, -1, 440, false).string == 0);
  CHECK(read(261.63, true, highG, -1, 440, false).string == 1);
  // An unused array slot cannot become a target or activate harmonic assist.
  CHECK(read(392, true, highG, 5, 440, true, 12).targetMidi == 67);
}

TEST_CASE("Course, fretless bass and chromatic profiles choose the correct targets", "[desktop-tuner][strings]") {
  CHECK(instrumentForOption("--mandola") == Mandola);
  CHECK(instrumentForOption("--double-bass") == DoubleBass);
  CHECK(instrumentForOption("--orchestra") == Orchestra);
  const auto& mandola = tunings[defaultTuning(Mandola)];
  const auto& bass = tunings[defaultTuning(DoubleBass)];
  CHECK(mandola.strings == 4);
  CHECK(mandola.midi == std::array<int, 6>{48,55,62,69});
  CHECK_FALSE(instruments[Mandola].fretless);
  CHECK(bass.strings == 4);
  CHECK(bass.midi == std::array<int, 6>{28,33,38,43});
  CHECK(instruments[DoubleBass].fretless);
  const auto reading = read(frequency(58), true, defaultTuning(Orchestra), -1, 440, false);
  CHECK(reading.string == -1);
  CHECK(reading.targetMidi == 58);
}

TEST_CASE("Each chord diagram plays its labeled notes in string order", "[desktop-tuner][strings]") {
  const auto& guitar = tunings[defaultTuning(Guitar)];
  const auto& a = shapes[0];
  CHECK(shapeNotes(a, guitar) == "A2  E3  A3  C#4  E4");
  CHECK(shapePitches(a, guitar) == std::vector<int>{45,52,57,61,64});

  const std::set<int> expected[] = {
    {0,4,7}, {0,4,7,10}, {2,6,9}, {2,5,9}, {4,7,11}, {4,8,11,2},
    {5,9,0}, {7,11,2}, {7,11,2,5}, {9,1,4}, {9,0,4}, {9,1,4,7}
  };
  STATIC_REQUIRE(std::size(expected) == std::size(ukuleleShapes));
  for (const auto& t : tunings) {
    if (t.instrument != Ukulele || !hasChordLibrary(t)) continue;
    CHECK(shapeNotes(ukuleleShapes[0], t) == (t.midi[0] == 67 ? "G4  C4  E4  C5" : "G3  C4  E4  C5"));
    for (std::size_t i = 0; i < std::size(ukuleleShapes); ++i) {
      CAPTURE(t.name, ukuleleShapes[i].name);
      const auto pitches = shapePitches(ukuleleShapes[i], t);
      REQUIRE(pitches.size() == 4);
      std::set<int> classes;
      for (int midi : pitches) classes.insert(midi % 12);
      CHECK(classes == expected[i]);
    }
  }
}

TEST_CASE("Mandolin and mandola diagrams sound every chord tone on four courses", "[desktop-tuner][strings]") {
  constexpr std::string_view roots[] = {"C","Db","D","Eb","E","F","F#","G","Ab","A","Bb","B"};
  const auto& gdae = tunings[defaultTuning(Mandolin)];
  const auto& cgda = tunings[defaultTuning(Mandola)];
  const auto mandolin = chordLibrary(gdae);
  const auto mandola = chordLibrary(cgda);
  REQUIRE(mandolin.size() >= 12);
  REQUIRE(mandola.size() == mandolin.size());
  CHECK(shapeNotes(mandolin.front(), gdae) == "G3  D4  B4  G5");
  CHECK(shapeNotes(mandola.front(), cgda) == "C3  G3  E4  C5");
  for (const auto& tuning : {gdae, cgda}) {
    auto alternate = tuning;
    alternate.midi[0] -= 2;
    CHECK(chordLibrary(alternate).empty());
    std::set<std::string_view> labels;
    const auto entries = chordLibrary(tuning);
    for (std::size_t i = 0; i < entries.size(); ++i) {
      const auto& chord = entries[i];
      CAPTURE(tuning.name, chord.name);
      REQUIRE(labels.insert(chord.name).second);
      CHECK(chord.frets == mandolin[i].frets);
      CHECK(chord.fingers == mandolin[i].fingers);
      std::string_view root = chord.name;
      const bool minor = root.ends_with('m'), seventh = root.ends_with('7');
      if (minor || seventh) root.remove_suffix(1);
      const auto it = std::find(std::begin(roots), std::end(roots), root);
      REQUIRE(it != std::end(roots));
      const int key = static_cast<int>(it - std::begin(roots));
      std::set<int> expected = {key, (key + (minor ? 3 : 4)) % 12, (key + 7) % 12};
      if (seventh) expected.insert((key + 10) % 12);
      const auto pitches = shapePitches(chord, tuning);
      REQUIRE(pitches.size() == 4);
      std::set<int> actual;
      for (int j = 0; j < 4; ++j) {
        CHECK(pitches[j] == tuning.midi[j] + chord.frets[j]);
        CHECK(chord.frets[j] <= 5);
        CHECK(chord.fingers[j] >= 0);
        CHECK(chord.fingers[j] <= 4);
        CHECK((chord.fingers[j] == 0) == (chord.frets[j] == 0));
        for (int k = 0; k < j; ++k) {
          if (!chord.fingers[j] || chord.fingers[k] != chord.fingers[j]) continue;
          CHECK(chord.frets[k] == chord.frets[j]);
          for (int n = k + 1; n < j; ++n) CHECK(chord.frets[n] >= chord.frets[j]);
        }
        actual.insert(pitches[j] % 12);
      }
      CHECK(actual == expected);
    }
  }
}

TEST_CASE("Music tracker acquires low bass and high violin notes", "[desktop-tuner][strings]") {
  constexpr auto range = app::PitchRange::Music;
  for (double rate : {44100., 48000.}) {
    for (int midi : {23, 28, 76, 88}) {
      CAPTURE(rate, midi);
      const double hz = frequency(midi);
      std::vector<double> samples(app::precisionHistorySize(rate, range));
      for (std::size_t i = 0; i < samples.size(); ++i)
        samples[i] = .25 * std::sin(2 * std::numbers::pi * hz * static_cast<double>(i) / rate);
      app::PrecisionTuner tracker;
      const auto result = tracker.process(samples, rate, range);
      REQUIRE(result.voiced);
      CHECK(std::abs(cents(result.frequencyHz, hz)) < 5);
    }
  }
}

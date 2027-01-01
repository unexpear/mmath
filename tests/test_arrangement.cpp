#include <catch2/catch_test_macros.hpp>
#include "../app/arrangement.h"

#include <filesystem>
#include <fstream>
#include <limits>
#include <numeric>

namespace {
using namespace app::music;
namespace fs = std::filesystem;
const std::atomic<bool> running{false};

TEST_CASE("An arrangement runs on an absolute beat grid with a clean loop boundary", "[arrange]") {
  auto score = exampleArrangement();
  REQUIRE(score.valid());
  for (int rate : {32000,44100,48000}) {
    score.bpm=137;
    const auto mix = renderArrangement(score,440,rate,running);
    REQUIRE(mix.channels==2);
    REQUIRE(mix.frames==std::size_t(std::llround(16*60.0*rate/137)));
    REQUIRE(mix.samples.size()==mix.frames*2);
    CHECK(mix.samples.front()==0);
    CHECK(mix.samples[1]==0);
    CHECK(mix.samples[mix.samples.size()-2]==0);
    CHECK(mix.samples.back()==0);
    CHECK(std::all_of(mix.samples.begin(),mix.samples.end(),
                      [](double v) { return std::isfinite(v) && std::abs(v)<.801; }));
    CHECK(mix.channel(0)!=mix.channel(1));
  }
}

TEST_CASE("Stereo parts can be muted, soloed and placed on either side", "[arrange]") {
  Arrangement score;
  score.bars=1;
  score.bpm=120;
  score.parts[0]={Voice::Cello,70,-100};
  score.parts[0].beats[0]={48,-1,4};
  score.parts[0].beats[2]={52,-1,1};
  score.parts[1]={Voice::Mandolin,70,100};
  score.parts[1].beats[2]={69,0};
  auto render=[&] { return renderArrangement(score,442,24000,running); };
  auto both=render();
  REQUIRE(both.frames==48000);
  const auto silent=[](const auto& data,int first,int end) {
    return std::all_of(data.begin()+first,data.begin()+end,[](auto v){return v==0;});
  };
  CHECK_FALSE(silent(both.channel(0),12000,24000));
  CHECK(silent(both.channel(0),36000,48000));
  CHECK(silent(both.channel(1),0,24000));
  CHECK_FALSE(silent(both.channel(1),24000,36000));
  CHECK(silent(both.channel(1),36000,48000));
  score.parts[0].muted=true;
  const auto right=render();
  REQUIRE(right.frames==both.frames);
  CHECK(right.channel(1)==both.channel(1));
  CHECK(silent(right.channel(0),0,48000));
  score.solo=0;
  const auto left=render();
  REQUIRE(left.frames==both.frames);
  CHECK(left.channel(0)==both.channel(0));
  CHECK(silent(left.channel(1),0,48000));
  score.parts[0].level=0;
  CHECK(render().frames==0);
}

TEST_CASE("Silent, cancelled and invalid arrangements cannot produce a partial mix", "[arrange]") {
  Arrangement a;
  CHECK_FALSE(renderArrangement(a,440,48000,running).frames);
  a.parts[0].beats[15]={60};
  a.bars=3;
  CHECK_FALSE(renderArrangement(a,440,48000,running).frames);
  a.bars=4;
  const std::atomic<bool> cancelled{true};
  CHECK_FALSE(renderArrangement(a,440,48000,cancelled).frames);
  CHECK_FALSE(renderArrangement(a,440,0,running).frames);
  a.parts[0].beats[15]={108,0};
  CHECK_FALSE(a.valid());
  a.parts[0].beats[15]={108};
  CHECK(a.valid());
  CHECK_FALSE(renderArrangement(a,440,8000,running).frames);
  a.solo=4;
  CHECK_FALSE(a.valid());
  a.solo=-1;
  a.parts[0].pan=101;
  CHECK_FALSE(a.valid());
  a.parts[0].pan=-100;
  a.parts[0].beats[0].length=maxLength+1;
  CHECK_FALSE(a.valid());
}

TEST_CASE("Editable arrangements round trip with hidden bars and reject damaged input", "[arrange]") {
  const std::string file="test-roundtrip.mmusic";
  REQUIRE_FALSE(fs::exists(file));
  auto score=exampleArrangement();
  score.bars=2;
  score.parts[2].muted=true;
  score.parts[1].voice=Voice::MandolinA50;
  score.solo=1;
  REQUIRE(saveArrangement(score,file));
  CHECK(openArrangement(file)==score);
  auto invalid=score;
  invalid.bpm=0;
  CHECK_FALSE(saveArrangement(invalid,file));
  CHECK(openArrangement(file)==score);
  std::ofstream(file,std::ios::app)<<"unrecognized content";
  CHECK_FALSE(openArrangement(file));
  std::ofstream(file)<<"MMathEn-1 120 4 -1\n\"Grand piano\" 80 0 0\n";
  CHECK_FALSE(openArrangement(file));
  std::ofstream(file)<<"MMathEn-2 120 4 -1\n";
  CHECK_FALSE(openArrangement(file));
  CHECK(fs::remove(file));
}

TEST_CASE("Arrangement export publishes a stereo WAV only after a successful render", "[arrange]") {
  const std::string file="test-mix-write.wav";
  REQUIRE_FALSE(fs::exists(file));
  std::ofstream(file)<<"old";
  auto score=exampleArrangement();
  score.bars=1;
  const auto mix=renderArrangement(score,440,48000,running);
  {
    app::ExportFile abandoned;
    REQUIRE(stageArrangement(mix,file,abandoned));
  }
  CHECK(fs::file_size(file)==3);
  {
    app::ExportFile cancelledOutput;
    const std::atomic<bool> cancelled{true};
    CHECK_FALSE(stageArrangement(mix,file,cancelledOutput,&cancelled));
    CHECK(fs::file_size(file)==3);
  }
  app::ExportFile output;
  REQUIRE(stageArrangement(mix,file,output));
  REQUIRE(output.publish());
  auto read=mmathen::readWavFile(file);
  REQUIRE(read.ok());
  const auto& wav=read.value();
  CHECK(wav.frames==mix.frames);
  CHECK(wav.channels==2);
  CHECK(wav.bitsPerSample==24);
  CHECK(wav.rate.value()==48000);
  REQUIRE(wav.samples.size()==mix.samples.size());
  double error=0;
  for (std::size_t i=0;i<wav.samples.size();++i)
    error=std::max(error,std::abs(wav.samples[i]-mix.samples[i]));
  CHECK(error<2e-7);
  CHECK(fs::remove(file));
}

TEST_CASE("Overloaded or non-finite mixes cannot replace a good export", "[arrange]") {
  const std::string file="test-invalid-mix.wav";
  REQUIRE_FALSE(fs::exists(file));
  std::ofstream(file)<<"old";
  auto mix=renderArrangement(exampleArrangement(),440,48000,running,{0,1});
  REQUIRE(mix.frames>8192);
  for (double invalid : {1.01,-1.01,std::numeric_limits<double>::quiet_NaN(),
                         std::numeric_limits<double>::infinity()}) {
    CAPTURE(invalid);
    // Put the error after the first write, on the right channel.
    mix.samples.back()=invalid;
    app::ExportFile output;
    CHECK_FALSE(stageArrangement(mix,file,output));
    CHECK(fs::file_size(file)==3);
  }
  CHECK(fs::remove(file));
}

TEST_CASE("Changing the lineup follows a solo and respects the track limits", "[arrange]") {
  auto s=exampleArrangement();
  const auto bass=s.parts[2];
  s.solo=2;
  REQUIRE(s.addTrack(0,true));
  CHECK(s.parts[0]==s.parts[1]);
  CHECK(s.solo==3);
  REQUIRE(s.moveTrack(3,2));
  CHECK(s.solo==2);
  CHECK(s.parts[s.solo]==bass);
  REQUIRE(s.removeTrack(1));
  CHECK(s.solo==1);
  REQUIRE(s.removeTrack(1));
  CHECK(s.solo==-1);
  while (s.tracks()>1) REQUIRE(s.removeTrack(0));
  CHECK_FALSE(s.removeTrack(0));
  CHECK_FALSE(s.moveTrack(0,-1));
  while (s.tracks()<maxParts) REQUIRE(s.addTrack(0,false));
  CHECK_FALSE(s.addTrack(0,true));
  CHECK(s.valid());
}

TEST_CASE("Copying a passage preserves offbeats, works in either direction and can extend the score", "[arrange]") {
  auto s=exampleArrangement();
  s.parts[0].at(7)={65,-1,0,80,Staccato};
  const auto first=s;
  REQUIRE(s.copyBars(0,3,1,0));
  for (int i=0;i<24;++i) CHECK(s.parts[0].at(i+8)==first.parts[0].at(i));
  CHECK(s.parts[1]==first.parts[1]);
  REQUIRE(s.copyBars(1,3,0,0));
  for (int i=0;i<24;++i) CHECK(s.parts[0].at(i)==first.parts[0].at(i));
  REQUIRE(s.copyBars(0,1,63));
  CHECK(s.bars==64);
  CHECK(s.parts[0].at(511)==first.parts[0].at(7));
  CHECK(s.parts[1].at(504)==first.parts[1].at(0));
  const auto full=s;
  CHECK_FALSE(s.copyBars(0,2,maxBars-1));
  CHECK_FALSE(s.copyBars(-1,1,0));
  CHECK_FALSE(s.copyBars(0,1,1,s.tracks()));
  CHECK(s==full);
  REQUIRE(s.copyBars(0,1,maxBars-1));
  CHECK(s.bars==maxBars);
  CHECK(s.parts[0].at(2*maxBeats-1)==first.parts[0].at(7));
}

TEST_CASE("Transposing a passage moves whole chords or leaves the score untouched", "[arrange][passage]") {
  Arrangement s;
  s.parts[0].at(7)={64,-1,3};
  s.parts[0].at(9)={60,0,0,72,Accent};
  s.parts[1].at(15)={100,0,1};
  s.parts[2].voice=Voice::ModelKit;
  s.parts[2].at(8)={38};
  s.parts[3].at(16)={108};
  const auto original=s;
  CHECK_FALSE(s.transposeBars(1,1,2)); // a chord tone would exceed C8
  CHECK_FALSE(s.transposeBars(1,1,-40));
  CHECK_FALSE(s.transposeBars(1,1,std::numeric_limits<int>::max()));
  CHECK_FALSE(s.transposeBars(3,2,-1));
  CHECK_FALSE(s.transposeBars(0,1,1,s.tracks()));
  CHECK(s==original);
  REQUIRE(s.transposeBars(1,1,12,0));
  auto expected=original;
  expected.parts[0].at(9).root=72;
  CHECK(s==expected);
  REQUIRE(s.transposeBars(1,1,-2));
  expected.parts[0].at(9).root=70;
  expected.parts[1].at(15).root=98;
  CHECK(s==expected);
  CHECK(s.valid());
}

TEST_CASE("Dynamics share the time of each attack and preserve rests, styles and other parts", "[arrange][passage]") {
  Arrangement s;
  s.parts[0].at(7)={60,-1,3,88};
  s.parts[0].at(9)={60,-1,0,75,Staccato};
  s.parts[0].at(10).length=3;
  s.parts[1].at(11)={62,0,2,75,Legato};
  s.parts[2].at(11)={65};
  s.parts[2].at(15)={67};
  s.parts[3].at(16)={72};
  auto expected=s;
  CHECK_FALSE(s.rampTouch(0,1,-1,100));
  CHECK_FALSE(s.rampTouch(0,1,0,101));
  CHECK_FALSE(s.rampTouch(0,1,0,100,-2));
  CHECK_FALSE(s.rampTouch(0,0,0,100));
  CHECK(s==expected);
  REQUIRE(s.rampTouch(1,1,30,90));
  expected.parts[0].at(9).touch=30;
  expected.parts[1].at(11).touch=expected.parts[2].at(11).touch=50;
  expected.parts[2].at(15).touch=90;
  CHECK(s==expected);
  REQUIRE(s.rampTouch(1,1,100,12,2));
  expected.parts[2].at(11).touch=100;
  expected.parts[2].at(15).touch=12;
  REQUIRE(s.rampTouch(1,1,55,12,1));
  expected.parts[1].at(11).touch=55;
  CHECK(s==expected);
}

TEST_CASE("Eighth step entry keeps prepared touch, chord, style and explicit holds", "[arrange][step]") {
  Beat prepared{0,0,1,48,Accent};
  prepared.enter(62,true);
  CHECK((prepared==Beat{62,0,0,48,Accent}));
  Beat held{0,-1,3,65,Legato};
  held.enter(55,true);
  CHECK((held==Beat{55,-1,3,65,Legato}));
  Beat existing;
  existing.enter(60,false);
  CHECK(existing.length==1);
  existing.enter(64,true);
  CHECK((existing==Beat{64,-1,1}));
}

TEST_CASE("Extended arrangements preserve hidden notes and reopen dense orchestras", "[arrange][extended]") {
  const std::string path="test-extended-arrangement.mmusic";
  REQUIRE_FALSE(fs::exists(path));
  const auto roundTrip=[&](const Arrangement& score) {
    REQUIRE(saveArrangement(score,path));
    std::string header;
    std::ifstream(path)>>header;
    CHECK(header=="MMathEn-4");
    REQUIRE(openArrangement(path)==score);
  };
  Arrangement score;
  score.parts.front().at(2*maxBeats-1)={108,-1,0};
  roundTrip(score);
  score.parts.front()={Voice::DoubleReeds};
  roundTrip(score);
  score.bars=maxBars;
  score.parts.resize(maxParts);
  score.parts.back().automatic=true;
  score.parts.back().voice=Voice::Cello;
  score.parts.back().player={{"bowForceScale",1.25}};
  for (auto& p:score.parts)
    for (int t=0;t<2*maxBeats;++t) p.at(t)={100,-1,0,100,Accent};
  roundTrip(score);
  CHECK(fs::file_size(path)>512*1024);
  for (auto data:{"MMathEn-4 120 1 -1 1 0 0\n\"Grand piano\" 80 0 0 1 0\n1024 60 -1 1 77 0",
                  "MMathEn-4 120 129 -1 1 0 0\n\"Grand piano\" 80 0 0 0 0",
                  "MMathEn-2 120 1 -1 1 0 0\n\"Chamber strings\" 80 0 0 0",
                  "MMathEn-3 120 1 -1 1 0 0\n\"Mallet ensemble\" 80 0 0 0 0",
                  "MMathEn-3 120 65 -1 1 0 0\n\"Grand piano\" 80 0 0 0 0",
                  "MMathEn-3 120 1 -1 1 0 0\n\"Grand piano\" 80 0 0 1 0\n512 60 -1 1 77 0"}) {
    std::ofstream(path)<<data<<"\n";
    CHECK_FALSE(openArrangement(path));
  }
  CHECK(fs::remove(path));
}

TEST_CASE("Old four-part scores migrate without moving notes, including inactive bars", "[arrange]") {
  const std::string path="legacy-score.mmusic";
  REQUIRE_FALSE(fs::exists(path));
  auto s=exampleArrangement();
  s.bars=2;
  {
    std::ofstream out(path);
    out<<"MMathEn-1 112 2 -1\n";
    for (const auto& p:s.parts) {
      out<<'"'<<voiceName(p.voice)<<"\" "<<p.level<<" "<<p.pan<<" 0\n";
      for (int b=0;b<16;++b) {
        const auto& v=p.beats[b];
        out<<v.root<<" "<<v.chord<<" "<<v.length<<" "<<v.touch<<"\n";
      }
    }
  }
  REQUIRE(openArrangement(path)==s);
  s.hall=40;
  s.humanize=55;
  s.parts.resize(maxParts);
  s.parts.back().at(511)={61,-1,0,74,Accent};
  s.parts.front().at(450)={0,0,8,55,Tremolo};
  REQUIRE(saveArrangement(s,path));
  CHECK(openArrangement(path)==s);
  for (auto content:{"1\n512 62 -1 1 90 0", "1\n0 62 -1 1 90 5", "2\n0 62 -1 1 90 0\n0 65 -1 1 90 0"}) {
    std::ofstream(path)<<"MMathEn-2 120 1 -1 1 50 25\n\"Grand piano\" 80 0 0 "<<content<<"\n";
    CHECK_FALSE(openArrangement(path));
  }
  CHECK(fs::remove(path));
}

TEST_CASE("A selected passage starts with the held instrument and ends on the absolute beat grid", "[arrange]") {
  Arrangement s;
  s.bars=maxBars;
  s.bpm=48;
  s.parts.resize(maxParts);
  auto& part=s.parts.back();
  part.voice=Voice::Horn;
  constexpr int end=2*maxBeats;
  part.at(end-16)={57,-1,8};
  part.at(end-1)={62,-1,0};
  CHECK(part.endTick(end-16,end)==end-1);
  std::atomic<float> progress{0};
  const auto mix=renderArrangement(s,440,8000,running,{maxBars-1,maxBars},&progress);
  REQUIRE(mix.frames==40000);
  CHECK(progress.load()==1);
  CHECK(std::any_of(mix.samples.begin(),mix.samples.begin()+16000,[](double v){ return std::abs(v)>.001; }));
  CHECK(std::any_of(mix.samples.end()-8000,mix.samples.end(),[](double v){ return std::abs(v)>.001; }));
  part.muted=true;
  const auto audition=renderArrangement(s,440,8000,running,{},nullptr,{maxParts-1,end-1});
  CHECK(audition.frames==5000);
  CHECK_FALSE(renderArrangement(s,440,8000,running,{maxBars,maxBars+1}).frames);
  CHECK_FALSE(renderArrangement(s,440,8000,running,{},nullptr,{maxParts,end-1}).frames);
}

TEST_CASE("Passage controls follow the performed duration across a bar line", "[arrange]") {
  Arrangement score;
  score.bars=2;
  auto& part=score.parts.front();
  part.voice=Voice::Sine;
  const auto check=[&](int start, bool plays) {
    CAPTURE(start,score.bpm,score.humanize,part.at(start).style);
    CHECK(score.carriesInto(0,start,8)==plays);
    CHECK((renderArrangement(score,440,48000,running,{1,2}).frames!=0)==plays);
  };
  part.at(0)={62,-1,8,75,Staccato};
  check(0,false);
  part.at(0).style=Natural;
  check(0,true);
  part.at(0).style=Legato;
  check(0,true);
  part.at(7)={62,-1,4,75,Staccato};
  CHECK_FALSE(score.carriesInto(0,0,8));  // The new attack cuts off the earlier note.
  score.bpm=120;
  check(7,false);  // Release exactly on the bar line.
  score.humanize=100;
  check(7,true);   // Delayed attack and release.
  score.humanize=0;
  score.bpm=200;
  check(7,true);   // An eighth is shorter than 250 ms.
  part.at(7).length=1;
  check(7,false);  // 40% of one beat ends before the next eighth.
}

TEST_CASE("Holds, swells and delayed releases keep their position in a passage", "[arrange][passage]") {
  Arrangement s;
  s.parts.resize(1);
  s.bars=3;
  s.bpm=120;
  auto& p=s.parts.front();
  p.level=35;
  // Keep well below the limiter. Ignore the ten millisecond loop fades.
  for (const int rate : {16000,44100}) {
    const int bar=2*rate;
    for (int style : {Natural,Swell,Crescendo,Diminuendo}) {
      CAPTURE(rate,style);
      p.voice=Voice::HornWinds;
      p.at(0)={57,-1,8,80,style};
      const auto whole=renderArrangement(s,440,rate,running);
      REQUIRE(whole.frames==3u*bar);
      for (int i : {0,1}) {
        const auto passage=renderArrangement(s,440,rate,running,{i,i+1});
        REQUIRE(passage.frames==static_cast<std::size_t>(bar));
        const int edge=2*(rate/100);
        CHECK(std::equal(passage.samples.begin()+edge,passage.samples.end()-edge,
                         whole.samples.begin()+2*i*bar+edge));
      }
    }
  }
  p.at(0)={};
  p.voice=Voice::Sine;
  p.at(7)={61,-1,0};
  s.humanize=100;
  CHECK(s.carriesInto(0,7,8));
  const auto tail=renderArrangement(s,440,48000,running,{1,2});
  REQUIRE(tail.frames==96000);
  CHECK(std::all_of(tail.samples.begin()+1440,tail.samples.end(),[](double v){return v==0;}));
  s.humanize=0;
  p.at(7)={};
  p.at(0)={55,-1,8,75,Legato};
  p.at(16)={60};
  REQUIRE(s.carriesInto(0,0,16));
  const auto full=renderArrangement(s,440,16000,running);
  const auto last=renderArrangement(s,440,16000,running,{2,3});
  REQUIRE(last.frames==32000);
  REQUIRE(full.frames==96000);
  CHECK(std::equal(last.samples.begin()+320,last.samples.begin()+3200,full.samples.begin()+128320));
}

TEST_CASE("Note dynamics follow the hold and share a cache with ordinary notes", "[arrange][expression]") {
  Arrangement s;
  s.parts.resize(1);
  s.bpm=120;
  auto& p=s.parts.front();
  p.voice=Voice::Sine;
  for (int i=0;i<4;++i) p.at(8*i)={69,-1,4,75,std::array{Natural,Swell,Crescendo,Diminuendo}[i]};
  const auto mix=renderArrangement(s,440,16000,running);
  REQUIRE(mix.frames==128000);
  const auto energy=[&](int bar,int startMs) {
    const auto begin=mix.samples.begin()+bar*64000+startMs*32;
    return std::inner_product(begin,begin+3200,begin,0.);
  };
  CHECK(energy(1,1100)>.93*energy(0,1100));
  CHECK(energy(1,1100)>6*energy(1,100));
  CHECK(energy(1,1100)>6*energy(1,1700));
  CHECK(energy(2,1700)>8*energy(2,100));
  CHECK(energy(3,100)>8*energy(3,1700));
  CHECK(mix.samples==renderArrangement(s,440,16000,running).samples);
}

TEST_CASE("Vibrato settles in after the attack and bends pitch both ways", "[arrange][expression]") {
  Arrangement s;
  s.bpm=120;
  s.bars=1;
  auto& part=s.parts.front();
  part.voice=Voice::Sine;
  part.level=30;
  part.at(0)={69,-1,4,80};
  const auto plain=renderArrangement(s,440,16000,running).channel(0);
  part.at(0).style=Vibrato;
  const auto played=renderArrangement(s,440,16000,running).channel(0);
  REQUIRE(played.size()==32000);
  REQUIRE(plain.size()==played.size());
  CHECK(std::equal(played.begin(),played.begin()+1600,plain.begin()));
  // Measure complete cycles by interpolating positive zero crossings.
  double previous=0, low=440, high=440;
  for (int i=8000;i<28000;++i) {
    if (played[i-1]>=0 || played[i]<0) continue;
    const double crossing=i-played[i]/(played[i]-played[i-1]);
    if (previous) {
      const double hz=16000/(crossing-previous);
      low=std::min(low,hz);
      high=std::max(high,hz);
    }
    previous=crossing;
  }
  CHECK(low<437);
  CHECK(low>434);
  CHECK(high>443);
  CHECK(high<446);
  CHECK(played==renderArrangement(s,440,16000,running).channel(0));
  part.voice=Voice::ModelSnare;
  const auto drum=renderArrangement(s,440,16000,running);
  REQUIRE(drum.frames>0);
  part.at(0).style=Natural;
  CHECK(drum.samples==renderArrangement(s,440,16000,running).samples);
}

TEST_CASE("Tenuto carries the full note and spiccato lifts the bow early", "[arrange][expression]") {
  Arrangement s;
  s.bpm=120;
  s.bars=1;
  auto& part=s.parts.front();
  part.voice=Voice::Sine;
  part.level=30;
  for (int i=0;i<3;++i) part.at(2*i)={69,-1,1,75,std::array{Natural,Tenuto,Spiccato}[i]};
  const auto played=renderArrangement(s,440,16000,running).channel(0);
  REQUIRE(played.size()==32000);
  const auto energy=[&](int beat,int ms) {
    const auto start=played.begin()+beat*8000+ms*16;
    return std::inner_product(start,start+320,start,0.);
  };
  CHECK(energy(1,400)>1.1*energy(0,400));
  CHECK(energy(2,30)>energy(0,30));
  CHECK(energy(2,30)>3*energy(2,110));
  CHECK(energy(2,150)==0);
}

TEST_CASE("Rolled chords start on the requested edge and finish together", "[arrange][expression]") {
  Arrangement s;
  s.parts.resize(1);
  s.bpm=120; s.bars=1;
  auto& p=s.parts.front();
  p.voice=Voice::Harp;
  auto& cell=p.at(0);
  cell={60,0,1,70};
  const auto plain=renderArrangement(s,440,24000,running);
  for (int style : {RollUp,RollDown}) {
    cell.style=style;
    const auto rolled=renderArrangement(s,440,24000,running);
    REQUIRE(rolled.frames==48000);
    CHECK(plain.samples!=rolled.samples);
    const int pitch=style==RollUp ? 60 : 67;
    const auto lead=performanceNote({pitch},440,24000,{Voice::Harp,.7f},12000,0);
    REQUIRE(lead.frames>500);
    const double gain=.80*std::sqrt(.5/3);
    double error=0, peak=0;
    for (int i=0;i<500;++i) {
      error=std::max(error,std::abs(rolled.samples[2*i]-gain*lead.samples[i]));
      peak=std::max(peak,std::abs(rolled.samples[2*i]));
    }
    CHECK(peak>.001);
    CHECK(error<1e-7);
    CHECK(std::all_of(rolled.samples.begin()+24000,rolled.samples.end(),[](double v){return v==0;}));
  }
}

TEST_CASE("Passage style edits preserve rests, neighboring bars and older score formats", "[arrange][passage]") {
  Arrangement s;
  s.parts[0].at(7)={60,0,1,70,Accent};
  s.parts[0].at(8)={60,0,1,70,Accent};
  s.parts[0].at(9)={62,-1,1,45,Legato};
  s.parts[0].at(10).touch=25;
  s.parts[1].at(15)={64,1,2};
  auto expected=s;
  CHECK_FALSE(s.setStyle(0,1,-1));
  CHECK_FALSE(s.setStyle(3,2,RollUp));
  CHECK_FALSE(s.setStyle(0,1,Swell,4));
  CHECK_FALSE(s.setStyle(1,2,int(std::size(styles))));
  REQUIRE(s.setStyle(1,1,RollDown));
  expected.parts[0].at(8).style=expected.parts[1].at(15).style=RollDown;
  CHECK(s==expected);
  REQUIRE(s.setStyle(1,1,Swell,0));
  expected.parts[0].at(8).style=expected.parts[0].at(9).style=Swell;
  CHECK(s==expected);
  const std::string file="test-expressive-passage.mmusic";
  REQUIRE_FALSE(fs::exists(file));
  auto check=[&](const char* format) {
    REQUIRE(saveArrangement(s,file));
    std::string version;
    std::ifstream(file)>>version;
    CHECK(version==format);
    CHECK(openArrangement(file)==s);
  };
  s.bars=1;
  check("MMathEn-5"); // hidden expressive attacks
  s.bars=4;
  REQUIRE(s.setStyle(1,1,Natural));
  check("MMathEn-2");
  s.parts[0].voice=Voice::FluteHarp;
  check("MMathEn-5");
  for (auto header : {"MMathEn-4","MMathEn-5"}) {
    const int invalid=header==std::string("MMathEn-4") ? int(Swell) : int(std::size(styles));
    std::ofstream(file)<<header<<" 120 1 -1 1 0 0\n\"Grand piano\" 80 0 0 1 0\n1 60 -1 4 90 "<<invalid<<"\n";
    CHECK_FALSE(openArrangement(file));
  }
  CHECK(fs::remove(file));
}

TEST_CASE("Tempo changes move the whole ensemble and its playback cursor together", "[arrange][tempo]") {
  Arrangement s;
  s.bpm=120;
  s.bars=3;
  auto& p=s.parts[0];
  p.voice=Voice::Sine;
  p.at(8)={69,-1,4};
  p.at(16)={60,-1,2};
  REQUIRE(s.shapeTempo(1,1,60,60));
  for (int rate : {8000,44100,48000}) {
    const BeatGrid timing(s,rate);
    CHECK(timing.frame[8]==2*rate);
    CHECK(timing.frame[16]==6*rate);
    CHECK(timing.frame[24]==8*rate);
    CHECK(timing.tickAt(0,24,0.)==0);
    CHECK(timing.tickAt(0,24,.5)==12);
    CHECK(timing.tickAt(8,24,.5)==14);
    CHECK(timing.tickAt(8,24,1.)==23);
    const auto full=renderArrangement(s,440,rate,running);
    REQUIRE(full.frames==std::size_t(8*rate));
    const auto range=renderArrangement(s,440,rate,running,{1,2});
    REQUIRE(range.frames==std::size_t(4*rate));
    CHECK(std::equal(range.samples.begin()+rate/10,range.samples.end()-rate/10,
                     full.samples.begin()+4*rate+rate/10));
    const auto hit=renderArrangement(s,440,rate,running,{},nullptr,{0,8});
    CHECK(hit.frames==range.frames);
  }
  const BeatGrid playing(s,48000);
  REQUIRE(s.shapeTempo(0,3,112,66));
  CHECK(playing.tempo[playing.tickAt(0,24,.5)]==60);
  CHECK(playing.tempo[0]==120);
  CHECK(s.bpmAt(0)==112);
  CHECK(s.bpmAt(23)==66);
  double seconds=0;
  for (int t=0;t<24;++t) {
    if (t) CHECK(s.bpmAt(t)<=s.bpmAt(t-1));
    seconds+=30./s.bpmAt(t);
  }
  CHECK(BeatGrid(s,44100).frame[24]==std::lround(44100*seconds));
  CHECK(renderArrangement(s,440,44100,running).frames==std::size_t(std::lround(44100*seconds)));
}

TEST_CASE("Swing moves the offbeat and cursor while keeping every downbeat in place", "[arrange][tempo]") {
  Arrangement s;
  CHECK(s.swing==50);
  s.bpm=137;
  s.bars=maxBars;
  const BeatGrid straight(s,44100);
  s.swing=75;
  const BeatGrid swung(s,44100);
  for (int t=0;t<8*maxBars;t+=2) {
    CHECK(swung.frame[t+1]>straight.frame[t+1]);
    CHECK(swung.frame[t+1]<swung.frame[t+2]);
    CHECK(swung.frame[t+2]==straight.frame[t+2]);
  }

  s.bars=2;
  s.bpm=120;
  auto& p=s.parts.front();
  p.voice=Voice::Sine;
  p.at(9)={69,-1,0};
  for (int swing:{50,60,75}) {
    CAPTURE(swing);
    s.swing=swing;
    const BeatGrid grid(s,16000);
    const int delay=80*swing; // One beat is 8000 frames.
    CHECK(grid.frame[9]==32000+delay);
    CHECK(grid.tickAt(8,16,(delay-1)/32000.)==8);
    CHECK(grid.tickAt(8,16,delay/32000.)==9);
    CHECK(grid.tickAt(8,16,.25)==10);
    const auto heard=renderArrangement(s,440,16000,running,{},nullptr,{0,9});
    CHECK(heard.frames==std::size_t(8000-delay));
    const auto range=renderArrangement(s,440,16000,running,{1,2});
    REQUIRE(range.frames==32000);
    const auto onset=range.samples.begin()+2*delay;
    CHECK(std::all_of(range.samples.begin(),onset,[](double x){return x==0;}));
    CHECK(std::any_of(onset,onset+320,[](double x){return x!=0;}));
    CHECK(std::all_of(range.samples.begin()+16000,range.samples.end(),[](double x){return x==0;}));
  }
}

TEST_CASE("Swing borrows time from the second eighth even at abrupt tempo changes", "[arrange][tempo]") {
  Arrangement s;
  s.swing=75;
  s.tempo[0]=s.tempo[3]=48;
  s.tempo[1]=s.tempo[2]=200;
  const BeatGrid grid(s,16000);
  // Straight eighths here last 10000 and 2400 frames, then the reverse.
  CHECK(grid.frame[1]==11200);
  CHECK(grid.frame[2]==12400);
  CHECK(grid.frame[3]==19800);
  CHECK(grid.frame[4]==24800);
  s.parts[0].voice=Voice::Sine;
  s.parts[0].at(1)={60,-1,0};
  CHECK(renderArrangement(s,440,16000,running,{},nullptr,{0,1}).frames==1200);
}

TEST_CASE("Legato can reach across a short swung eighth into a rehearsal range", "[arrange][tempo][passage]") {
  Arrangement s;
  s.bars=4;
  s.bpm=200;
  s.humanize=100;
  auto& p=s.parts.front();
  p.voice=Voice::Sine;
  p.level=35;
  // The first note starts 15 ms late and adds a 100 ms legato release.
  // The following staccato ends before bar 4, leaving only that release.
  p.at(7)={58,-1,8,75,Legato};
  p.at(23)={61,-1,0,75,Staccato};
  for (int swing:{66,75}) {
    CAPTURE(swing);
    s.swing=swing;
    CHECK(s.carriesInto(0,7,24));
    CHECK_FALSE(s.carriesInto(0,23,24));
    const auto full=renderArrangement(s,440,16000,running);
    const auto last=renderArrangement(s,440,16000,running,{3,4});
    REQUIRE(full.frames==76800);
    REQUIRE(last.frames==19200);
    // Ignore the ten millisecond fade at the start of the range.
    CHECK(std::equal(last.samples.begin()+320,last.samples.end(),full.samples.begin()+2*57600+320));
  }
}

TEST_CASE("Tempo edits copy only with the full score and survive hidden bars", "[arrange][tempo]") {
  const std::string path="test-shape-tempo.mmusic";
  REQUIRE_FALSE(fs::exists(path));
  Arrangement s;
  s.bpm=105;
  REQUIRE(s.shapeTempo(0,2,80,140));
  const auto original=s;
  CHECK_FALSE(s.shapeTempo(-1,1,90,124));
  CHECK_FALSE(s.shapeTempo(0,1,0,124));
  CHECK_FALSE(s.shapeTempo(1,0,48,200));
  CHECK_FALSE(s.shapeTempo(0,4,95,201));
  CHECK_FALSE(s.shapeTempo(3,2,95,123));
  CHECK(s==original);
  REQUIRE(s.copyBars(0,2,1,1));
  CHECK(s.tempo==original.tempo);
  REQUIRE(s.copyBars(0,2,1));
  for (int i=0;i<16;++i) CHECK(s.tempo[i+8]==original.tempo[i]);
  REQUIRE(s.shapeTempo(0,1,0,0));
  CHECK(s.bpmAt(3)==105);
  s.bars=1;
  auto roundTrip=[&](const char* expected) {
    REQUIRE(saveArrangement(s,path));
    std::string name;
    std::ifstream(path)>>name;
    CHECK(name==expected);
    CHECK(openArrangement(path)==s);
  };
  roundTrip("MMathEn-6");
  s.bars=4;
  REQUIRE(s.shapeTempo(0,4,0,0));
  roundTrip("MMathEn-2");
  s.parts.front().voice=Voice::FluteHarp;
  s.parts.back().at(8)={52,-1,2,70,LetRing};
  roundTrip("MMathEn-6");
  s.parts.back().at(8)={};
  roundTrip("MMathEn-5");
  for (auto v:{Voice::FeltPiano,Voice::MutedStrings,Voice::MutedTrumpet,Voice::DampedHarp}) {
    s.parts.back().voice=v;
    roundTrip("MMathEn-6");
  }
  s.tempo.back()=201;
  CHECK_FALSE(s.valid());
  CHECK_FALSE(saveArrangement(s,path));
  for (const auto* marks:{"-1","1025","1 12 47","1 1024 85","1 0 201","1 -1 105","2 2 68 2 75","1 3"}) {
    std::ofstream(path)<<"MMathEn-6 120 1 -1 1 0 0\n"<<marks<<"\n\"Grand piano\" 80 0 0 0 0\n";
    CHECK_FALSE(openArrangement(path));
  }
  std::ofstream(path)<<"MMathEn-5 120 1 -1 1 0 0\n\"Muted strings\" 80 0 0 0 0\n";
  CHECK_FALSE(openArrangement(path));
  std::ofstream(path)<<"MMathEn-5 120 1 -1 1 0 0\n\"Flute and harp\" 80 0 0 1 0\n0 60 -1 2 75 "<<LetRing<<"\n";
  CHECK_FALSE(openArrangement(path));
  CHECK(fs::remove(path));
}

TEST_CASE("Only scores using swing, new players or new strokes need version seven", "[arrange][swing]") {
  const std::string path="test-swing-players.mmusic";
  REQUIRE_FALSE(fs::exists(path));
  Arrangement s;
  auto roundTrip=[&](const char* expected) {
    REQUIRE(saveArrangement(s,path));
    std::string name;
    std::ifstream(path)>>name;
    CHECK(name==expected);
    CHECK(openArrangement(path)==s);
  };
  s.swing=67;
  roundTrip("MMathEn-7");
  s.swing=50;
  s.tempo[1]=103;
  s.parts.front().voice=Voice::FeltPiano;
  s.parts.front().at(0)={69,-1,1,75,Swell};
  roundTrip("MMathEn-6");
  for (auto style:{Vibrato,Tenuto,Spiccato}) {
    s.parts.back().at(2*maxBeats-1).style=style;
    roundTrip("MMathEn-7");
  }
  s.parts.back().at(2*maxBeats-1)={};
  for (auto voice:{Voice::ViolinDuo,Voice::CelloChoir,Voice::FluteDuo,Voice::HornChoir}) {
    s.parts.back().voice=voice;
    roundTrip("MMathEn-7");
  }
  for (int value:{49,76}) {
    s.swing=value;
    CHECK_FALSE(s.valid());
    CHECK_FALSE(saveArrangement(s,path));
    std::ofstream(path)<<"MMathEn-7 120 1 -1 1 0 0 "<<value<<"\n0\n\"Grand piano\" 80 0 0 0 0\n";
    CHECK_FALSE(openArrangement(path));
  }
  for (auto data:{"\"Violin duo\" 80 0 0 0 0","\"Grand piano\" 80 0 0 1 0\n0 60 -1 1 75 13"}) {
    std::ofstream(path)<<"MMathEn-6 120 1 -1 1 0 0\n0\n"<<data<<"\n";
    CHECK_FALSE(openArrangement(path));
  }
  CHECK(fs::remove(path));
}

TEST_CASE("Hear preserves the same snare attack anywhere on the beat grid", "[arrange][expression]") {
  Arrangement s;
  s.bpm=120;
  auto& p=s.parts.front();
  p.voice=Voice::ModelSnare;
  p.at(0)=p.at(2)={60,-1,0};
  const auto first=renderArrangement(s,440,16000,running,{},nullptr,{0,0});
  const auto later=renderArrangement(s,440,16000,running,{},nullptr,{0,2});
  REQUIRE(first.frames==4000);
  CHECK(later.samples==first.samples);
}

TEST_CASE("Hear includes legato and delayed releases without playing the next note", "[arrange][expression]") {
  Arrangement s;
  s.bpm=120;
  s.bars=1;
  auto& p=s.parts.front();
  p.voice=Voice::Sine;
  p.at(0)={73,-1,1,75,Legato};
  p.at(2)={62,-1,1};
  const auto hear=[&](int tick){return renderArrangement(s,440,16000,running,{},nullptr,{0,tick});};
  const auto connected=hear(0);
  REQUIRE(connected.frames==9600); // One beat plus 100 ms of overlap.
  CHECK(std::any_of(connected.samples.begin()+16000,connected.samples.end(),
                    [](double v){return std::abs(v)>.001;}));
  p.at(2).root=67;
  CHECK(hear(0).samples==connected.samples);
  p.at(0).style=Natural;
  s.humanize=100;
  CHECK(hear(0).frames==8240); // MIDI 73 at tick zero gets the full 15 ms delay.
  p.at(6)={60,-1,1};
  CHECK(hear(6).frames==8000); // The final release still stops at the score boundary.
  CHECK(renderArrangement(s,440,16000,running).frames==32000);
}

TEST_CASE("Let ring overlaps the next attack but Hear isolates a single note", "[arrange][expression]") {
  Arrangement s;
  s.bpm=120;
  s.bars=2;
  auto& p=s.parts[0];
  p.voice=Voice::FeltPiano;
  p.at(6)={53,0,3,70,LetRing};
  const auto isolated=renderArrangement(s,440,16000,running,{},nullptr,{0,6});
  REQUIRE(isolated.frames==24000);
  p.at(7)={65,-1,0,85,Staccato};
  CHECK(p.endTick(6,16)==12);
  CHECK(s.carriesInto(0,6,8));
  const auto heard=renderArrangement(s,440,16000,running,{},nullptr,{0,6});
  CHECK(heard.samples==isolated.samples);
  const auto full=renderArrangement(s,440,16000,running);
  const auto range=renderArrangement(s,440,16000,running,{1,2});
  REQUIRE(full.frames==64000);
  REQUIRE(range.frames==32000);
  CHECK(std::equal(range.samples.begin()+320,range.samples.end(),full.samples.begin()+64320));
  p.at(6).style=Natural;
  CHECK_FALSE(s.carriesInto(0,6,8));
  CHECK_FALSE(renderArrangement(s,440,16000,running,{1,2}).frames);
}

TEST_CASE("Breath leaves room and Marcato separates a strong attack from the next note", "[arrange][expression]") {
  Arrangement s;
  s.bpm=120;
  s.bars=1;
  auto& p=s.parts[0];
  p.voice=Voice::MutedTrumpet;
  const auto line=[&](int style) {
    p.at(0)={64,-1,2,56,style};
    return renderArrangement(s,440,16000,running).samples;
  };
  const auto natural=line(Natural), breath=line(Breath), mark=line(Marcato);
  REQUIRE(natural.size()==64000);
  REQUIRE(mark.size()==natural.size());
  REQUIRE(breath.size()==natural.size());
  const auto energy=[](const auto& v,int a,int b) {
    return std::inner_product(v.begin()+2*a,v.begin()+2*b,v.begin()+2*a,0.);
  };
  CHECK(energy(natural,14000,15400)>1e-6);
  CHECK(energy(breath,13800,16000)==0);
  CHECK(energy(breath,4400,6000)==energy(natural,4400,6000));
  CHECK(energy(mark,12800,16000)==0);
  CHECK(energy(mark,200,1550)>energy(natural,200,1550));
}

TEST_CASE("Rehearsal ranges retain reflections and reject expired holds", "[arrange][passage]") {
  Arrangement s;
  s.bpm=120;
  s.bars=3;
  s.hall=60;
  auto& p=s.parts[0];
  p.voice=Voice::Sine;
  p.at(7)={62,-1,0,60};
  const BeatGrid grid(s,16000);
  CHECK_FALSE(grid.carriesInto(s,0,7,8));
  CHECK(grid.carriesInto(s,0,7,8,true));
  const auto full=renderArrangement(s,440,16000,running);
  const auto wet=renderArrangement(s,440,16000,running,{1,2});
  REQUIRE(full.frames==96000);
  REQUIRE(wet.frames==32000);
  CHECK(std::equal(wet.samples.begin()+320,wet.samples.end()-320,full.samples.begin()+64320));
  CHECK(std::any_of(wet.samples.begin(),wet.samples.end(),[](double x){return std::abs(x)>.0001;}));
  CHECK_FALSE(renderArrangement(s,440,16000,running,{2,3}).frames);
  s.hall=0;
  CHECK_FALSE(renderArrangement(s,440,16000,running,{1,2}).frames);
  s.bpm=48;
  p.at(7)={};
  p.at(0)={60,-1,8};
  for (auto v:{Voice::ModelKit,Voice::ModelSnare,Voice::ModelSleigh,Voice::ModelHarp,Voice::DampedHarp}) {
    p.voice=v;
    CHECK_FALSE(s.carriesInto(0,0,8));
  }
  p.at(0).style=Tremolo;
  CHECK(s.carriesInto(0,0,8));
  for (auto voice:{Voice::FeltPiano,Voice::ModelCelesta,Voice::ModelGlockenspiel}) {
    const bool piano=voice==Voice::FeltPiano;
    s.bpm=piano ? 80 : 120;
    p.voice=voice;
    p.at(0)={piano ? 60 : 72,-1,8,75,LetRing};
    CHECK(s.carriesInto(0,0,2));
    CHECK_FALSE(s.carriesInto(0,0,8));
    CHECK_FALSE(renderArrangement(s,440,16000,running,{1,2}).frames);
  }
}

TEST_CASE("Auto piano stops marking held notes when the recording ends", "[arrange][auto][passage]") {
  Arrangement s;
  s.bpm=48;
  s.bars=2;
  auto& p=s.parts.front();
  p.automatic=true;
  p.at(0)={96,-1,8}; // C7 uses a 2.35 second recording. Bar 2 starts at 5 seconds.
  CHECK(s.carriesInto(0,0,2));
  CHECK_FALSE(s.carriesInto(0,0,4));
  CHECK_FALSE(s.carriesInto(0,0,8));
  CHECK_FALSE(renderArrangement(s,440,16000,running,{1,2}).frames);
}

TEST_CASE("Articulations change the performance and reverberation decays in the rests", "[arrange]") {
  Arrangement s;
  s.bars=1;
  s.bpm=120;
  s.parts[0].voice=Voice::Mandolin;
  auto& note=s.parts[0].at(1);
  note={62,-1,2,70,Staccato};
  auto render=[&]{return renderArrangement(s,440,16000,running).samples;};
  const auto shortNote=render();
  REQUIRE(shortNote.size()==64000);
  CHECK(std::all_of(shortNote.begin()+16000,shortNote.end(),[](double v){return v==0;}));
  note.style=Tremolo;
  const auto roll=render();
  REQUIRE(roll.size()==shortNote.size());
  CHECK(std::any_of(roll.begin()+33000,roll.begin()+38000,[](double v){return std::abs(v)>.001;}));
  s.humanize=50;
  const auto varied=render();
  CHECK(varied!=roll);
  CHECK(varied==render());
  s.hall=50;
  const auto room=render();
  REQUIRE(room.size()==shortNote.size());
  CHECK(std::any_of(room.begin()+42000,room.end(),[](double v){return std::abs(v)>.0001;}));
  CHECK(room.back()==0);
  auto work=symphony();
  REQUIRE(work.valid());
  CHECK(work.tracks()==20);
  CHECK(work.bars==24);
  for (const auto& p:work.parts) {
    bool active=false;
    for (int i=0;i<work.bars*8;++i) active|=p.at(i).root!=0;
    CHECK(active);
  }
}
TEST_CASE("Mixed scores preserve player snapshots and sampled voices", "[arrange][models]") {
  const std::string file="test-model-score.mmusic";
  REQUIRE_FALSE(fs::exists(file));
  auto score=exampleArrangement();
  score.bars=1;
  REQUIRE(saveArrangement(score,file));
  std::string version;
  REQUIRE(std::ifstream(file)>>version);
  CHECK(version=="MMathEn-2");
  score.parts[1].voice=Voice::ModelViolin;
  const auto builtIn=renderArrangement(score,440,24000,running);
  REQUIRE(builtIn.frames>0);
  score.parts[1].player={{"bowForceScale",1.2345678901234567}};
  REQUIRE(score.valid());
  REQUIRE(saveArrangement(score,file));
  REQUIRE(std::ifstream(file)>>version);
  CHECK(version=="MMathEn-3");
  auto loaded=openArrangement(file);
  REQUIRE(loaded==score);
  const auto actual=renderArrangement(*loaded,440,24000,running);
  REQUIRE(actual.frames==builtIn.frames);
  CHECK(actual.samples!=builtIn.samples);
  CHECK(actual.samples==renderArrangement(score,440,24000,running).samples);
  score.parts[1].voice=Voice::Mandolin;
  CHECK_FALSE(score.valid());
  for (const auto* fields : {"-1","129","1 unknown 0","1 bowForceScale 99",
                             "1 bowForceScale nan","2 bowForceScale 1 bowForceScale 1"}) {
    std::ofstream(file)<<"MMathEn-3 120 1 -1 1 0 0\n\"Model violin\" 80 0 0 0 "<<fields<<"\n";
    CHECK_FALSE(openArrangement(file));
  }
  CHECK(fs::remove(file));
}

TEST_CASE("A modeled player and a recording share the beat grid and retain independent levels", "[arrange][models]") {
  Arrangement score;
  score.bars=1;
  score.bpm=120;
  score.parts.resize(2);
  score.parts[0]={Voice::Violin,65,-100};
  score.parts[1]={Voice::ModelViolin,65,100};
  score.parts[1].player={{"bowForceScale",1.25}};
  for (auto& part:score.parts) part.at(1)={67,-1,1};
  auto render=[&]{ return renderArrangement(score,440,48000,running); };
  const auto together=render();
  REQUIRE(together.frames==96000);
  const auto recorded=together.channel(0), modeledPart=together.channel(1);
  CHECK(recorded!=modeledPart);
  for (int t=0;t<2;++t) {
    CAPTURE(t);
    score.solo=t;
    const auto solo=render();
    REQUIRE(solo.frames==together.frames);
    const auto sounding=solo.channel(t), silent=solo.channel(1-t);
    CHECK(sounding==together.channel(t));
    CHECK(std::all_of(silent.begin(),silent.end(),[](double x){return x==0;}));
    CHECK(std::all_of(sounding.begin(),sounding.begin()+12000,[](double x){return x==0;}));
    CHECK(std::any_of(sounding.begin()+12000,sounding.begin()+36000,[](double x){return std::abs(x)>.005;}));
    CHECK(std::all_of(sounding.begin()+36000,sounding.end(),[](double x){return x==0;}));
  }
  score.solo=-1;
  score.parts[1].player.clear();
  const auto reset=render();
  REQUIRE(reset.frames==together.frames);
  CHECK(reset.channel(0)==recorded);
  CHECK(reset.channel(1)!=modeledPart);
}

TEST_CASE("A full mixed orchestra peaks safely on the final eighth of the longest score", "[arrange][models]") {
  Arrangement score;
  score.bars=maxBars;
  score.parts.resize(maxParts);
  score.bpm=120;
  for (int i=0;i<score.tracks();++i) {
    auto& part=score.parts[i];
    part={i%2 ? Voice::ModelHarp : Voice::Mandolin,100,i%2 ? 100 : -100};
    part.at(2*maxBeats-1)={67,-1,0,100,Accent};
  }
  const auto mix=renderArrangement(score,440,48000,running,{maxBars-1,maxBars});
  REQUIRE(mix.frames==96000);
  double peak=0;
  for (int channel=0;channel<2;++channel) {
    const auto samples=mix.channel(channel);
    const auto start=samples.end()-12000;
    CHECK(std::all_of(samples.begin(),start,[](double v){return v==0;}));
    CHECK(std::all_of(start,samples.end(),[](double v){return std::isfinite(v);}));
    CHECK(std::any_of(start,samples.end(),[](double v){return std::abs(v)>.01;}));
    for (auto i=start;i!=samples.end();++i) peak=std::max(peak,std::abs(*i));
    CHECK(samples.back()==0);
  }
  CHECK(std::abs(peak-.8)<1e-12);
}
TEST_CASE("Automatic parts save their source and keep the editable player in a mixed score", "[arrange][models][auto]") {
  const std::string file="test-automatic-track.mmusic";
  REQUIRE_FALSE(fs::exists(file));
  Arrangement score;
  score.parts.resize(3);
  score.bars=1;
  auto& first=score.parts[0];
  first.voice=Voice::Violin;
  first.automatic=true;
  first.player={{"bowForceScale",1.25}};
  first.beats[0]={55,-1,1,66};
  first.beats[1]={60,-1,1,74};
  score.parts[1].voice=Voice::MandolinA50;
  score.parts[1].beats[2]={62,-1,1,65};
  score.parts[2].voice=Voice::ModelKit;
  score.parts[2].beats[3]={60,-1,1,80};
  REQUIRE(score.valid());
  const auto mix=renderArrangement(score,440,24000,running);
  REQUIRE(mix.frames>0);
  REQUIRE(saveArrangement(score,file));
  const auto again=openArrangement(file);
  REQUIRE(again==score);
  CHECK(renderArrangement(*again,440,24000,running).samples==mix.samples);
  // Auto and Recording retain custom controls for the next switch to Player.
  first.player.clear();
  CHECK(renderArrangement(score,440,24000,running).samples==mix.samples);
  first.automatic=false;
  CHECK(renderArrangement(score,440,24000,running).samples!=mix.samples);
  first.automatic=true;
  first.voice=Voice::ModelViolin;
  CHECK_FALSE(score.valid());
  for (const char* bad : {"Auto Mandolin", "Auto Model violin", "Auto Pure tone", "Auto Auto Flute"}) {
    std::ofstream(file)<<"MMathEn-3 120 1 -1 1 0 0\n\""<<bad<<"\" 80 0 0 0 0\n";
    CHECK_FALSE(openArrangement(file));
  }
  CHECK(fs::remove(file));
}

TEST_CASE("A phrase can peak or dip on a shared interior attack", "[arrange][phrase]") {
  Arrangement score;
  score.parts.resize(2);
  auto& a=score.parts[0];
  auto& b=score.parts[1];
  for (int t:{0,1,3,7,8}) a.at(t)={63};
  for (int t:{3,4}) b.at(t)={55};
  REQUIRE(score.rampTouch(0,1,30,50,-1,90));
  CHECK(a.at(0).touch==30);
  CHECK(a.at(1).touch==50);
  CHECK(a.at(3).touch==90);
  CHECK(b.at(3).touch==90);
  CHECK(b.at(4).touch==80);
  CHECK(a.at(7).touch==50);
  CHECK(a.at(8).touch==75);
  CHECK(b.at(2)==Beat{});
  REQUIRE(score.rampTouch(0,1,80,70,0,20));
  CHECK(a.at(3).touch==20);
  CHECK(b.at(3).touch==90);
  REQUIRE(score.rampTouch(0,1,45,65,1,100));
  CHECK(b.at(3).touch==45);
  CHECK(b.at(4).touch==65);
  auto copy=score;
  CHECK_FALSE(score.rampTouch(0,1,80,70,0,101));
  CHECK(score==copy);
}

TEST_CASE("Single-note ornaments respect the instrument and the written approach", "[arrange][phrase]") {
  Arrangement score;
  score.parts.resize(1);
  auto& p=score.parts[0];
  p.at(0)={57};
  p.at(2)={69};
  CHECK(p.approachPitch(2,Portamento)==57);
  CHECK(p.approachPitch(2,GraceUp)==68);
  CHECK(p.approachPitch(2,GraceDown)==70);
  p.at(0).root=56;
  CHECK_FALSE(p.acceptsStyle(2,Portamento));
  p.at(0)={64,-1,0};
  CHECK_FALSE(p.acceptsStyle(2,Portamento));
  p.at(0).length=1;
  for (int style:{Breath,Staccato,Spiccato,Marcato}) {
    p.at(0).style=style;
    CHECK_FALSE(p.acceptsStyle(2,Portamento));
  }
  p.at(4)={69,0};
  p.at(6)={21};
  p.at(7)={108};
  REQUIRE(score.setStyle(0,1,GraceUp));
  CHECK(p.at(4).style==Natural);
  CHECK(p.at(6).style==Natural);
  CHECK(p.at(7).style==GraceUp);
  CHECK_FALSE(p.acceptsStyle(7,GraceDown));
  p.voice=Voice::ModelKit;
  CHECK_FALSE(p.acceptsStyle(2,GraceDown));
  CHECK_FALSE(p.acceptsStyle(2,Portamento));
}

TEST_CASE("Grace notes and slides approach the target and resolve on time", "[arrange][phrase]") {
  Arrangement score;
  score.bars=2;
  score.bpm=120;
  score.parts.resize(1);
  auto& p=score.parts[0];
  p.voice=Voice::Sine;
  p.at(2)={69,-1,1,75,GraceUp};
  p.at(4)={69,-1,1,75,GraceDown};
  p.at(6)={57};
  p.at(8)={69,-1,1,75,Portamento};
  p.at(10)={81};
  p.at(12)=p.at(8);
  constexpr int rate=24000;
  const auto mix=renderArrangement(score,440,rate,running).channel(0);
  REQUIRE(mix.size()==4*rate);
  auto crossings=[&](int tick,int ms) {
    int n=0;
    for (int i=tick*(rate/4)+ms*24;i<tick*(rate/4)+(ms+40)*24;++i)
      n+=mix[i-1]<=0 && mix[i]>0;
    return n;
  };
  CHECK(crossings(2,5)<crossings(4,5));
  CHECK(crossings(8,5)<13);
  CHECK(crossings(12,5)>26);
  for (int tick:{2,4,8,12}) {
    CAPTURE(tick);
    CHECK(crossings(tick,250)>=17);
    CHECK(crossings(tick,250)<=18);
    auto one=renderArrangement(score,440,rate,running,{},nullptr,{0,tick}).channel(0);
    REQUIRE(one.size()==rate/2);
    CHECK(std::equal(one.begin()+rate/100,one.end()-rate/100,mix.begin()+tick*(rate/4)+rate/100));
  }
  auto second=renderArrangement(score,440,rate,running,{1,2}).channel(0);
  REQUIRE(second.size()==rate*2);
  CHECK(std::equal(second.begin()+rate/100,second.end(),mix.begin()+rate*2+rate/100));
  p.at(6).style=Breath;
  const auto plain=renderArrangement(score,440,rate,running,{},nullptr,{0,8});
  p.at(8).style=Natural;
  CHECK(plain.samples==renderArrangement(score,440,rate,running,{},nullptr,{0,8}).samples);
}

TEST_CASE("A grace note beyond Nyquist cannot extend a pluck in the grid", "[arrange][phrase]") {
  Arrangement score;
  score.parts.resize(1);
  score.bars=1;
  score.bpm=200;
  auto& p=score.parts[0];
  p.voice=Voice::ModelPizzBass;
  p.at(0)={107,-1,1,50,GraceDown};
  // The short pluck expires before the next eighth. A grace note would
  // delay it by 60 ms, but C8 cannot be rendered at 8 kHz.
  CHECK_FALSE(BeatGrid(score,8000).carriesInto(score,0,0,1));
  CHECK(BeatGrid(score,24000).carriesInto(score,0,0,1));
  const auto sound=renderArrangement(score,440,8000,running);
  REQUIRE(sound.frames==9600);
  p.at(0).style=Natural;
  CHECK(sound.samples==renderArrangement(score,440,8000,running).samples);
}

TEST_CASE("Humanized releases match the recorded take and Auto lead across a bar", "[arrange][phrase]") {
  Arrangement score;
  score.parts.resize(1);
  score.bars=2;
  score.humanize=25;
  auto& part=score.parts[0];
  SECTION("The ukulele skips the opening frames of take five") {
    score.bpm=86;
    part.voice=Voice::Ukulele;
    part.at(3)={81,-1,8,75,GraceUp};
    CHECK_FALSE(score.carriesInto(0,3,8));
    CHECK_FALSE(renderArrangement(score,440,48000,running,{1,2}).frames);
    score.bpm=87;
    CHECK(score.carriesInto(0,3,8));
    CHECK(renderArrangement(score,440,48000,running,{1,2}).frames);
  }
  SECTION("A grace note shortens the requested Auto piano sustain") {
    score.bpm=151;
    part.automatic=true;
    part.at(0)={72,-1,4,75,GraceUp};
    CHECK_FALSE(score.carriesInto(0,0,8));
    CHECK_FALSE(renderArrangement(score,440,48000,running,{1,2}).frames);
    part.at(0).style=Natural;
    CHECK(score.carriesInto(0,0,8));
    CHECK(renderArrangement(score,440,48000,running,{1,2}).frames);
  }
}

TEST_CASE("The longest descending slide and legato hold have room to resolve", "[arrange][phrase]") {
  Arrangement score;
  score.parts.resize(1);
  score.bars=3;
  score.bpm=48;
  auto& p=score.parts[0];
  p.voice=Voice::Sine;
  p.at(0)={81};
  p.at(2)={69,-1,8,75,Portamento};
  p.at(18)={65};
  for (int style:{Portamento,Legato}) {
    p.at(2).style=style;
    const auto note=renderArrangement(score,440,8000,running,{},nullptr,{0,2});
    REQUIRE(note.frames==(style==Legato ? 80800 : 80000));
    CHECK(std::any_of(note.samples.end()-600,note.samples.end(),
                      [](double x){ return std::abs(x)>.001; }));
    CHECK(score.carriesInto(0,2,18)==(style==Legato));
  }
}

TEST_CASE("Version eight preserves new voices and styles including hidden notes", "[arrange][phrase]") {
  const std::string file="test-wind-version.mmusic";
  REQUIRE_FALSE(fs::exists(file));
  Arrangement score;
  score.bars=1;
  auto& p=score.parts[0];
  for (auto v:{Voice::AltoFlute,Voice::EnglishHorn,Voice::BassClarinet,Voice::Contrabassoon,Voice::Flute}) {
    for (int style:{Natural,GraceUp,GraceDown,Portamento}) {
      CAPTURE(v,style);
      p.voice=v;
      p.at(17)={61,-1,1,60,style};
      REQUIRE(saveArrangement(score,file));
      REQUIRE(openArrangement(file)==score);
      if (v==Voice::Flute && style==Natural) continue;
      std::ifstream in(file);
      std::string data{std::istreambuf_iterator<char>(in),{}};
      in.close();
      REQUIRE(data.starts_with("MMathEn-8 "));
      data[8]='7';
      std::ofstream(file)<<data;
      CHECK_FALSE(openArrangement(file));
    }
  }
  CHECK(fs::remove(file));
}
}  // namespace

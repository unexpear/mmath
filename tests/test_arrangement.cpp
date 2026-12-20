#include <catch2/catch_test_macros.hpp>
#include "../app/arrangement.h"

#include <filesystem>
#include <fstream>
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
  CHECK_FALSE(s.copyBars(0,2,63));
  CHECK_FALSE(s.copyBars(-1,1,0));
  CHECK_FALSE(s.copyBars(0,1,1,s.tracks()));
  CHECK(s==full);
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
  part.at(496)={57,-1,8};
  part.at(511)={62,-1,0};
  CHECK(part.endTick(496,512)==511);
  std::atomic<float> progress{0};
  const auto mix=renderArrangement(s,440,8000,running,{63,64},&progress);
  REQUIRE(mix.frames==40000);
  CHECK(progress.load()==1);
  CHECK(std::any_of(mix.samples.begin(),mix.samples.begin()+16000,[](double v){ return std::abs(v)>.001; }));
  CHECK(std::any_of(mix.samples.end()-8000,mix.samples.end(),[](double v){ return std::abs(v)>.001; }));
  part.muted=true;
  const auto audition=renderArrangement(s,440,8000,running,{},nullptr,{23,511});
  CHECK(audition.frames==5000);
  CHECK_FALSE(renderArrangement(s,440,8000,running,{64,65}).frames);
  CHECK_FALSE(renderArrangement(s,440,8000,running,{},nullptr,{24,511}).frames);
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
}  // namespace

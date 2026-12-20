#include "arrangement.h"
#include <mmathen/sink/wav_writer.h>

#include <fstream>
#include <iomanip>
#include <locale>
#include <map>
#include <tuple>

namespace app::music {
using namespace mmathen;

const char* voiceName(Voice voice) {
  for (const auto& item : voices)
    if (item.voice == voice) return item.name;
  return "";
}

std::vector<int> beatNotes(Beat beat) {
  if (beat.root < 21 || beat.root > 108) return {};
  if (beat.chord == -1) return {beat.root};
  return voicing(beat.root, beat.chord, 0);
}

int Part::endTick(int start, int limit) const {
  int end = start+1;
  while (end < limit && end < start+at(start).ticks() && !at(end).root) ++end;
  return end;
}

namespace {
int frameAt(const Arrangement& score, int tick, int rate) {
  return static_cast<int>(std::lround(30.0*rate*tick/score.bpm));
}

// The grid, passage controls and mixer use the same articulation and timing.
// A staccato on the previous eighth can overlap the next bar at fast tempos.
struct NoteTiming {
  int phase, start, span, length;
};

NoteTiming noteTiming(const Arrangement& score, int track, int tick, int end, int rate) {
  const auto& part=score.parts[track];
  const auto& cell=part.at(tick);
  const int phase=(17*track+7*tick+3*(tick/5)+cell.root)%37;
  const int delay=static_cast<int>(std::lround(rate*.015*(score.humanize*.01)*phase/36.));
  const int start=frameAt(score,tick,rate);
  const int span=frameAt(score,end,rate)-start;
  int length=span;
  if (cell.style==Staccato) length=std::min(span*2/5,rate/4);
  else if (cell.style==Legato && end<2*score.beatCount() && part.at(end).root) length+=rate/10;
  return {phase,start+delay,span,length};
}
}  // namespace

bool Arrangement::carriesInto(int track, int start, int tick) const {
  if (bpm<48 || bpm>200 || bars<1 || bars>maxBars || track<0 || track>=tracks() ||
      start<0 || start>=tick || tick>=beatCount()*2 ||
      tick-start>=2*maxLength || !parts[track].at(start).root) return false;
  const int end=parts[track].endTick(start,beatCount()*2);
  if (end<=tick) return false;
  constexpr int rate=48000;
  const auto timing=noteTiming(*this,track,start,end,rate);
  // Both the first frame of the passage and the last of the note fade to zero.
  return timing.start+timing.length>frameAt(*this,tick,rate)+2;
}

bool Arrangement::valid() const {
  if (bpm < 48 || bpm > 200 || bars < 1 || bars > maxBars || parts.empty() ||
      tracks() > maxParts || solo < -1 || solo >= tracks() ||
      humanize < 0 || humanize > 100 || hall < 0 || hall > 100) return false;
  for (const auto& part : parts) {
    if (part.automatic && (modeled(part.voice) || !voicePair(part.voice))) return false;
    if (!*voiceName(part.voice) || !validPlayer(part.model(),part.player) || part.level < 0 || part.level > 100 ||
        part.pan < -100 || part.pan > 100) return false;
    for (int t=0; t<maxBeats*2; ++t) {
      const auto& beat = part.at(t);
      if (beat.touch < 0 || beat.touch > 100 || beat.length < 0 || beat.length > maxLength ||
          beat.style < 0 || beat.style >= static_cast<int>(std::size(styles)) ||
          beat.chord < -1 || beat.chord >= static_cast<int>(std::size(qualities)) ||
          (beat.root != 0 && beatNotes(beat).empty())) return false;
    }
  }
  return true;
}

bool Arrangement::audible(int index) const {
  return index >= 0 && index < tracks() && parts[index].level > 0 &&
         (solo < 0 ? !parts[index].muted : solo == index);
}

bool Arrangement::addTrack(int after, bool duplicate) {
  if (tracks()>=maxParts || after<0 || after>=tracks()) return false;
  Part added = duplicate ? parts[after] : Part{};
  parts.insert(parts.begin()+after+1,added);
  if (solo>after) ++solo;
  return true;
}

bool Arrangement::removeTrack(int index) {
  if (tracks()<2 || index<0 || index>=tracks()) return false;
  parts.erase(parts.begin()+index);
  if (solo==index) solo=-1;
  else if (solo>index) --solo;
  return true;
}

bool Arrangement::moveTrack(int index, int destination) {
  if (index<0 || destination<0 || index>=tracks() || destination>=tracks() ||
      std::abs(destination-index)!=1) return false;
  std::swap(parts[index],parts[destination]);
  if (solo==index) solo=destination;
  else if (solo==destination) solo=index;
  return true;
}

bool Arrangement::copyBars(int from, int count, int to, int part) {
  if (from<0 || to<0 || count<=0 || count>maxBars || from>bars-count ||
      to>maxBars-count || part < -1 || part>=tracks()) return false;
  if (from==to) return true;
  for (int i=0; i<tracks(); ++i) {
    if (part!=-1 && part!=i) continue;
    auto& p = parts[i];
    for (int j=0; j<8*count; ++j) {
      const int k = from<to ? 8*count-1-j : j;
      p.at(8*to+k) = p.at(8*from+k);
    }
  }
  bars = std::max(bars,to+count);
  return true;
}

Arrangement exampleArrangement() {
  Arrangement song;
  auto& lead=song.parts[0]; auto& harmony=song.parts[1];
  auto& bass=song.parts[2]; auto& winds=song.parts[3];
  lead = {Voice::Mandolin, 96, -16};
  harmony = {Voice::Strings, 55, -38};
  bass = {Voice::PizzBass, 84, 10};
  winds = {Voice::Flute, 58, 46};
  constexpr int melody[]{62,66,69,74, 71,69,67,62, 64,69,71,73, 74,69,66,62};
  constexpr int roots[]{50,55,57,50};
  constexpr int flute[]{78,74,76,74};
  for (int i = 0; i < 16; ++i)
    lead.beats[i] = {melody[i], -1, 1, i%4 == 0 ? 92 : 70};
  for (int bar = 0; bar < 4; ++bar) {
    const int i = bar*4;
    harmony.beats[i] = {roots[bar], bar == 2 ? 2 : 0, 3, 66};
    bass.beats[i] = {roots[bar]-12};
    bass.beats[i+2] = {roots[bar]-5, -1, 1, 58};
    winds.beats[i+1] = {flute[bar], -1, 2, 60};
  }
  return song;
}

// V1 always contains four tracks with sixteen quarter-note entries each.
// V2 uses sparse eighth-note positions and preserves material beyond the
// current playback length, including style choices on otherwise empty beats.
// V3 stores model settings and automatic pairs. Prefixing the stable recorded
// name keeps a legacy recording distinct from an automatic part on reload.
bool saveArrangement(const Arrangement& score, const std::string& path) {
  ExportFile file;
  if (!score.valid() || !file.prepare(path)) return false;
  std::ofstream out(file.path());
  out.imbue(std::locale::classic());
  const bool models=std::any_of(score.parts.begin(),score.parts.end(),[](const auto& p){
    return p.automatic || modeled(p.voice) || !p.player.empty();
  });
  out << (models ? "MMathEn-3 " : "MMathEn-2 ") << score.bpm << ' ' << score.bars << ' ' << score.solo << ' '
      << score.tracks() << ' ' << score.humanize << ' ' << score.hall << '\n';
  for (const auto& part : score.parts) {
    int count = 0;
    for (int t=0; t<maxBeats*2; ++t) if (part.at(t)!=Beat{}) ++count;
    const std::string name=std::string(part.automatic ? "Auto " : "")+voiceName(part.voice);
    out << std::quoted(name) << ' ' << part.level << ' ' << part.pan
        << ' ' << part.muted << ' ' << count;
    if (models) {
      out << ' ' << part.player.size() << std::setprecision(std::numeric_limits<double>::max_digits10);
      for (const auto& [key,value] : part.player) out << ' ' << std::quoted(key) << ' ' << value;
    }
    out << '\n';
    for (int t=0; t<maxBeats*2; ++t) {
      const auto& b=part.at(t);
      if (b!=Beat{}) out << t << ' ' << b.root << ' ' << b.chord << ' ' << b.length << ' '
                         << b.touch << ' ' << b.style << '\n';
    }
  }
  out.close();
  return out && file.publish();
}

std::optional<Arrangement> openArrangement(const std::string& path) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec) || std::filesystem::file_size(path, ec) > 512*1024)
    return {};
  std::ifstream in(path);
  in.imbue(std::locale::classic());
  Arrangement score;
  std::string name;
  if (!(in >> name >> score.bpm >> score.bars >> score.solo)) return {};
  const bool legacy = name=="MMathEn-1";
  const bool models = name=="MMathEn-3";
  if (legacy) {
    if (score.bars>4) return {};
  } else {
    int count;
    if ((!models && name!="MMathEn-2") || !(in >> count >> score.humanize >> score.hall) ||
        count<1 || count>maxParts) return {};
    score.parts.resize(count);
  }
  for (auto& part : score.parts) {
    if (!(in >> std::quoted(name) >> part.level >> part.pan >> part.muted)) return {};
    if (models && name.starts_with("Auto ")) {
      part.automatic=true;
      name.erase(0,5);
    }
    const auto* item = std::find_if(std::begin(voices), std::end(voices),
                                    [&](auto v) { return name == v.name; });
    if (item == std::end(voices)) return {};
    part.voice = item->voice;
    int count = 16;
    if (!legacy && (!(in >> count) || count<0 || count>2*maxBeats)) return {};
    if (models) {
      int settings=0;
      if (!(in >> settings) || settings<0 || settings>128) return {};
      for (int j=0;j<settings;++j) {
        std::string key;
        double value;
        if (!(in >> std::quoted(key) >> value) || !part.player.emplace(key,value).second) return {};
      }
    } else if (modeled(part.voice)) return {};
    std::array<bool,2*maxBeats> present{};
    for (int j=0; j<count; ++j) {
      int tick = j*2;
      if (!legacy && (!(in >> tick) || tick<0 || tick>=2*maxBeats || present[tick])) return {};
      present[tick]=true;
      auto& b=part.at(tick);
      if (!(in >> b.root >> b.chord >> b.length >> b.touch)) return {};
      if (legacy ? b.length<1 || b.length>4 : !(in >> b.style)) return {};
    }
  }
  in >> std::ws;
  if (!in.eof() || !score.valid()) return {};
  return score;
}

bool stageArrangement(const WavData& audio, const std::string& path, ExportFile& file,
                      const std::atomic<bool>* cancel) {
  if (!audio.frames || audio.channels!=2 || audio.samples.size()/2!=audio.frames ||
      audio.samples.size()%2 || (cancel && cancel->load()) || !file.prepare(path)) return false;
  auto wav = WavWriter::open(file.path(),audio.rate,FrameCount{audio.frames},2,24);
  if (!wav.ok()) return false;
  auto writer = std::move(wav).value();
  for (std::size_t i=0; i<audio.frames; i+=8192) {
    if (cancel && cancel->load()) return false;
    // The general WAV writer clamps overloads and replaces non-finite
    // samples with silence. A finished mix must never need either repair.
    if (!writer.write(audio.samples.data()+2*i, std::min<std::size_t>(8192,audio.frames-i)) ||
        writer.overloads()) return false;
  }
  return writer.close().ok();
}

namespace {
// The hall uses eight different path lengths and an energy-preserving
// reflection matrix. Each path loses more high frequencies as it recirculates.
bool addHall(WavData& mix, int amount, const std::atomic<bool>& cancel) {
  const double rate=mix.rate.value();
  constexpr double delays[]{.0297,.0331,.0371,.0419,.0467,.0533,.0599,.0671};
  struct Path {
    std::vector<double> line;
    std::size_t pos=0;
    double decay=0, state=0;
  };
  std::array<Path,8> paths;
  for (int k=0;k<8;++k) {
    paths[k].line.resize(static_cast<std::size_t>(std::lround(rate*delays[k])));
    paths[k].decay=std::pow(.001,delays[k]/1.65);
  }
  const double damp=1-std::exp(-2*std::numbers::pi*4800/rate);
  const double wet=amount*.0022;
  for (std::size_t j=0;j<mix.frames;++j) {
    if (j%8192==0 && cancel.load()) return false;
    const double l=mix.samples[2*j], r=mix.samples[2*j+1];
    double sum=0;
    for (auto& p:paths) {
      p.state+=damp*(p.line[p.pos]-p.state);
      sum+=p.state;
    }
    for (int k=0;k<8;++k) {
      auto& p=paths[k];
      const double input=(k%2 ? r : l)*(k%4<2 ? 1 : -1);
      p.line[p.pos]=input + p.decay*(p.state-sum*.25);
      if (++p.pos==p.line.size()) p.pos=0;
      mix.samples[2*j+(k/2)%2]+=wet*p.state*(k<4 ? 1 : -1);
    }
  }
  return true;
}

struct NoteCache {
  using Key=std::tuple<int,int,int,int,int>;
  std::map<Key,std::vector<double>> notes;
  std::size_t bytes=0;
  const std::vector<double>& get(const Part& part, Beat beat, int frames, int take, double a4, int rate) {
    const Key key{beat.root,beat.chord,beat.touch,frames,take};
    if (auto it=notes.find(key); it!=notes.end()) return it->second;
    // Bound history for large projects. Keeping only one part at a time
    // also makes the cache independent of other tracks' mix settings.
    if (bytes>16*1024*1024) { notes.clear(); bytes=0; }
    Performance performance{part.voice,beat.touch*.01f};
    performance.automatic=part.automatic;
    if (modeled(part.voice)) performance.player=part.player;
    auto wav=performanceNote(beatNotes(beat),a4,rate,performance,frames,take);
    bytes+=wav.samples.capacity()*sizeof(double);
    return notes.emplace(key,std::move(wav.samples)).first->second;
  }
};
}  // namespace

WavData renderArrangement(const Arrangement& score, double a4, int rate,
                           const std::atomic<bool>& cancel, BarRange range, std::atomic<float>* progress,
                           Audition note) {
  if (cancel.load() || !score.valid() || rate<8000 || rate>384000 ||
      !std::isfinite(a4) || a4<430 || a4>450) return {};
  if (!range.end) range.end=score.bars;
  if (range.first<0 || range.end>score.bars || range.first>=range.end) return {};
  int first=range.first*8, last=range.end*8;
  if (note.track>=0) {
    if (note.track>=score.tracks() || note.tick<0 || note.tick>=score.beatCount()*2) return {};
    first=note.tick;
    last=score.parts[note.track].endTick(first,score.beatCount()*2);
  }
  const int origin=frameAt(score,first,rate);
  const int frames=frameAt(score,last,rate)-origin;
  WavData mix;
  mix.rate=SampleRateHz{double(rate)};
  mix.channels=2;
  mix.bitsPerSample=32;
  mix.isFloat=true;
  mix.frames=static_cast<std::size_t>(frames);
  mix.samples.resize(2*mix.frames);
  const double feel=score.humanize*.01;
  for (int p=0; p<score.tracks(); ++p) {
    if (note.track>=0 ? p!=note.track : !score.audible(p)) continue;
    const auto& part=score.parts[p];
    const double left=part.level*.01*std::sqrt(.5-part.pan*.005);
    const double right=part.level*.01*std::sqrt(.5+part.pan*.005);
    NoteCache cache;
    // Include held notes crossing the start of a selected passage.
    const int begin=note.track>=0 ? first : std::max(0,first-2*maxLength);
    for (int t=begin; t<last; ++t) {
      if (cancel.load()) return {};
      if (progress && t>=first)
        progress->store(.9f*(p+float(t-first)/(last-first))/score.tracks(),std::memory_order_relaxed);
      auto cell=part.at(t);
      if (!cell.root) continue;
      const int end=part.endTick(t,score.beatCount()*2);
      if (end<=first) continue;
      // Repeatable differences in entrance, take and emphasis. Soloing,
      // looping or exporting uses the same performance for each player.
      const auto [phase,entry,span,duration]=noteTiming(score,p,t,end,rate);
      const int start=entry-origin;
      const bool tremolo=cell.style==Tremolo;
      const int attacks=tremolo ? std::max(2,int(std::lround(8.5*span/rate))) : 1;
      if (cell.style==Accent) cell.touch=std::min(100,cell.touch+18);
      for (int n=0;n<attacks;++n) {
        if (cancel.load()) return {};
        const int offset=start+static_cast<int>(std::lround(double(span)*n/attacks));
        int length=duration;
        if (tremolo) length=std::min(span-span*n/attacks,span/attacks+rate/20);
        length=std::min({length,rate*10,frames-offset});
        if (length<2 || offset+length<=0) continue;
        const int take=(score.humanize || tremolo) && part.voice!=Voice::Sine ? (phase+n*3)%8+1 : 0;
        const auto& samples=cache.get(part,cell,length,take,a4,rate);
        if (samples.empty()) return {};
        const int count=std::min(length,static_cast<int>(samples.size()));
        const double emphasis=(cell.style==Accent ? 1.20 : 1.0) * (n%2 ? .84 : 1.0) *
                              (1+feel*(phase%9-4)*.018);
        for (int j=std::max(0,-offset); j<count; ++j) {
          const double sample=samples[j]*emphasis;
          const auto k=2*static_cast<std::size_t>(offset+j);
          mix.samples[k]+=sample*left;
          mix.samples[k+1]+=sample*right;
        }
      }
    }
  }
  if (score.hall && !addHall(mix,score.hall,cancel)) return {};
  // Keep the exact requested length, even with echoes or a partial first note.
  const int edge=std::min(frames/2,rate/100);
  for (int i=0; i<edge; ++i) {
    const double weight=double(i)/edge;
    for (int channel=0;channel<2;++channel) {
      if (first) mix.samples[2*i+channel]*=weight;
      mix.samples[2*(frames-1-i)+channel]*=weight;
    }
  }
  double peak=0;
  for (double v:mix.samples) {
    if (!std::isfinite(v)) return {};
    peak=std::max(peak,std::abs(v));
  }
  if (!peak || cancel.load()) return {};
  if (peak>.8)
    for (double& v:mix.samples) v*=.8/peak;
  if (progress) progress->store(1);
  return mix;
}
}  // namespace app::music

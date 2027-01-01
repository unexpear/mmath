#include "arrangement.h"
#include <mmathen/dsp/time_pitch.h>
#include <mmathen/sink/wav_writer.h>

#include <fstream>
#include <iomanip>
#include <locale>
#include <map>
#include <string_view>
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
  if (at(start).style==LetRing) return std::min(limit,start+at(start).ticks());
  int end = start+1;
  while (end < limit && end < start+at(start).ticks() && !at(end).root) ++end;
  return end;
}

// An approach belongs to the destination cell. Rehearsing a passage or
// previewing one note can then recover the same pitch from the written part.
int Part::approachPitch(int tick, int style) const {
  const auto& cell=at(tick);
  if (!cell.root || cell.chord!=-1 || unpitched(voice)) return 0;
  if (style==GraceUp) return cell.root>21 ? cell.root-1 : 0;
  if (style==GraceDown) return cell.root<108 ? cell.root+1 : 0;
  if (style!=Portamento) return 0;
  for (int i=tick-1;i>=std::max(0,tick-2*maxLength);--i) {
    const auto& prev=at(i);
    if (!prev.root) continue;
    if (prev.chord!=-1 || prev.root==cell.root || std::abs(prev.root-cell.root)>12 ||
        i+prev.ticks()<tick || prev.style==Breath || prev.style==Staccato ||
        prev.style==Spiccato || prev.style==Marcato) return 0;
    return prev.root;
  }
  return 0;
}

bool Part::acceptsStyle(int tick, int style) const {
  if (!at(tick).root) return false;
  if (style==Portamento || graceNote(style)) return approachPitch(tick,style)!=0;
  if (style==Vibrato && unpitched(voice)) return false;
  return !rolledChord(style) || at(tick).chord>=0;
}

BeatGrid::BeatGrid(const Arrangement& score, int sampleRate) : rate(sampleRate) {
  // Accumulate time, never rounded frame lengths. Keep the constant-tempo
  // calculation exact even at half-sample boundaries.
  int start=0;
  double earlier=0;
  for (int i=0; i<score.beatCount()*2; ++i) {
    const int bpm=score.bpmAt(i);
    tempo[i]=static_cast<unsigned char>(bpm);
    if (i && bpm!=tempo[i-1]) {
      earlier+=30.*rate*(i-start)/tempo[i-1];
      start=i;
    }
    frame[i+1]=static_cast<int>(std::lround(earlier+30.*rate*(i+1-start)/bpm));
  }
  // Borrow time from the second eighth only. Even an abrupt tempo change
  // between eighths must leave the offbeat playable and the next beat fixed.
  if (score.swing!=50) {
    for (int i=1;i<score.beatCount()*2;i+=2)
      frame[i]+=int(std::lround((frame[i+1]-frame[i])*(score.swing-50)*.02));
  }
}

int BeatGrid::tickAt(int first, int last, double fraction) const {
  const double pos=std::lerp(double(frame[first]),double(frame[last]),fraction);
  return static_cast<int>(std::upper_bound(frame.begin()+first+1,frame.begin()+last,pos)-frame.begin())-1;
}

namespace {
constexpr double hallDecay=1.65;
constexpr int hallHistory=2;  // seconds before a passage, beyond the hall's 60 dB decay

double rollSpacing(int rate, int frames, float touch, std::size_t count) {
  return std::min(rate*(.046-.022*touch), .45*frames/(count-1));
}

// The grid, passage controls and mixer use the same articulation and timing.
// A staccato on the previous eighth can overlap the next bar at fast tempos.
struct NoteTiming {
  int phase, start, span, length;
};

// For a glide, integrate the changing playback rate to find how many
// source frames the attack consumes. A grace note delays the main attack.
struct Approach {
  int pitch=0, width=0, extra=0;
};

Approach approach(const Part& part, int tick, int frames, int rate, double a4) {
  const auto& cell=part.at(tick);
  const int pitch=part.approachPitch(tick,cell.style);
  if (!pitch || frames<16 || tuner::frequency(pitch,a4)>=rate*.5) return {};
  if (graceNote(cell.style)) {
    const int width=std::min(frames/4,int(std::lround(rate*(.078-.00036*cell.touch))));
    return {pitch,width,-width};
  }
  const int distance=pitch-cell.root;
  const double seconds=.082+.006*std::abs(distance)-.00035*cell.touch;
  const int width=std::min(frames/2,int(std::lround(rate*seconds)));
  const double ratio=std::exp2(distance/12.);
  return {pitch,width,int(std::lround(.5*width*(ratio-1)))};
}

int noteTake(Voice voice, int humanize, int phase, bool tremolo=false, int attack=0) {
  return (humanize || tremolo) && voice!=Voice::Sine ? (phase+attack*3)%8+1 : 0;
}

NoteTiming noteTiming(const Arrangement& score, int track, int tick, int end, const BeatGrid& grid) {
  const int rate=grid.rate;
  const auto& part=score.parts[track];
  const auto& cell=part.at(tick);
  const int phase=(17*track+7*tick+3*(tick/5)+cell.root)%37;
  const int delay=static_cast<int>(std::lround(rate*.015*(score.humanize*.01)*phase/36.));
  const int start=grid.frame[tick];
  const int span=grid.frame[end]-start;
  int length=span;
  if (cell.style==Staccato) length=std::min(span*2/5,rate/4);
  else if (cell.style==Spiccato) length=std::min(span/2,rate*14/100);
  else if (cell.style==Breath) length-=std::min(span/4,rate*14/100);
  else if (cell.style==Marcato) length=span*4/5;
  else if (cell.style==Legato && end<2*score.beatCount() && part.at(end).root) length+=rate/10;
  return {phase,start+delay,span,length};
}
}  // namespace

bool BeatGrid::carriesInto(const Arrangement& score, int track, int start, int tick, bool includeHall) const {
  const int history=includeHall && score.hall ? hallHistory*rate : 0;
  if (track<0 || track>=score.tracks() || start<0 || start>=tick || tick>=score.beatCount()*2 ||
      (tick-start>carryTicks && frame[start+carryTicks]+rate/10+history<frame[tick])) return false;
  const auto& part=score.parts[track];
  const auto& cell=part.at(start);
  if (!cell.root) return false;
  const int end=part.endTick(start,score.beatCount()*2);
  const auto timing=noteTiming(score,track,start,end,*this);
  int length=timing.length;
  // Repeated attacks renew the decay. A single drum hit or pluck cannot
  // continue past the end of its transposed source, even with a long hold.
  if (cell.style!=Tremolo) {
    const int boost=(cell.style==Accent || cell.style==Marcato) ? 18 : 0;
    const float touch=std::min(100,cell.touch+boost)*.01f;
    auto keys=beatNotes(cell);
    if (cell.style==RollDown) std::reverse(keys.begin(),keys.end());
    const double spacing=rolledChord(cell.style) && keys.size()>1 ? rollSpacing(rate,length,touch,keys.size()) : 0.;
    const int take=noteTake(part.voice,score.humanize,timing.phase);
    const auto a=approach(part,start,length,rate,440.);
    int limit=0;
    for (std::size_t i=0;i<keys.size();++i) {
      const int offset=static_cast<int>(std::lround(spacing*i));
      const double requested=double(length+a.extra-offset)/rate;
      const double seconds=voiceDurationLimit(part.voice,keys[i],touch,part.automatic,take,requested);
      limit=std::max(limit,static_cast<int>(rate*seconds)+offset);
    }
    length=std::min(length,limit-a.extra);
  }
  return timing.start+length+history>frame[tick]+2;
}

bool Arrangement::carriesInto(int track, int start, int tick) const {
  if (bpm<48 || bpm>200 || bars<1 || bars>maxBars) return false;
  return BeatGrid(*this,48000).carriesInto(*this,track,start,tick);
}

bool Arrangement::valid() const {
  if (bpm < 48 || bpm > 200 || bars < 1 || bars > maxBars || parts.empty() ||
      tracks() > maxParts || solo < -1 || solo >= tracks() ||
      humanize < 0 || humanize > 100 || hall < 0 || hall > 100 || swing < 50 || swing > 75) return false;
  for (int speed:tempo) if (speed && (speed<48 || speed>200)) return false;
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

static bool validSelection(const Arrangement& score, int from, int count, int part) {
  return from>=0 && count>0 && count<=maxBars && count<=score.bars &&
         score.bars<=maxBars && from<=score.bars-count && part>=-1 && part<score.tracks();
}

bool Arrangement::copyBars(int from, int count, int to, int part) {
  if (!validSelection(*this,from,count,part) || to<0 || to>maxBars-count) return false;
  if (from==to) return true;
  for (int i=0; i<tracks(); ++i) {
    if (part!=-1 && part!=i) continue;
    auto& p = parts[i];
    for (int j=0; j<8*count; ++j) {
      const int k = from<to ? 8*count-1-j : j;
      p.at(8*to+k) = p.at(8*from+k);
    }
  }
  if (part==-1) {
    const auto original=tempo;
    std::copy_n(original.begin()+8*from,8*count,tempo.begin()+8*to);
  }
  bars = std::max(bars,to+count);
  return true;
}

bool Arrangement::transposeBars(int from, int count, int semitones, int part) {
  if (!validSelection(*this,from,count,part) || semitones < -87 || semitones > 87) return false;
  // Check the complete voicing before changing any part. Kit pitches select
  // individual drums and must stay on their assigned keys.
  for (bool apply : {false,true}) {
    for (int i=0; i<tracks(); ++i) {
      if ((part!=-1 && i!=part) || unpitched(parts[i].voice)) continue;
      for (int t=8*from; t<8*(from+count); ++t) {
        auto& cell=parts[i].at(t);
        if (!cell.root) continue;
        if (apply) cell.root+=semitones;
        else if (cell.root<21 || cell.root>108 || beatNotes({cell.root+semitones,cell.chord}).empty())
          return false;
      }
    }
  }
  return true;
}

bool Arrangement::rampTouch(int from, int count, int start, int finish, int part, int middle) {
  if (!validSelection(*this,from,count,part) || start<0 || start>100 || finish<0 || finish>100 ||
      middle < -1 || middle>100)
    return false;
  // Use a shared timeline across the selected parts. Rests don't consume
  // either endpoint and simultaneous entries receive the same touch.
  int first=8*(from+count), last=-1;
  std::array<bool,2*maxBeats> attacks{};
  for (int i=0; i<tracks(); ++i) {
    if (part!=-1 && i!=part) continue;
    for (int t=8*from; t<8*(from+count); ++t) {
      if (!parts[i].at(t).root) continue;
      attacks[t]=true;
      first=std::min(first,t);
      last=std::max(last,t);
    }
  }
  // Anchor the middle value to a real attack, even in a syncopated phrase.
  int pivot=-1;
  if (middle>=0) {
    for (int t=first+1;t<last;++t)
      if (attacks[t] && (pivot<0 || std::abs(2*t-first-last)<std::abs(2*pivot-first-last))) pivot=t;
  }
  const auto ramp=[](int a,int b,int pos,int span) {
    return span==0 ? a : a+int(std::lround(double(b-a)*pos/span));
  };
  for (int i=0; i<tracks(); ++i) {
    if (part!=-1 && i!=part) continue;
    for (int t=first; t<=last; ++t) {
      auto& cell=parts[i].at(t);
      if (!cell.root) continue;
      if (pivot<0) cell.touch=ramp(start,finish,t-first,last-first);
      else if (t<=pivot) cell.touch=ramp(start,middle,t-first,pivot-first);
      else cell.touch=ramp(middle,finish,t-pivot,last-pivot);
    }
  }
  return true;
}

bool Arrangement::shapeTempo(int from, int count, int start, int finish) {
  const bool clear=start==0 && finish==0;
  if (!validSelection(*this,from,count,-1) ||
      (!clear && (start<48 || start>200 || finish<48 || finish>200))) return false;
  for (int i=0;i<8*count;++i)
    tempo[8*from+i]=start+int(std::lround(double(finish-start)*i/(8*count-1)));
  return true;
}

bool Arrangement::setStyle(int from, int count, int style, int part) {
  if (!validSelection(*this,from,count,part) || style<0 || style>=int(std::size(styles))) return false;
  for (int i=0; i<tracks(); ++i) {
    if (part!=-1 && i!=part) continue;
    // Check the original preceding stroke before editing it.
    for (int t=8*(from+count)-1; t>=8*from; --t) {
      if (parts[i].acceptsStyle(t,style)) parts[i].at(t).style=style;
    }
  }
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
// V4 retains V3's track layout with larger bounds and new ensemble names.
// V5 adds note contours, rolled chords and four more ensemble names.
// V6 stores sparse tempo marks after the header, plus new timbres and styles.
// V7 appends swing to the header and adds section players and articulations.
// V8 keeps that layout and adds low woodwinds, grace notes and portamento.
namespace {
constexpr int oldTracks=24, oldBars=64, oldTicks=8*oldBars;
// Use the same feature boundaries for writing and reading. A later part
// or a hidden cell can require a newer version than the score header.
int voiceVersion(Voice voice) {
  if (voice>=Voice::AltoFlute) return 8;
  if (voice>=Voice::ViolinDuo) return 7;
  if (voice>=Voice::FeltPiano) return 6;
  if (voice>Voice::Mallets) return 5;
  if (voice>=Voice::ChamberStrings) return 4;
  return modeled(voice) ? 3 : 1;
}

int styleVersion(int style) {
  if (style>Spiccato) return 8;
  if (style>Breath) return 7;
  if (style>RollDown) return 6;
  if (style>Tremolo) return 5;
  return style==Natural ? 1 : 2;
}

int scoreVersion(const Arrangement& score) {
  int version=score.tracks()>oldTracks || score.bars>oldBars ? 4 : 2;
  if (std::any_of(score.tempo.begin(),score.tempo.end(),[](int value){return value!=0;})) version=6;
  if (score.swing!=50) version=7;
  for (const auto& part : score.parts) {
    version=std::max(version,voiceVersion(part.voice));
    if (part.automatic || !part.player.empty()) version=std::max(version,3);
    for (int t=0;t<2*maxBeats;++t) {
      version=std::max(version,styleVersion(part.at(t).style));
      if (t>=oldTicks && part.at(t)!=Beat{}) version=std::max(version,4);
    }
  }
  return version;
}
}  // namespace

bool saveArrangement(const Arrangement& score, const std::string& path) {
  ExportFile file;
  if (!score.valid() || !file.prepare(path)) return false;
  std::ofstream out(file.path());
  out.imbue(std::locale::classic());
  const int version=scoreVersion(score);
  const bool models=version>=3;
  out << "MMathEn-" << version << ' ' << score.bpm << ' ' << score.bars << ' ' << score.solo << ' '
      << score.tracks() << ' ' << score.humanize << ' ' << score.hall;
  if (version>=7) out << ' ' << score.swing;
  out << '\n';
  if (version>=6) {
    out << std::count_if(score.tempo.begin(),score.tempo.end(),[](int value){return value!=0;}) << '\n';
    for (int t=0;t<2*maxBeats;++t)
      if (score.tempo[t]) out << t << ' ' << score.tempo[t] << '\n';
  }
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
  if (!std::filesystem::is_regular_file(path, ec)) return {};
  const auto bytes=std::filesystem::file_size(path,ec);
  if (ec || bytes>2*1024*1024) return {};
  std::ifstream in(path);
  in.imbue(std::locale::classic());
  Arrangement score;
  std::string name;
  if (!(in >> name >> score.bpm >> score.bars >> score.solo)) return {};
  constexpr std::string_view prefix="MMathEn-";
  if (!name.starts_with(prefix) || name.size()!=prefix.size()+1 ||
      name.back()<'1' || name.back()>'8') return {};
  const int version=name.back()-'0';
  const bool legacy=version==1, models=version>=3, extended=version>=4;
  const int tickLimit=extended ? 2*maxBeats : oldTicks;
  if (!extended && (bytes>512*1024 || score.bars>oldBars)) return {};
  if (legacy) {
    if (score.bars>4) return {};
  } else {
    int count;
    if (!(in >> count >> score.humanize >> score.hall) ||
        count<1 || count>(extended ? maxParts : oldTracks)) return {};
    score.parts.resize(count);
  }
  if (version>=7 && !(in>>score.swing)) return {};
  if (version>=6) {
    int count;
    if (!(in>>count) || count<0 || count>tickLimit) return {};
    for (int i=0;i<count;++i) {
      int tick, speed;
      if (!(in>>tick>>speed) || tick<0 || tick>=tickLimit || score.tempo[tick] ||
          speed<48 || speed>200) return {};
      score.tempo[tick]=speed;
    }
  }
  for (auto& part : score.parts) {
    if (!(in >> std::quoted(name) >> part.level >> part.pan >> part.muted)) return {};
    if (models && name.starts_with("Auto ")) {
      part.automatic=true;
      name.erase(0,5);
    }
    const auto* item = std::find_if(std::begin(voices), std::end(voices),
                                    [&](auto v) { return name == v.name; });
    if (item==std::end(voices) || voiceVersion(item->voice)>version) return {};
    part.voice = item->voice;
    int count = 16;
    if (!legacy && (!(in >> count) || count<0 || count>tickLimit)) return {};
    if (models) {
      int settings=0;
      if (!(in >> settings) || settings<0 || settings>128) return {};
      for (int j=0;j<settings;++j) {
        std::string key;
        double value;
        if (!(in >> std::quoted(key) >> value) || !part.player.emplace(key,value).second) return {};
      }
    }
    std::array<bool,2*maxBeats> present{};
    for (int j=0; j<count; ++j) {
      int tick = j*2;
      if (!legacy && (!(in >> tick) || tick<0 || tick>=tickLimit || present[tick])) return {};
      present[tick]=true;
      auto& b=part.at(tick);
      if (!(in >> b.root >> b.chord >> b.length >> b.touch)) return {};
      if (legacy ? b.length<1 || b.length>4 : !(in >> b.style)) return {};
      if (styleVersion(b.style)>version) return {};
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
    paths[k].decay=std::pow(.001,delays[k]/hallDecay);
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

// A soft part of a bowed or blown note loses upper partials as well as
// volume. Follow the gesture with a high shelf above the note's fundamental.
// The recorded attack and natural decay still define the ends of the sound.
void shapeNote(std::vector<double>& pcm, int style, double hz, int rate) {
  if (pcm.empty()) return;
  const double split=std::min(.4*rate,1000.+hz);
  const double alpha=1-std::exp(-2*std::numbers::pi*split/rate);
  const double duration=static_cast<double>(pcm.size());
  double low=0;
  for (std::size_t i=0;i<pcm.size();++i) {
    const double t=static_cast<double>(i)/duration;
    // Reach full pressure before the release, with more time for the rise
    // than for the taper on a swell. Smooth both ends of each transition.
    const double x=style==Swell ? std::min(t/.58,(1-t)/.42) :
                   style==Marcato ? std::clamp(1.45-i/(rate*.21),.68,1.) :
                   style==Breath ? std::min(1.,(1-t)/.27) :
                   style==Spiccato ? std::min(1.,(1-t)/.72) :
                   style==Tenuto ? std::min(.8+.4*t,1.) :
                   std::min(1.,(style==Crescendo ? t : 1-t)/.84);
    const double pressure=x*x*(3-2*x);
    low+=alpha*(pcm[i]-low);
    const double weight=style==Tenuto ? 1.09 : style==Spiccato ? 1.13 : 1.;
    const double body=weight*(.24+.76*pressure);
    const double brightness=.35+.65*pressure;
    pcm[i]=body*(low+brightness*(pcm[i]-low));
  }
  pcm.back()=0;
}

// Slightly vary the playback rate after the attack. The derivative of the
// read offset gives the pitch deviation, so faster vibrato needs less offset.
// Ease back to the original position before release, keeping the hold exact.
void vibrato(std::vector<double>& pcm, int rate, float touch, int take) {
  if (pcm.size()<=std::size_t(rate/10)) return;
  const auto source=pcm;
  const double speed=4.7+.85*touch+.07*(take%5);
  const double omega=2*std::numbers::pi*speed;
  const double depth=rate*(8+12*touch)*std::numbers::ln2/(1200*omega);
  for (std::size_t i=rate/10;i<pcm.size();++i) {
    const double t=double(i)/rate;
    const double release=double(pcm.size()-1-i)/rate;
    const double x=std::min({1.,(t-.1)/.22,release/.12});
    const double phase=omega*t+.6*take+.16*std::sin(5.4*t);
    const double offset=depth*x*x*(3-2*x)*std::sin(phase);
    pcm[i]=mmathen::detail::hermiteAt(source,i+offset);
  }
}

// Strike the tones in pitch order and let them ring together to a common
// release. A lighter hand spreads the chord a little further across the beat.
std::vector<double> rollChord(std::vector<int> keys, int style, const Performance& p,
                              double a4, int rate, int frames, int take) {
  if (style==RollDown) std::reverse(keys.begin(),keys.end());
  const double spacing=rollSpacing(rate,frames,p.touch,keys.size());
  const double gain=1/std::sqrt(double(keys.size()));
  std::vector<double> mix;
  for (std::size_t i=0;i<keys.size();++i) {
    const int offset=static_cast<int>(std::lround(spacing*i));
    const auto tone=performanceNote({keys[i]},a4,rate,p,frames-offset,take);
    if (tone.samples.empty()) return {};
    mix.resize(std::max(mix.size(),offset+tone.samples.size()));
    for (std::size_t j=0;j<tone.samples.size();++j) mix[offset+j]+=gain*tone.samples[j];
  }
  return mix;
}

std::vector<double> approachedNote(Beat beat, Approach a, const Performance& p,
                                   double a4, int rate, int frames, int take) {
  auto tone=performanceNote({beat.root},a4,rate,p,frames+std::min(0,a.extra),take,std::max(0,a.extra)).samples;
  if (tone.empty()) return {};
  if (graceNote(beat.style)) {
    auto lighter=p;
    lighter.touch*=.73f;
    const int overlap=std::min(a.width/3,rate/100);
    auto lead=performanceNote({a.pitch},a4,rate,lighter,a.width+overlap,take).samples;
    if (lead.empty()) return {};
    lead.resize(a.width+tone.size());
    for (std::size_t j=0;j<tone.size();++j) lead[a.width+j]+=tone[j];
    return lead;
  }

  // Fade the speed change to zero with a smoothstep. Its integral reaches
  // an integer offset, so the sustain and release need no interpolation.
  const int count=std::min(frames,int(tone.size())-a.extra);
  if (count<=0) return {};
  std::vector<double> result(count);
  for (int i=0;i<std::min(count,a.width);++i) {
    const double t=double(i)/a.width;
    const double shift=a.extra*t*(2-t*t*(2-t));
    result[i]=mmathen::detail::hermiteAt(tone,i+shift);
  }
  if (count>a.width)
    std::copy_n(tone.begin()+(a.width+a.extra),count-a.width,result.begin()+a.width);
  return result;
}

struct NoteCache {
  using Key=std::tuple<int,int,int,int,int,int,int>;
  std::map<Key,std::vector<double>> notes;
  std::size_t bytes=0;
  const std::vector<double>& get(const Part& part, int tick, Beat beat, int frames, int take, double a4, int rate) {
    const auto a=approach(part,tick,frames,rate,a4);
    const Key key{beat.root,beat.chord,beat.touch,frames,take,beat.style,a.pitch};
    if (auto it=notes.find(key); it!=notes.end()) return it->second;
    // Bound history for large projects. Keeping only one part at a time
    // also makes the cache independent of other tracks' mix settings.
    if (bytes>16*1024*1024) { notes.clear(); bytes=0; }
    Performance performance{part.voice,beat.touch*.01f};
    performance.automatic=part.automatic;
    if (modeled(part.voice)) performance.player=part.player;
    auto keys=beatNotes(beat);
    std::vector<double> pcm;
    if (a.pitch) pcm=approachedNote(beat,a,performance,a4,rate,frames,take);
    else if (rolledChord(beat.style) && keys.size()>1)
      pcm=rollChord(std::move(keys),beat.style,performance,a4,rate,frames,take);
    else {
      const int tail=std::max(0,frames-rate*10);
      pcm=performanceNote(keys,a4,rate,performance,frames-tail,take,tail).samples;
    }
    if (beat.style==Swell || beat.style==Crescendo || beat.style==Diminuendo ||
        beat.style==Marcato || beat.style==Breath || beat.style==Tenuto || beat.style==Spiccato)
      shapeNote(pcm,beat.style,tuner::frequency(beat.root,a4),rate);
    if (beat.style==Vibrato && !unpitched(part.voice))
      vibrato(pcm,rate,performance.touch,take);
    bytes+=pcm.capacity()*sizeof(double);
    return notes.emplace(key,std::move(pcm)).first->second;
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
  const BeatGrid grid(score,rate);
  // Feed the room from the previous phrase before trimming a rehearsal range.
  // Auditioning one beat must never include other attacks on that track.
  const int lead=score.hall && note.track<0 ? std::min(hallHistory*rate,grid.frame[first]) : 0;
  const int origin=grid.frame[first]-lead;
  const int window=static_cast<int>(std::upper_bound(grid.frame.begin(),grid.frame.begin()+first+1,origin)-grid.frame.begin())-1;
  int frames=grid.frame[last]-origin;
  const int scoreEnd=grid.frame[score.beatCount()*2]-origin;
  // Hear includes a delayed attack and any legato release without mixing
  // the next attack. Preserve the written rest after detached notes.
  if (note.track>=0) {
    const auto timing=noteTiming(score,note.track,first,last,grid);
    frames=std::min(scoreEnd,std::max(frames,timing.start-origin+timing.length));
  }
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
    const int begin=note.track>=0 ? first : std::max(0,window-carryTicks);
    const int stop=note.track>=0 ? first+1 : last;
    for (int t=begin; t<stop; ++t) {
      if (cancel.load()) return {};
      if (progress && t>=first)
        progress->store(.9f*(p+float(t-first)/(last-first))/score.tracks(),std::memory_order_relaxed);
      auto cell=part.at(t);
      if (!cell.root) continue;
      const int end=part.endTick(t,score.beatCount()*2);
      if (end+1<window) continue;
      // Repeatable differences in entrance, take and emphasis. Soloing,
      // looping or exporting uses the same performance for each player.
      const auto [phase,entry,span,duration]=noteTiming(score,p,t,end,grid);
      const int start=entry-origin;
      const bool tremolo=cell.style==Tremolo;
      const int attacks=tremolo ? std::max(2,int(std::lround(8.5*span/rate))) : 1;
      if (cell.style==Accent || cell.style==Marcato) cell.touch=std::min(100,cell.touch+18);
      for (int n=0;n<attacks;++n) {
        if (cancel.load()) return {};
        const int offset=start+static_cast<int>(std::lround(double(span)*n/attacks));
        int length=duration;
        if (tremolo) length=std::min(span-span*n/attacks,span/attacks+rate/20);
        // A rehearsal range is a window onto the performance. Shortening
        // the note here would move the swell and release, even change Auto.
        length=std::min(length,scoreEnd-offset);
        if (length<3 || offset>=frames || offset+length<=0) continue;
        const int take=noteTake(part.voice,score.humanize,phase,tremolo,n);
        const auto& samples=cache.get(part,t,cell,length,take,a4,rate);
        if (samples.empty()) return {};
        const int count=std::min(frames-offset,static_cast<int>(samples.size()));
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
  if (lead) {
    std::move(mix.samples.begin()+2*lead,mix.samples.end(),mix.samples.begin());
    mix.frames-=lead;
    mix.samples.resize(2*mix.frames);
  }
  // Keep the exact requested length, even with echoes or a partial first note.
  const int edge=std::min((frames-lead)/2,rate/100);
  for (int i=0; i<edge; ++i) {
    const double weight=double(i)/edge;
    for (int channel=0;channel<2;++channel) {
      if (first && note.track<0) mix.samples[2*i+channel]*=weight;
      mix.samples[2*(mix.frames-1-i)+channel]*=weight;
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

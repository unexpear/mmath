// Exercise the production playback callback through SDL conversion and gain.
#include "../../app/audio_output.h"
#include "../../app/music_explorer.h"
#include <mmathen/sink/wav_reader.h>
#include <iostream>
#include <stdexcept>

void check(bool ok,const char* message) { if(!ok) throw std::runtime_error(message); }

// Compare the frames coming out of SDL. A correct playhead alone cannot
// reveal old audio stranded in the limiter or its matched dry delay.
static void checkTransport(int rate, std::size_t chunk, bool truePeak, bool bypass) {
  using namespace app;
  auto engine = std::make_unique<Engine>();
  auto& e = *engine;
  const SDL_AudioSpec spec{SDL_AUDIO_F32, 2, rate};
  std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)> stream{
      SDL_CreateAudioStream(&spec, &spec), SDL_DestroyAudioStream};
  e.truePeakMode = truePeak;
  check(stream && e.buildProcessors(rate), "rate-specific processors");
  EngineParams settings;
  settings.lim.truePeak = truePeak;
  settings.limOn = !bypass;
  settings.deess.frequency = FrequencyHz{12000};
  e.params.write(settings);
  e.ring = SpscRing::create(1u << 17).value();
  e.reader = SpliceReader<float>::create(2, 64).value();
  e.mode = kFile;
  e.loop = false;
  e.playing = true;
  const auto latency = e.lim->latencyFrames();
  const auto fade = e.ms(5.0);
  e.trackFrames = 32 * chunk - (truePeak ? 0 : 1);
  e.track.assign(2 * e.trackFrames, 0.0f);
  std::fill(e.track.end() - 2 * latency, e.track.end(), .25f);
  e.reader->setSource(e.track.data(), e.trackFrames);
  const auto pull = [&] { e.playback(stream.get(), static_cast<int>(2 * chunk * sizeof(float))); };
  const auto take = [&] {
    const auto bytes = SDL_GetAudioStreamAvailable(stream.get());
    check(bytes > 0 && !e.playbackFailed, "queued transport samples");
    std::vector<float> audio(static_cast<std::size_t>(bytes) / sizeof(float));
    check(SDL_GetAudioStreamData(stream.get(), audio.data(), bytes) == bytes, "read transport samples");
    return audio;
  };
  for (int i = 0; i < 40; ++i) pull();
  auto signal = take();
  check(e.ended && !e.playing && signal.size() == 2 * (e.trackFrames + latency), "complete EOF drain");
  check(std::all_of(signal.end() - 2 * latency, signal.end(), [](float x) { return x == .25f; }),
        "final frames reach both output channels");
  const auto restart = [&] {
    e.seekTo = 0;
    e.playing = true;
    for (int i = 0; i < 10; ++i) pull();
    auto intro = take();
    check(std::all_of(intro.begin(), intro.end(), [](float x) { return x == 0; }), "clean silent restart");
  };
  restart();
  std::fill(e.track.begin() + e.trackFrames, e.track.end(), .25f);
  for (int i = 0; i < 12; ++i) pull();
  check(take().back() == .25f, "audible before pause");
  e.playing = false;
  const auto pos = e.reader->position();
  for (int i = 0; i < 32; ++i) pull();
  auto tail = take();
  check(e.reader->position() == pos + fade && tail.back() == 0 &&
        tail.size() == 2 * (fade + latency), "pause ends at fade boundary with no stale frames");
  restart();
}

int main(int argc,char** argv) {
  if(argc!=2) return 2;
  try {
    using namespace app;
    checkTransport(8000,128,false,false);
    checkTransport(11025,256,true,true);
    checkTransport(12000,512,false,true);
    checkTransport(13000,128,true,false);
    checkTransport(13001,256,false,false);
    checkTransport(48000,256,false,false);
    checkTransport(96000,128,true,true);
    checkTransport(192000,512,false,true);
    {
      auto preview=std::make_unique<Engine>();
      std::vector<double> mix{.25,-.5,.5,.25,0,0};
      preview->swapPreview(mix,96000,true,true,48000);
      check(mix.empty() && preview->toneFrames()==6,"high-rate preview retains the 48 kHz buffer");
      check(preview->previewSample(1,0)==.375 && preview->previewSample(1,1)==-.125,
            "interpolation keeps channels separate");
      preview->tonePos=1;
      preview->stopTone();
      check(!preview->repeatTone && preview->previewSample(5,0)==0,"stopping fades a resampled loop");
      std::vector<double> replacement(128,.25);
      preview->swapPreview(replacement,96000,false,false,96000);
      check(replacement.size()==6 && preview->toneFrames()==128 && preview->stopFrames==0,
            "old mix returned to caller after changing playback rate");
    }
    auto wr=readWavFile(argv[1]); check(wr.ok(),"read real recording");
    const auto& w=wr.value(); check(w.channels==1,"mono input");
    auto engine=std::make_unique<Engine>();
    auto& e=*engine;
    e.trackFrames=w.frames;
    for(double v:w.samples) { e.track.push_back(static_cast<float>(v)); e.track.push_back(static_cast<float>(v)); }
    auto reader=SpliceReader<float>::create(2,220,FadeCurve::EqualPower);
    check(reader.ok(),"reader"); e.reader=std::move(reader).value();
    e.reader->setSource(e.track.data(),e.trackFrames);
    auto ring=SpscRing::create(std::size_t{1}<<17); check(ring.ok(),"ring"); e.ring=std::move(ring).value();
    const SDL_AudioSpec spec{SDL_AUDIO_F32,2,static_cast<int>(w.rate.value())};
    auto* stream=SDL_CreateAudioStream(&spec,&spec); check(stream!=nullptr,"SDL stream");
    AudioOutput output;
    check(restoreFileSource(e,stream,w.rate.value()),"restore file");
    e.playing=true;
    const auto render=[&]() {
      SDL_ClearAudioStream(stream);
      // Leave time to stop the two-second preview even at 8 kHz.
      const int frames=std::min(8192,spec.freq/2);
      e.playback(stream,frames*static_cast<int>(sizeof(float))*2);
      std::vector<float> samples(2*static_cast<std::size_t>(frames));
      const int bytes=SDL_GetAudioStreamData(stream,samples.data(),static_cast<int>(samples.size()*sizeof(float)));
      check(bytes>0,"callback generated output"); samples.resize(static_cast<std::size_t>(bytes)/sizeof(float));
      double energy=0;
      for(float x:samples) { check(std::isfinite(x)&&std::abs(x)<=1,"finite unclipped output"); energy+=x*x; }
      return energy/static_cast<double>(samples.size());
    };
    check(output.apply(stream),"gain"); check(render()>1e-7,"audible output");
    output.muted=true; check(output.apply(stream),"mute"); check(render()==0,"mute is silent after SDL");
    check(e.ring->available()>0,"muted analysis still receives audio");
    output.muted=false; check(output.apply(stream),"unmute"); check(render()>1e-7,"unmute recovers sound");
    e.mode=kMic; check(e.buildProcessors(48000),"mic format");
    const auto position=e.reader->position();
    const SDL_AudioSpec mono{SDL_AUDIO_F32,1,48000};
    auto* mic=SDL_CreateAudioStream(&mono,&mono); check(mic!=nullptr,"microphone stream");
    std::array<float,kChunk> block{};
    block.fill(-.25f);
    const auto before=e.ring->available();
    EngineParams changes;
    changes.eqTarget=1;
    changes.compOn=true;
    changes.limOn=false;
    e.params.write(changes);
    check(SDL_PutAudioStreamData(mic,block.data(),sizeof(block)),"queue microphone samples");
    micCallback(&e,mic,sizeof(block),sizeof(block));
    check(!e.recordingFailed && e.inputPeak==.25f,"input peak before processing");
    check(e.ring->available()==before+2*block.size(),"mic analysis receives stereo frames");
    check(e.compMix.target()==1 && e.limMix.target()==0,"EQ routing preserves simultaneous dynamics updates");
    SDL_ClearAudioStream(stream);
    e.playback(stream,4096);
    check(SDL_GetAudioStreamAvailable(stream)==0 && e.reader->position()==position,"no mic feedback or file advancement");
    const auto preview=[&] {
      auto tone=app::music::referenceTones({69},440.0,spec.freq);
      check(tone.frames>0,"preview samples");
      e.previewTone(std::move(tone.samples),spec.freq);
    };
    const auto micFrames=e.ring->available();
    preview();
    check(render()>1e-7,"reference plays while mic is selected");
    output.muted=true; check(output.apply(stream),"mute preview");
    check(render()==0,"preview respects listening mute");
    output.muted=false; check(output.apply(stream),"unmute preview");
    e.stopTone();
    (void)render();
    check(!e.previewing,"stopped tone fades promptly");
    // A transition belongs only to the first play of a repeating preview.
    // Exercise both channels, including a callback that wraps mid-block.
    SDL_ClearAudioStream(stream);
    e.previewTone(std::vector<double>(2048,.25),spec.freq);
    std::vector<double> pair(2*1000);
    for (int i=0;i<1000;++i) { pair[2*i]=.125; pair[2*i+1]=-.5; }
    e.previewTone(pair,spec.freq,true,true);
    std::array<float,2400> stereo{};
    e.playback(stream,sizeof(stereo));
    check(SDL_GetAudioStreamData(stream,stereo.data(),sizeof(stereo))==int(sizeof(stereo)),"stereo loop frames");
    check(stereo[0]==.25f && stereo[1]==.25f && stereo[2000]==.125f && stereo[2001]==-.5f,
          "loop repeats without previous tone");
    check(e.tonePos==200 && e.previewing,"loop position uses frames");
    e.previewTone(std::vector<double>(2048,.25),spec.freq);
    check(e.previewSample(0,0)==.125 && e.previewSample(0,1)==-.5,"stereo to mono transition");
    e.stopTone();
    (void)render();
    check(!e.previewing && !e.repeatTone && e.ring->available()==micFrames,"stopped loop stays isolated");
    preview();
    for(int i=0;i<128 && e.previewing;++i) (void)render();
    check(!e.previewing && e.mode==kMic && e.reader->position()==position &&
          e.ring->available()==micFrames,"one-shot preview stays out of microphone analysis");
    SDL_ClearAudioStream(stream); e.playback(stream,4096);
    check(SDL_GetAudioStreamAvailable(stream)==0,"microphone remains isolated after preview");
    SDL_DestroyAudioStream(mic);
    e.params.write(EngineParams{});
    e.loopA=100; e.loopB=10000;
    check(restoreFileSource(e,stream,w.rate.value()),"mic to file restoration");
    SDL_AudioSpec input{}; check(SDL_GetAudioStreamFormat(stream,&input,nullptr),"get format");
    check(e.mode==kFile && input.freq==static_cast<int>(w.rate.value()) && e.rate==w.rate.value(),"file rate and callback restored");
    check(e.reader->position()==position && e.loopA==100 && e.loopB==10000,"position and loop preserved");
    check(!e.playing,"return to file paused");
    e.playing=true; check(render()>1e-7,"play after mic is audible");
    e.seekTo=1000; check(render()>1e-7,"seek remains audible");
    e.playing=false; (void)render();
    SDL_ClearAudioStream(stream); e.playback(stream,4096);
    check(SDL_GetAudioStreamAvailable(stream)==0,"pause stops producing audio after ramp");
    e.seekTo=1000;
    e.playback(stream,4096);
    check(e.reader->position()==1000 && e.shownPos==1000 && !e.reader->fading() &&
          SDL_GetAudioStreamAvailable(stream)==0,"paused seek is silent and exact");
    preview();
    for(int i=0;i<128 && e.previewing;++i) (void)render();
    check(!e.previewing && !e.playing && e.shownPos==1000 && e.loopA==100 && e.loopB==10000,
          "preview preserves paused position and loop");
    e.playing=true; check(render()>1e-7,"resume");
    preview();
    for(int i=0;i<128 && e.previewing;++i) (void)render();
    check(!e.previewing && e.playing && render()>1e-7,"playing file resumes after one preview");
    e.playing=false; e.seekTo=0;
    // Smaller than the pause fade. Stop must wait for the fade to finish,
    // then park the reader at zero without playing the beginning.
    for(int i=0;i<128;++i) e.playback(stream,32*2*static_cast<int>(sizeof(float)));
    check(!e.ended && !e.playing && e.reader->position()==0 && e.shownPos==0 &&
          !e.reader->fading(),"Stop resets the position after fading");
    e.loop=false; e.playing=true;
    e.seekTo=static_cast<long long>(e.trackFrames-1);
    (void)render();
    check(e.ended && !e.playing && e.shownPos==e.trackFrames,"EOF stays within track");
    e.seekTo=1000; e.playback(stream,4096);
    check(!e.ended && e.shownPos==1000,"paused seek clears EOF");
    output.volume=.5f; check(output.apply(stream),"volume");
    // The exact same samples at unity and half gain test SDL's final output.
    const std::array<float,4> signal{.2f,-.4f,.3f,-.1f}; std::array<float,4> actual{};
    SDL_ClearAudioStream(stream); check(SDL_PutAudioStreamData(stream,signal.data(),sizeof(signal)),"queue samples");
    check(SDL_GetAudioStreamData(stream,actual.data(),sizeof(actual))==sizeof(actual),"read samples");
    for(std::size_t i=0;i<4;++i) check(std::abs(actual[i]-signal[i]*.5f)<1e-7f,"volume applies exact half gain");
    SDL_DestroyAudioStream(stream);
    std::cout<<"PASS: WAV playback, mute/unmute, mic level and isolation, piano preview, analysis tap, EQ and dynamics, 48k mic to file rate, position/loop, play/pause/seek/resume, Stop, EOF, half-volume\n";
  } catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}

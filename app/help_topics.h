#pragma once

#include <array>
#include <cstddef>
#include <string_view>

namespace app::help {
// Keep the search index and the text users read together. Queries use
// English button names, synonyms and the words in the instructions.
enum TopicId {
  Start, Playback, Equalizer, Dynamics, Pitch, Repair, Export, Tuning,
  Instruments, Orchestra, Notes, Passages, Saving, References, Sound, Keys, Builder, Count
};

struct Topic {
  const char* title;
  const char* keywords;
  const char* goal;
  const char* steps[4];
  const char* tip;
};

inline constexpr Topic topics[] = {
  {"Getting started", "welcome demo first steps beginner tutorial start quick guide",
   "Choose what you want to do first.",
   {"Listen to a recording. Choose Analyzer, then Demo or Open WAV. You can also drop a WAV on the window.",
    "Play a sound. In Music & tuner, set Instrument to Piano and turn on Play on click. Try a few keys.",
    "Compose. Open Arrange and press Space for the starter score. Choose Orchestra to explore 20 parts or Blank to start your own.",
    "Tune an instrument. Choose Music & tuner, pick your instrument, then select Microphone."},
   "On a small screen, look for the view selector beside MMathEn. Press F1 anywhere to return here."},

  {"Playback and loops", "waveform seek repeat recording loop markers A-B selection play pause stop",
   "Repeat a phrase in a WAV file.",
   {"Open a WAV or choose Demo in Analyzer. Press Space to play or pause.",
    "Click or drag across the waveform beside the time display. J and L move five seconds. Hold Shift for 0.1 second.",
    "At the start press A. Move to the end and press B. Check Loop, then play.",
    "Clear A-B removes the markers. Turn off Loop to stop repeating the recording."},
   "If the selection is too short to loop, move the markers apart or shorten the crossfade in Settings. To loop bars of a score, see Passages and copies."},

  {"Equalizer", "eq bass treble parametric graphic match Q filter frequency band headroom analyzer",
   "Compare a change in tone with the original sound.",
   {"Open a recording and choose EQ. Start in Graphic with EQ on. Move a low band for bass or a high band for brightness.",
    "Choose Parametric to adjust individual frequencies. Drag an enabled node in the spectrum. Use the wheel over a node to change Q. Higher Q affects a narrower band.",
    "Set up EQ A, then switch to EQ B. The first switch copies A. Change B and alternate between the two to compare.",
    "For Match, choose a second WAV as a reference. Adjust the amount to bring the two recordings closer in tone."},
   "Auto headroom lowers the level to leave space for boosts. EQ Volume affects exports. The volume at the top of the window only affects listening."},

  {"Dynamics and meters", "compressor limiter loudness volume lufs peak clipping gain attack release de-esser",
   "Tame loud peaks while keeping softer notes clear.",
   {"Open Dynamics while a loud section plays. Turn on the compressor and lower the threshold until the loudest notes show some gain reduction.",
    "Ratio controls how strongly those notes are reduced. Attack controls how quickly compression starts. Release controls how quickly it lets go.",
    "Use the limiter to catch remaining peaks. Lower the level if the clip light comes on.",
    "Reset meters before measuring a whole track. Integrated loudness (I) averages the program. True peak (TP) estimates peaks between samples."},
   "Compare at similar listening levels. Mute sound leaves the meters running."},

  {"Pitch and time", "pitch/time tempo transpose semitone speed slow down faster render PSOLA PGHI vocoder",
   "Slow down a recording for practice without changing its key.",
   {"Open a WAV, then choose Pitch/Time. Leave Pitch at zero and set Tempo to 75% for three-quarter speed.",
    "Try PSOLA for a single voice or solo line. Try Hybrid for a mix with drums.",
    "Choose Render and wait for the result. Play the passage and compare. Revert to original restores the source recording.",
    "To change key, set Pitch in semitones. An octave is 12 semitones. Save the result in Settings with Export WAV."},
   "Rendering changes the working audio and clears repair history. Export any repair you want to keep first."},

  {"Repair a recording", "noise reduction hum hiss click cough repair undo spectral spectrogram",
   "Reduce steady noise or soften one unwanted sound.",
   {"For steady noise, mark an interval containing only the noise with A and B. In Repair, choose Learn noise profile.",
    "Start with a small Reduction and choose Apply noise reduction. Listen for lost detail.",
    "For a single sound, hold Shift and drag a box around it in the whole-track spectrogram. Set Gain in box and choose Apply to box.",
    "Use Undo last repair and Redo repair to compare. There is one repair history step."},
   "Export a separate WAV in Settings before loading a different recording or changing pitch or tempo."},

  {"Export audio", "save wav file settings selection clip export A-B normalization stereo svg",
   "Write the recording or one excerpt to a new file.",
   {"For the entire recording, open Analyzer and choose Settings, then Export WAV (24-bit).",
    "For an excerpt, set A before B and choose Export A-B. Loop can be off. The end marker is excluded.",
    "Choose a writable folder and a new filename. Wait for the export result. Cancel export stops an unfinished render.",
    "For a score, use Export WAV in Arrange. To keep editing it later, also use Save."},
   "Listening volume and mute do not change the export. In Analyzer the EQ and dynamics settings are included."},

  {"Tune an instrument", "tuner tuning mic microphone guitar mandolin mandola strings calibration input cents sharp flat",
   "Bring one string or note into tune.",
   {"Choose Music & tuner and pick your Instrument and Tuning. Select Microphone to listen to a live input. Check the Device and input level.",
    "Use Auto strings or Auto courses and play one open string at a time. Choose a string or position to lock the target. Chromatic follows the nearest note.",
    "A negative reading in cents means flat. Raise the pitch. A positive reading means sharp. Lower the pitch. Aim for zero.",
    "If the meter jumps, damp the other strings and let the attack settle. Check the A4 reference in Tuning settings."},
   "Select Recording to leave the microphone. The live input feeds the meter without playing back through the speakers."},

  {"Play an instrument", "piano keyboard chords scales guitar bass ukulele violin cello viola mandolin fingerboard sound orchestra small ensembles reeds low brass mallet trio chamber pizzicato low strings horn and winds flute and harp flute and violins felt piano muted strings muted trumpet damped harp section players violin duo cello choir flute duo horn choir low woodwinds alto flute english horn bass clarinet contrabassoon",
   "Play notes, chords and scales without a microphone.",
   {"In Music & tuner, choose Piano or Orchestra under Instrument. Pick a Sound, enable Play on click and select a key.",
    "Try Hear chord tones or Arpeggio. In Scale practice, choose Play up or Play down.",
    "On a string instrument, choose a position on the Fingerboard. Use Hear note or Hear open strings. A course is a pair of strings.",
    "Try Section players for a Violin duo, Cello choir, Flute duo or Horn choir. Low woodwinds includes Alto flute, English horn, Bass clarinet and Contrabassoon."},
   "Instrument chooses the controls and the default voice. Sound changes the voice without changing the instrument layout."},

  {"Arrange a score", "arranger orchestra create new blank tracks song layers instruments mixer pan solo humanize hall swing triplet straight offbeat",
   "Build a piece with up to 48 tracks and 128 bars.",
   {"Choose Example for four tracks, Orchestra for Northwind or Blank for one empty piano part. Ctrl+Z restores the previous score.",
    "Choose a row and a cell. Click a piano key to enter a note. Press Space to play the mix and again to stop.",
    "Use Add track for a new part or Duplicate for a copy. Use Sound to choose the instrument. Up and Down move the part in the lineup.",
    "Set Level and Pan per part. Solo overrides Mute. Try Swing at 50% for straight eighths or 67% for a triplet feel. Humanize varies the attacks. Hall adds room reflections."},
   "Play mix renders a snapshot. Press it again to hear changes you make during playback. Use Save for an editable score."},

  {"Arranging notes", "step entry write eighth offbeat beats length hold accent legato staccato tremolo voicing touch swell roll up down rolled chord let ring overlap marcato breath vibrato tenuto spiccato bouncing bow portamento slide grace up down ornament",
   "Enter a melody or chord progression.",
   {"Choose a track and cell. A number marks a beat. The & marks the second eighth of a beat. Swing moves it later.",
    "Click a piano key. Choose a single note or chord in Voicing. Turn on Play on click to audition each entry, or use Hear for one cell.",
    "Set Step entry to Beat or Eighth to advance after each click. Off stays on the same cell. Left and Right move one cell. Delete clears it.",
    "Beats sets the hold. Choose Portamento on a single note to slide from a connected note within an octave. Grace up starts a semitone below, Grace down a semitone above."},
   "Try Vibrato or Swell on a held note. Breath leaves space and Let ring allows overlap. Roll up and Roll down spread a chord."},

  {"Passages and copies", "arrange bars loop range copy repeat follow passage move extend pages transpose semitones key dynamics touch shape the middle peak dip crescendo diminuendo decrescendo set style articulation shape tempo speed bpm ritardando accelerando slow down",
   "Rehearse, copy or change several bars together.",
   {"Open Passage in Arrange. Choose the first and last bars, including both ends. Check Play this range only and turn on Loop to rehearse.",
    "Copy bars replaces notes and tempo. Check Selected track only to keep the destination tempo. In a one-track score, check Keep destination tempo.",
    "For a key change, choose Transpose, set the semitones and apply. Chords move together. The kit, snare and sleigh bells stay on their keys.",
    "In Shape dynamics, turn on Shape the middle for a peak or dip. Set three touch values across at least three attacks. Shape tempo changes BPM for every track."},
   "Set style applies an articulation to eligible attacks. Rolls affect chords. Slides and grace notes need single notes. Ctrl+Z undoes the whole edit."},

  {"Save and reopen", "save open export mix score mmusic wav project files recover unsaved version",
   "Keep both the music you can edit and the audio you can share.",
   {"In Arrange, choose Save or press Ctrl+S. Choose a name for the editable .mmusic file.",
    "Open or drop a .mmusic file. Keep a copy for older apps. Low woodwinds, Portamento and grace notes use score version 8.",
    "Choose Export WAV for a stereo recording at 48 kHz and 24 bits. The mix uses all active bars, including those outside a rehearsal range.",
    "If a part is missing, check its level, Mute and Solo. If the file cannot be written, choose another name in a writable folder."},
   "A WAV contains mixed sound. Keep the .mmusic file to change individual notes and instruments."},

  {"Reference recordings", "reference suite tsv speech spoken words guitar chords accuracy collection",
   "Compare measured notes or words with labeled recordings.",
   {"Choose Reference recordings, then Open reference suite. Select reference-suite.tsv from a prepared collection.",
    "Keep the collection files together so the app can find the recordings. Choose Guitar chords, Guitar pitch or Spoken words.",
    "Choose a recording. Wait for analysis, then compare what was expected with the measured result.",
    "Use Space to play or pause. Click the timeline to inspect a passage."},
   "The collection is optional. To play a regular WAV, use Open WAV in Analyzer. To play instruments, choose Music & tuner."},

  {"No sound", "silent mute muted quiet audio output device troubleshooting can't hear silence microphone input",
   "Check the signal one step at a time.",
   {"If the top bar says MUTED, choose Unmute sound. Raise the listening volume a little. Check the output selected in your system sound settings.",
    "In Analyzer choose Recording, then Demo. Press Play if paused. If meters move but you hear nothing, check the system mixer and output device.",
    "In Arrange, check for hidden notes, a limited playback range, a soloed track, muted parts or Level at zero. Try Hear on a filled cell.",
    "For live tuning, choose Microphone. Use Refresh and choose a Device. Play one string and watch the input meter."},
   "The microphone is intentionally silent at the output. Use Play on click to hear instrument previews."},

  {"Keyboard shortcuts", "keys arrows shortcuts hotkeys ctrl zoom resize text size keyboard help",
   "Use the keyboard while you work.",
   {"F1 opens or closes Help. Esc closes it. Ctrl+F focuses search here. Ctrl with + or - resizes text. Ctrl+0 resets it.",
    "In a recording, Space plays or pauses. J and L seek five seconds. Hold Shift for 0.1 second. A and B mark a selection in Analyzer or Music & tuner.",
    "In Arrange, Space plays or stops. Left and Right move one cell. Hold Shift to move a bar. Up and Down select a track. Delete or Backspace clears a cell.",
    "Ctrl+O opens a file. In Arrange, Ctrl+S saves a score, Ctrl+Z undoes and Ctrl+Y redoes."},
   "Tab moves focus between controls. Enter activates a focused button. Finish typing or dismiss a popup before using playback or editing shortcuts."},

  {"Player Builder", "physical models modeled custom player performance preview settings sliders instruments sax drum kit snare celesta mmplayer auto source blend recorded",
   "Shape a modeled instrument and use it in a score.",
   {"In Arrange, choose an instrument under Sound. For paired instruments, Auto chooses by pitch and decay and blends compatible sounds.",
    "Choose Edit player to open this track's settings. Adjust a slider and press Compare to hear the built-in player followed by yours.",
    "Use on track selects your player. Save the score to keep your settings with the music. You can change Source and switch back without losing them.",
    "To reuse a player separately, save it with a name in My players. Export a .mmplayer file to share it and use Import to bring one back."},
   "Older scores keep their original sound. Choose Auto under Source to try the new sound on a track."}
};
static_assert(std::size(topics)==Count);

constexpr bool contains(std::string_view text, std::string_view word, bool whole=false) {
  const auto lower=[](char c){ return c>='A' && c<='Z' ? c+('a'-'A') : int(c); };
  for (std::size_t pos=0; pos+word.size()<=text.size(); ++pos) {
    std::size_t i=0;
    while (i<word.size() && lower(text[pos+i])==lower(word[i])) ++i;
    if (i==word.size() && (!whole || ((pos==0 || text[pos-1]==' ') &&
                                     (pos+i==text.size() || text[pos+i]==' ')))) return true;
  }
  return false;
}

// Every search word must match. Prefer titles and keywords to passing
// mentions in instructions. Equal scores retain the order above.
inline int relevance(const Topic& topic, std::string_view query) {
  int score=0;
  bool indexed=true;
  while (!query.empty()) {
    const auto n=query.find_first_of(" \t");
    const auto word=query.substr(0,n);
    query.remove_prefix(n==query.npos ? query.size() : n+1);
    if (word.empty()) continue;
    if (contains(topic.title,word)) score+=4;
    // A query like "let ring" should outrank fragments of "mallet" and "strings".
    else if (contains(topic.keywords,word,true)) score+=3;
    else if (contains(topic.keywords,word)) score+=2;
    else {
      indexed=false;
      bool found=contains(topic.goal,word) || contains(topic.tip,word);
      for (const char* step : topic.steps) if (contains(step,word)) found=true;
      if (!found) return -1;
    }
  }
  return score+(indexed ? 1 : 0);
}

struct Results {
  std::array<int,Count> ids{};
  int count=0;
  explicit Results(std::string_view query) {
    std::array<int,Count> rank{};
    for (int i=0;i<Count;++i) {
      rank[i]=relevance(topics[i],query);
      if (rank[i]<0) continue;
      int j=count++;
      while (j && rank[ids[j-1]]<rank[i]) { ids[j]=ids[j-1]; --j; }
      ids[j]=i;
    }
  }
};
}  // namespace app::help

#pragma once
#include "arrangement.h"
#include "desktop_style.h"
#include "piano_panel.h"
#include <cstdio>
#include <deque>
#include <utility>

namespace app::music {
struct ArrangePanel {
  enum class Action { None, Play, Stop, Listen, Save, Open, Export, EditPlayer };
  Arrangement score = exampleArrangement(), saved = score;
  std::deque<Arrangement> undo, redo;
  int track = 0, tick = 0;
  enum Step { Off, BeatStep, EighthStep };
  int stepEntry = Off, keyboardLow = 60;
  bool keepKeyboardVisible = false;
  int stepTicks() const { return stepEntry==EighthStep ? 1 : stepEntry==BeatStep ? 2 : 0; }
  bool lastStep() const { return tick+stepTicks()>=score.bars*8; }
  std::optional<int> auditionTick;
  // Step entry can move the selection before the mixer receives Listen.
  int listenTick() { return std::exchange(auditionTick,std::nullopt).value_or(tick); }
  int fromBar = 1, throughBar = 4, destination = 5;
  enum PassageEdit { Copy, Transpose, Dynamics, ChangeStyle, Tempo };
  int firstBpm = 112, lastBpm = 112;
  bool clearTempo = false;
  bool useMiddleTouch = false;
  int middleTouch = 90;
  int passageEdit = Copy, semitones = 2, firstTouch = 45, lastTouch = 90, passageStyle = Swell;
  bool pitchRejected = false;
  bool singleTrack = false, useRange = false, follow = true, reveal = true;
  BarRange playbackRange() const {
    return useRange ? BarRange{fromBar-1,throughBar} : BarRange{0,score.bars};
  }
  void clampSelection() {
    track=std::clamp(track,0,score.tracks()-1);
    tick=std::clamp(tick,0,score.bars*8-1);
    fromBar=std::clamp(fromBar,1,score.bars);
    throughBar=std::clamp(throughBar,fromBar,score.bars);
  }
  void resetSelection() {
    track=tick=0;
    keyboardLow=keys.root=60;
    keepKeyboardVisible=false;
    auditionTick.reset();
    follow=reveal=true;
    fromBar=1;
    throughBar=std::min(4,score.bars);
    destination=throughBar+1;
    passageEdit=Copy;
    singleTrack=false;
    useRange=false;
    dragStart.reset();
  }
  bool repeat = false;
  Explorer keys;
  std::string message;
  static constexpr ImVec4 colors[] = {{.35f,.85f,.73f,1}, {.55f,.75f,1,1},
                                     {1,.77f,.42f,1}, {.8f,.64f,1,1}};

  static ImVec4 colorFor(int t) { return colors[t%std::size(colors)]; }

  void remember(const Arrangement& previous) {
    if (score == previous) return;
    if (undo.size() >= 64) undo.pop_front();
    undo.push_back(previous);
    redo.clear();
    message.clear();
  }

  bool applyPlayer(mmathen::PlayerInstrument instrument, const PlayerSettings& values) {
    const Voice voice = playerVoice(instrument);
    if (!modeled(voice) || !validPlayer(voice, values)) return false;
    clampSelection();
    auto& part=score.parts[track];
    if (part.voice==voice && samePlayer(voice,part.player,values)) {
      message="Track "+std::to_string(track+1)+" already uses these player settings.";
      return true;
    }
    const auto old = score;
    part.voice = voice;
    part.automatic = false;
    part.player = values;
    remember(old);
    message = "Applied " + std::string(voiceName(voice)) + " to track " + std::to_string(track+1) +
              ". Save the score to keep this sound. My players is saved separately.";
    reveal = true;
    return true;
  }

  void replace(const Arrangement& next) {
    const auto old = score;
    score = next;
    remember(old);
    resetSelection();
  }

  void history(bool back) {
    auto& from = back ? undo : redo;
    if (from.empty()) return;
    (back ? redo : undo).push_back(score);
    score = from.back();
    from.pop_back();
    clampSelection();
    reveal=true;
    message.clear();
  }

  void editKeys() {
    // Reserve arrow keys only while editing the score. Tab navigation,
    // text fields, popups and active sliders keep their normal shortcuts.
    const auto move=[](ImGuiKeyChord chord) {
      return ImGui::Shortcut(chord,ImGuiInputFlags_RouteGlobal | ImGuiInputFlags_Repeat);
    };
    const int across=move(ImGuiKey_RightArrow)-move(ImGuiKey_LeftArrow);
    const int bars=move(ImGuiMod_Shift | ImGuiKey_RightArrow)-move(ImGuiMod_Shift | ImGuiKey_LeftArrow);
    const int vertical=move(ImGuiKey_DownArrow)-move(ImGuiKey_UpArrow);
    if (across || bars || vertical) {
      const int bar=std::clamp(tick/8+bars,0,score.bars-1);
      tick=std::clamp(bar*8+tick%8+across,0,score.bars*8-1);
      track=std::clamp(track+vertical,0,score.tracks()-1);
      follow=false;
      reveal=true;
    }
    if (ImGui::Shortcut(ImGuiKey_Delete,ImGuiInputFlags_RouteGlobal) ||
        ImGui::Shortcut(ImGuiKey_Backspace,ImGuiInputFlags_RouteGlobal))
      score.parts[track].at(tick)={};
  }

  const char* mixHint() const {
    const auto range=playbackRange();
    const int first=range.first*8, last=range.end*8;
    const BeatGrid timing(score,48000);
    bool notes=false, inRange=false;
    for (int t=0;t<score.tracks();++t) {
      const auto& part=score.parts[t];
      for (int i=0;i<score.bars*8;++i) {
        if (!part.at(i).root) continue;
        notes=true;
        if (i>=last || (i<first && !timing.carriesInto(score,t,i,first,true))) continue;
        if (score.audible(t)) return nullptr;
        inRange=true;
      }
    }
    if (!notes) return "Click the piano below to add your first note. Turn on Step entry to move after each click.";
    if (!inRange) return "No notes in these bars. Change the range in Passage.";
    return "The tracks with notes are silent. Check Solo, Mute and Level.";
  }

  static std::string label(Beat cell) {
    if (!cell.root) return "-";
    constexpr const char* names[] = {"Maj","min","7","M7","m7","dim","sus2","sus4"};
    static_assert(std::size(names)==std::size(qualities));
    return tuner::note(cell.root) + (cell.chord >= 0 ? std::string("\n")+names[cell.chord] : "");
  }

  static float soundWidth() {
    float width = 0;
    for (const auto& v : voices) width = std::max(width, ui::buttonWidth(v.name));
    return width + ImGui::GetFrameHeight() + ImGui::GetStyle().ScrollbarSize + 2;
  }

  void trackControls() {
    const auto width = soundWidth() + ImGui::CalcTextSize("48  ").x;
    ImGui::SetNextItemWidth(width);
    const auto name=[&](int t) { return std::to_string(t+1)+"  "+trackSound(score.parts[t]); };
    if (ImGui::BeginCombo("##track",name(track).c_str(),ImGuiComboFlags_HeightLarge)) {
      for (int t=0;t<score.tracks();++t) {
        if (ImGui::Selectable(name(t).c_str(),track==t)) { track=t; reveal=true; }
        if (track==t) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
    const auto action=[](const char* name,bool enable) {
      ui::sameLineIfFits(ui::buttonWidth(name));
      ImGui::BeginDisabled(!enable);
      const bool clicked=ImGui::Button(name);
      ImGui::EndDisabled();
      return clicked;
    };
    if (action("Add track",score.tracks()<maxParts) && score.addTrack(track,false)) {
      ++track;
      score.parts[track].automatic=true;
      reveal=true;
    }
    if (action("Duplicate",score.tracks()<maxParts) && score.addTrack(track,true)) { ++track; reveal=true; }
    if (action("Up",track>0) && score.moveTrack(track,track-1)) { --track; reveal=true; }
    if (action("Down",track+1<score.tracks()) && score.moveTrack(track,track+1)) { ++track; reveal=true; }
    if (action("Remove",score.tracks()>1) && score.removeTrack(track)) { clampSelection(); reveal=true; }
    ui::sameLineIfFits(ImGui::CalcTextSize("48 / 48 tracks").x);
    ImGui::TextDisabled("%d / %d tracks",score.tracks(),maxParts);
  }

  void passageControls() {
    ui::caption("Use bar numbers, including both ends.");
    const auto slider=[](const char* id,int& value,int lo,int hi,const char* label) {
      ImGui::SetNextItemWidth(-1);
      return ImGui::SliderInt(id,&value,lo,hi,label,ImGuiSliderFlags_AlwaysClamp);
    };
    const int oldFirst=fromBar, oldLast=throughBar;
    if (slider("##from",fromBar,1,score.bars,"First bar %d")) pitchRejected=false;
    throughBar=std::max(fromBar,throughBar);
    if (slider("##through",throughBar,fromBar,score.bars,"Last bar %d")) pitchRejected=false;
    ImGui::Checkbox("Play this range only",&useRange);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Loop repeats the range. WAV export always uses the full score.");
    ImGui::Separator();
    constexpr const char* tools[]={"Copy bars","Transpose","Shape dynamics","Set style","Shape tempo"};
    ImGui::SetNextItemWidth(-1);
    const bool changed=ImGui::Combo("##passage-edit",&passageEdit,tools,IM_ARRAYSIZE(tools));
    if (changed) pitchRejected=false;
    if (passageEdit==Tempo && (changed || oldFirst!=fromBar || oldLast!=throughBar || ImGui::IsWindowAppearing())) {
      firstBpm=score.bpmAt(8*(fromBar-1));
      lastBpm=score.bpmAt(8*throughBar-1);
      clearTempo=false;
    }
    const bool canLimit=passageEdit==Copy || (passageEdit!=Tempo && score.tracks()>1);
    if (canLimit && ImGui::Checkbox(score.tracks()==1 ? "Keep destination tempo" : "Selected track only",
                                    &singleTrack)) pitchRejected=false;
    const int part=canLimit && singleTrack ? track : -1;
    const int from=fromBar-1, count=throughBar-from;
    if (passageEdit==Tempo) ImGui::TextWrapped("All tracks  /  Base tempo %d BPM",score.bpm);
    else if (part>=0 || score.tracks()==1) ImGui::TextWrapped("Track %d  /  %s",track+1,trackSound(score.parts[track]));
    else ImGui::TextWrapped("All %d tracks, including muted parts",score.tracks());
    bool enabled=true;
    if (passageEdit==Copy) {
      destination=std::clamp(destination,1,maxBars-count+1);
      slider("##dest",destination,1,maxBars-count+1,"Copy to bar %d");
      ui::caption(part<0 ? "Copies notes and tempo, replacing the destination." :
                          "Copies notes only. The destination tempo stays the same.");
      enabled=destination!=fromBar;
    } else if (passageEdit==Tempo) {
      ImGui::Checkbox("Use base tempo",&clearTempo);
      ImGui::BeginDisabled(clearTempo);
      slider("##first-bpm",firstBpm,48,200,"First %d BPM");
      slider("##last-bpm",lastBpm,48,200,"Last %d BPM");
      ImGui::EndDisabled();
      ui::caption(clearTempo ? "Removes tempo changes in these bars." :
        "The tempo changes on each eighth note. Set both speeds alike for a steady tempo.");
      if (clearTempo) enabled=std::any_of(score.tempo.begin()+8*from,score.tempo.begin()+8*throughBar,
                                         [](int speed){return speed!=0;});
    } else {
      if (passageEdit==ChangeStyle) {
        ImGui::SetNextItemWidth(-1);
        ImGui::Combo("##passage-style",&passageStyle,styles,IM_ARRAYSIZE(styles),12);
      }
      const bool chordsOnly=passageEdit==ChangeStyle && rolledChord(passageStyle);
      bool notes=false;
      for (int i=0; i<score.tracks() && !notes; ++i) {
        if ((part>=0 && i!=part) || (passageEdit==Transpose && unpitched(score.parts[i].voice))) continue;
        for (int t=8*from; t<8*throughBar; ++t) {
          const auto& cell=score.parts[i].at(t);
          if (cell.root && (passageEdit!=ChangeStyle || score.parts[i].acceptsStyle(t,passageStyle))) {
            notes=true;
            break;
          }
        }
      }
      enabled=notes;
      if (passageEdit==Transpose) {
        if (slider("##semitones",semitones,-24,24,"%+d semitones")) pitchRejected=false;
        enabled=enabled && semitones!=0;
        ui::caption("Moves notes and chords together. Skips the drum kit, snare and sleigh bells.");
        if (pitchRejected) ImGui::TextWrapped("A note would fall outside A0 to C8. Choose a smaller shift.");
      } else if (passageEdit==Dynamics) {
        slider("##first-touch",firstTouch,0,100,"First touch %d%%");
        ImGui::Checkbox("Shape the middle",&useMiddleTouch);
        if (useMiddleTouch) slider("##middle-touch",middleTouch,0,100,"Middle touch %d%%");
        slider("##last-touch",lastTouch,0,100,"Last touch %d%%");
        ui::caption(useMiddleTouch ? "The middle lands on the nearest interior attack. Use three or more attack times." :
                    "Replaces touch from the first attack to the last. A single attack uses First touch.");
      } else if (passageStyle==LetRing) {
        ui::caption("Notes can overlap until their written hold or natural release ends.");
      } else if (passageStyle==Breath) {
        ui::caption("Tapers the phrase and leaves space before the next attack.");
      } else if (passageStyle==Marcato) {
        ui::caption("A strong attack settles into a shorter, softer body.");
      } else if (passageStyle==Vibrato) {
        ui::caption("Pitch begins to move after the attack. Try sustained strings or winds.");
      } else if (passageStyle==Tenuto) {
        ui::caption("Give each note weight through its full length.");
      } else if (passageStyle==Spiccato) {
        ui::caption("Short strokes with a quick lift, like a bouncing bow.");
      } else if (passageStyle==Portamento) {
        ui::caption("Glide between connected single notes up to an octave apart. Skips chords and gaps.");
      } else if (graceNote(passageStyle)) {
        ui::caption("A short, lighter note approaches each single pitch by a semitone. Skips chords and drums.");
      } else if (chordsOnly) {
        ui::caption("Rolls each chord from one end to the other. Leaves single notes unchanged.");
      } else if (passageStyle>=Swell && passageStyle<=Diminuendo) {
        ui::caption("Shapes each note separately. Try a long hold on strings, winds or brass.");
      } else {
        ui::caption("Replaces the style on each note and chord starting in these bars.");
      }
      if (!notes) ImGui::TextWrapped("%s",chordsOnly ? "No chords start in these bars." : "No matching notes start in these bars.");
    }
    ImGui::BeginDisabled(!enabled);
    constexpr const char* actions[]={"Copy bars","Apply transpose","Apply dynamics","Apply style","Apply tempo"};
    if (ImGui::Button(actions[passageEdit])) {
      if (passageEdit==Copy) score.copyBars(from,count,destination-1,part);
      else if (passageEdit==Transpose) pitchRejected=!score.transposeBars(from,count,semitones,part);
      else if (passageEdit==ChangeStyle) score.setStyle(from,count,passageStyle,part);
      else if (passageEdit==Tempo) score.shapeTempo(from,count,clearTempo ? 0 : firstBpm,clearTempo ? 0 : lastBpm);
      else score.rampTouch(from,count,firstTouch,lastTouch,part,useMiddleTouch ? middleTouch : -1);
      if (!pitchRejected) {
        tick=8*(passageEdit==Copy ? destination-1 : from);
        follow=false;
        ImGui::CloseCurrentPopup();
      }
    }
    ImGui::EndDisabled();
  }

  void grid(int playing) {
    const BeatGrid timing(score,48000);
    const float u=ui::unit();
    const float gap=std::round(5*u);
    const auto width=ImGui::GetContentRegionAvail().x-ImGui::GetStyle().ScrollbarSize;
    float nameWidth=0;
    for (const auto& v:voices) nameWidth=std::max(nameWidth,ImGui::CalcTextSize(v.name).x);
    nameWidth+=ImGui::CalcTextSize("48  ").x+16*u;
    const auto minCell=ImGui::CalcTextSize(score.bars>=100 ? "Bar 128" : "Bar 64").x+9*u;
    const int ticks=score.bars*8;
    const int available=std::max(1,int((width-nameWidth)/(gap+minCell)));
    const int page=std::min(ticks,available>=8 ? 8*std::min(4,available/8) : available>=4 ? 4 : available);
    const int focus=follow && playing>=0 ? std::min(ticks-1,playing) : tick;
    const int start=focus/page*page;
    const int end=std::min(start+page,ticks);
    const float step=std::max(1.f,std::floor((width-nameWidth)/page-gap));
    const float height=2*ImGui::GetTextLineHeight()+10;
    auto jump=[&](int target) { tick=std::clamp(target,0,score.bars*8-1); follow=false; };
    ImGui::BeginDisabled(start==0);
    if (ImGui::Button("< Page")) jump(start-page);
    ImGui::EndDisabled();
    ui::sameLineIfFits(ui::buttonWidth("Page >"));
    ImGui::BeginDisabled(end>=ticks);
    if (ImGui::Button("Page >")) jump(end);
    ImGui::EndDisabled();
    ui::sameLineIfFits(180*u);
    ImGui::SetNextItemWidth(180*u);
    int bar=focus/8+1;
    if (ImGui::SliderInt("##jump",&bar,1,score.bars,"Go to bar %d",ImGuiSliderFlags_AlwaysClamp)) jump((bar-1)*8);
    ui::sameLineIfFits(ui::checkWidth("Follow"));
    ImGui::Checkbox("Follow",&follow);
    ui::sameLineIfFits(ui::buttonWidth("Passage..."));
    if (ImGui::Button("Passage...")) {
      pitchRejected=false;
      ImGui::OpenPopup("passage");
    }
    ImGui::SetNextWindowSize({std::min(356*u,ImGui::GetIO().DisplaySize.x-20),0});
    if (ImGui::BeginPopup("passage")) {
      passageControls();
      ImGui::EndPopup();
    }
    if (useRange) {
      ui::sameLineIfFits(ImGui::CalcTextSize("Play bars 128 to 128").x);
      ImGui::TextColored(ui::accent,"Play bars %d to %d",fromBar,throughBar);
    }
    if (playing>=0) {
      ui::sameLineIfFits(165*u);
      ImGui::TextColored(ui::accent,"Bar %d   Beat %d%s",playing/8+1,playing%8/2+1,playing%2 ? " &" : "");
    }
    // Recompute after a possible length extension in Copy bars next frame.
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,{gap,gap});
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,{3*u,2.f});
    const auto left=ImGui::GetCursorPosX();
    ui::caption("TRACK");
    for (int i=start; i<end; ++i) {
      ImGui::SameLine(left+nameWidth+gap+(i-start)*(step+gap));
      const auto color=playing==i ? ui::accent : ui::muted;
      if (i%8==0) ImGui::TextColored(ui::accent,"Bar %d",i/8+1);
      else ImGui::TextColored(color,i%2 ? "  &" : "  %d",1+i%8/2);
    }
    const auto rows=std::min(6,score.tracks());
    if (ImGui::BeginChild("score-rows",{0,rows*(height+gap)},0,ImGuiWindowFlags_NoBackground)) {
      for (int t=0; t<score.tracks(); ++t) {
        ImGui::PushID(t);
        const auto& part=score.parts[t];
        const auto c=colorFor(t);
        const bool audible=score.audible(t);
        ImGui::PushStyleColor(ImGuiCol_Text,audible ? c : ui::muted);
        std::string name=std::to_string(t+1)+"  "+trackSound(part);
        if (ImGui::Button(name.c_str(),{nameWidth,height})) track=t;
        ImGui::PopStyleColor();
        if (track==t) {
          if (reveal) ImGui::SetScrollHereY(.5f);
          const auto a=ImGui::GetItemRectMin();
          ImGui::GetWindowDrawList()->AddLine({a.x+2,a.y+4},{a.x+2,a.y+height-4},ImGui::GetColorU32(c),3);
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Track %d  /  %s",t+1,!audible ? "Silent" :
            score.solo==t ? "Solo" : "Playing in mix");
        for (int i=start; i<end; ++i) {
          ImGui::SameLine();
          ImGui::PushID(i);
          const Beat& cell=part.at(i);
          const bool current=t==track && tick==i;
          const auto tint=[&](float f) {return ImVec4(c.x*f,c.y*f,c.z*f,1);};
          const bool bright=current || playing==i;
          const auto blank=i%2 ? ImVec4(.078f,.112f,.15f,1) : ImVec4(.115f,.15f,.195f,1);
          ImGui::PushStyleColor(ImGuiCol_Button,bright ? tint(current ? 1.f : .78f) :
                                cell.root && audible ? tint(.37f) : blank);
          ImGui::PushStyleColor(ImGuiCol_ButtonHovered,tint(.55f));
          ImGui::PushStyleColor(ImGuiCol_Text,bright ? ImVec4(.035f,.06f,.1f,1) : audible && cell.root ? ImVec4(1,1,1,1) : ui::muted);
          if (ImGui::Button((label(cell)+"###beat").c_str(),{step,height})) { track=t; tick=i; if (playing>=0) follow=false; }
          ImGui::PopStyleColor(3);
          const auto a=ImGui::GetItemRectMin(), b=ImGui::GetItemRectMax();
          auto* draw=ImGui::GetWindowDrawList();
          if (i%8==0) draw->AddLine({a.x-2,a.y+3},{a.x-2,b.y-3},IM_COL32(136,159,175,142),1);
          if (!cell.root) {
            for (int j=i-1; j>=0 && j>=i-carryTicks; --j) {
              if (part.at(j).root && timing.carriesInto(score,t,j,i)) {
                draw->AddLine({a.x,b.y-5},{b.x-3,b.y-5},ImGui::GetColorU32(audible ? c : ui::muted),2);
                break;
              }
            }
          }
          if (playing==i) draw->AddLine({a.x,b.y-1},{b.x,b.y-1},IM_COL32_WHITE,3);
          if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s  /  Bar %d, beat %d%s\n%s  %s  %s",trackSound(part),i/8+1,1+i%8/2,
                              i%2 ? " &" : "",cell.root ? tuner::note(cell.root).c_str() : "No attack",
                              cell.chord>=0 && cell.root ? qualities[cell.chord].name : "",
                              cell.root ? styles[cell.style] : "");
          }
          ImGui::PopID();
        }
        ImGui::PopID();
      }
      reveal=false;
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
  }

  static const char* instrumentName(Voice v) {
    if (const auto* pair=voicePair(v)) return pair->name;
    switch (v) {
      case Voice::ModelHarpsichord: return "Harpsichord";
      case Voice::ModelElectricGuitar: return "Electric guitar";
      case Voice::ModelCelesta: return "Celesta";
      case Voice::ModelHandbells: return "Handbells";
      case Voice::ModelSnare: return "Snare drum";
      case Voice::ModelKit: return "Drum kit";
      case Voice::ModelSleigh: return "Sleigh bells";
      case Voice::ModelAltoSax: return "Alto saxophone";
      default: return voiceName(v);
    }
  }
  static const char* trackSound(const Part& part) {
    return part.automatic || !voicePair(part.voice) ? instrumentName(part.voice) : voiceName(part.voice);
  }

  void mixer(Action& action, bool busy) {
    auto& part = score.parts[track];
    ImGui::TextColored(colorFor(track),"TRACK %d",track+1);
    ui::sameLineIfFits(ui::buttonWidth("Mute"));
    if (ui::button("Mute",part.muted && score.solo!=track)) {
      part.muted = score.solo==track || !part.muted;
      if (score.solo==track) score.solo=-1;
    }
    ui::sameLineIfFits(ui::buttonWidth("Solo"));
    if (ui::button("Solo",score.solo==track)) score.solo=score.solo==track ? -1 : track;
    const auto* current=voicePair(part.voice);
    if (ImGui::BeginCombo(ui::field("Sound",soundWidth()).c_str(),
                          instrumentName(part.voice),ImGuiComboFlags_HeightLarge)) {
      for (const auto& item : voices) {
        const auto* pair=voicePair(item.voice);
        if (pair && modeled(item.voice)) continue;
        if (item.voice==Voice::FeltPiano) ImGui::SeparatorText("Mutes and felt");
        if (item.voice==Voice::ViolinDuo) ImGui::SeparatorText("Section players");
        if (item.voice==Voice::AltoFlute) ImGui::SeparatorText("Low woodwinds");
        if (item.voice==Voice::ChamberStrings) ImGui::SeparatorText("Small ensembles");
        const bool here = item.voice == (current ? current->recording : part.voice);
        if (ui::wrappedSelectable(instrumentName(item.voice), here) && !here) {
          part.voice=item.voice;
          part.automatic=pair!=nullptr;
          part.player.clear();
        }
        if (here) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
    if (const auto* pair=voicePair(part.voice)) {
      const bool section=pair->recording==Voice::Cello || pair->recording==Voice::Viola;
      const char* options[]={"Auto",section ? "Section" : "Recording",section ? "Solo player" : "Player"};
      int source=part.automatic ? 0 : modeled(part.voice) ? 2 : 1;
      if (ImGui::Combo(ui::field("Source",ui::comboWidth(options),false).c_str(),&source,options,3)) {
        part.automatic=source==0;
        part.voice=source==2 ? pair->model : pair->recording;
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Auto chooses by pitch and decay, blending compatible sounds.\n"
                          "Choose a single source to hear it on its own.");
      ui::sameLineIfFits(ui::buttonWidth("Edit player..."));
    }
    if (modeled(part.model())) {
      ImGui::BeginDisabled(busy);
      if (ImGui::Button("Edit player...")) action=Action::EditPlayer;
      ImGui::EndDisabled();
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("Open this track in Player Builder. Use on track applies the edits.");
    }
    if (!part.player.empty()) {
      ui::caption(modeled(part.voice) ? "Using this track's player settings." :
                  "Custom settings kept. Select the player source to hear them.");
      if (ImGui::Button("Restore built-in player")) part.player.clear();
    }
    if (part.voice==Voice::ModelKit)
      ui::caption("C4 kick, D4 snare, E4 floor tom, F4 and G4 toms, A4 hi-hat, B4 crash.");
    ImGui::SliderInt(ui::field("Level",130*ui::unit(),false).c_str(), &part.level,0,100,"%d%%",ImGuiSliderFlags_AlwaysClamp);
    ui::sameLineIfFits(130*ui::unit()+ui::buttonWidth("Pan"));
    ImGui::SliderInt(ui::field("Pan",130*ui::unit(),false).c_str(), &part.pan,-100,100,"%+d",ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Left -100  /  Center 0  /  Right +100");
    ui::caption("Pan moves the sound left (-) or right (+). Solo overrides mute until you click Solo again.");
    if (!part.level) ui::caption("Raise Level above 0% to hear this track or preview its notes.");
    else if (score.solo>=0 && score.solo!=track)
      ImGui::TextWrapped("Only track %d is soloed. Turn off its Solo to hear other tracks.",score.solo+1);
    else if (!score.audible(track)) ui::caption("Turn off Mute to include this track in the mix. Hear still previews it.");
  }

  void editor(Action& action, bool busy) {
    auto& cell = score.parts[track].at(tick);
    ImGui::TextColored(colorFor(track),"BAR %d   /   BEAT %d%s",tick/8+1,1+tick%8/2,tick%2 ? " &" : "");
    ui::sameLineIfFits(ui::buttonWidth("Hear"));
    ImGui::BeginDisabled(busy || !cell.root || !score.parts[track].level);
    if (ImGui::Button("Hear")) action=Action::Listen;
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("%s",!cell.root ? "Enter a note first." : !score.parts[track].level ?
                        "Raise Level above 0% to hear this note." : "Preview this cell, even if the track is muted.");
    ImGui::EndDisabled();
    ui::sameLineIfFits(ui::buttonWidth("Clear beat"));
    if (ImGui::Button("Clear beat")) cell={};
    ui::sameLineIfFits(ui::buttonWidth("Copy next"));
    ImGui::BeginDisabled(tick+1>=score.bars*8);
    if (ImGui::Button("Copy next")) { score.parts[track].at(tick+1)=cell; ++tick; follow=false; }
    ImGui::EndDisabled();
    const auto button=[&](const char* name,int delta) {
      const int next = (cell.root ? cell.root : 60) + delta;
      ImGui::BeginDisabled(beatNotes({next,cell.chord}).empty());
      if (ImGui::Button(name)) cell.enter(next,stepEntry==EighthStep);
      ImGui::EndDisabled();
    };
    ui::sameLineIfFits(ui::buttonWidth("- octave"));
    button("- octave",-12);
    ui::sameLineIfFits(ui::buttonWidth("+ octave"));
    button("+ octave",12);
    ui::sameLineIfFits(ui::buttonWidth("-1"));
    button("-1",-1);
    ui::sameLineIfFits(ui::buttonWidth("+1"));
    button("+1",1);
    ui::sameLineIfFits(ui::buttonWidth("C#4"));
    if (cell.root) ImGui::TextUnformatted(tuner::note(cell.root).c_str());
    else if (ImGui::Button("C4")) cell.enter(60,stepEntry==EighthStep);
    const char* chord=cell.chord==-1 ? "Single note" : qualities[cell.chord].name;
    if (ImGui::BeginCombo(ui::field("Voicing",180*ui::unit(),false).c_str(),chord)) {
      for (int q=-1;q<int(std::size(qualities));++q) {
        const int root=cell.root ? cell.root : 60;
        ImGui::BeginDisabled(beatNotes({root,q}).empty());
        if (ImGui::Selectable(q<0 ? "Single note" : qualities[q].name,cell.chord==q)) {
          cell.chord=q; cell.enter(root,stepEntry==EighthStep);
        }
        ImGui::EndDisabled();
      }
      ImGui::EndCombo();
    }
    ui::sameLineIfFits(ui::comboWidth(styles)+ui::buttonWidth("Style"));
    ImGui::Combo(ui::field("Style",ui::comboWidth(styles),false).c_str(),&cell.style,styles,IM_ARRAYSIZE(styles),12);
    if (ImGui::IsItemHovered()) {
      if (rolledChord(cell.style)) ImGui::SetTooltip("Choose a chord under Voicing to hear the notes enter in order.");
      else if (cell.style==LetRing) ImGui::SetTooltip("Let the sound continue under later notes on this track.");
      else if (cell.style==Breath) ImGui::SetTooltip("Leave a short breathing space at the end of the note.");
      else if (cell.style==Marcato) ImGui::SetTooltip("Emphasize the attack, then soften and release early.");
      else if (cell.style==Vibrato) ImGui::SetTooltip("Ease into pitch vibrato. Raise Touch for a wider, quicker pulse.");
      else if (cell.style==Tenuto) ImGui::SetTooltip("Give the note weight through its full length.");
      else if (cell.style==Spiccato) ImGui::SetTooltip("Play a short bouncing bow stroke.");
      else if (cell.style==Portamento) ImGui::SetTooltip("Slide from the previous connected single note, up to one octave.");
      else if (graceNote(cell.style)) ImGui::SetTooltip("Approach a single note from a semitone below (up) or above (down).");
      else ImGui::SetTooltip("Try Swell on a held note, or Roll up and Roll down on a chord.");
    }
    ImGui::SliderInt(ui::field("Beats",180*ui::unit(),false).c_str(),&cell.length,0,maxLength,
                     cell.length ? "%d" : "1/2",ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Let ring allows overlapping notes. Other styles stop at the next attack.");
    ui::sameLineIfFits(150*ui::unit()+ui::buttonWidth("Touch"));
    ImGui::SliderInt(ui::field("Touch",150*ui::unit(),false).c_str(),&cell.touch,0,100,"%d%%",ImGuiSliderFlags_AlwaysClamp);
    if (cell.root && cell.style==Portamento && !score.parts[track].acceptsStyle(tick,cell.style))
      ui::caption("Portamento needs a connected single note within an octave. This attack plays normally.");
    else if (cell.root && graceNote(cell.style) && !score.parts[track].acceptsStyle(tick,cell.style))
      ui::caption("Choose a single pitched note with room for its grace note.");
    else if (lastStep()) ui::caption(score.bars==maxBars ? "Last step of the score." : "Last step. Add bars to continue.");
    else if (stepEntry==EighthStep) ui::caption("Each piano click adds an eighth note in an empty cell.");
    else ui::caption("Choose a piano key. & marks the eighth note between beats.");
  }

  Action draw(bool rendering, bool preview, int playing, float progress=0, int playingBpm=0) {
    Action action=Action::None;
    auditionTick.reset();
    const auto& io=ImGui::GetIO();
    // Tab gives Space and arrows to the focused widget. A focused button
    // should still allow score history, unlike a text field or an open menu.
    const bool shortcut=!io.WantTextInput && !ImGui::IsAnyItemActive() && !io.MouseDown[0] &&
                         !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopup) && !io.KeyAlt && !io.KeySuper;
    const bool gridKeys=shortcut && !io.NavVisible && !io.KeyCtrl;
    const bool historyKeys=shortcut && io.KeyCtrl && !io.KeyShift;
    const bool space=gridKeys && ImGui::IsKeyPressed(ImGuiKey_Space,false);
    const auto button=[](const char* label, bool enabled=true, bool active=false) {
      ui::sameLineIfFits(ui::buttonWidth(label));
      ImGui::BeginDisabled(!enabled);
      const bool pressed=ui::button(label,active);
      ImGui::EndDisabled();
      return pressed;
    };
    const auto slider=[](const char* name,int& value,int lo,int hi,const char* format,float width) {
      const float size=width*ui::unit();
      ui::sameLineIfFits(size);
      ImGui::SetNextItemWidth(size);
      ImGui::SliderInt(name,&value,lo,hi,format,ImGuiSliderFlags_AlwaysClamp);
    };
    ui::heading("Arrange",24);
    const auto* hint=mixHint();
    if (button("Play mix",!rendering && !hint,true) || (space && !preview && !rendering && !hint))
      action=Action::Play;
    if (hint && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip()) {
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+std::min(400*ui::unit(),.8f*io.DisplaySize.x));
      ImGui::TextUnformatted(hint);
      ImGui::PopTextWrapPos();
      ImGui::EndTooltip();
    }
    if (button("Stop",preview || rendering) || (space && (preview || rendering))) action=Action::Stop;
    ui::sameLineIfFits(ui::checkWidth("Loop"));
    ImGui::Checkbox("Loop",&repeat);
    if (button("Export WAV...", !rendering)) action=Action::Export;
    if (button("Save...", !rendering)) action=Action::Save;
    if (button("Open...", !rendering)) action=Action::Open;

    if (button("Undo",!undo.empty()) || (historyKeys && ImGui::IsKeyPressed(ImGuiKey_Z,false))) history(true);
    if (button("Redo",!redo.empty()) || (historyKeys && ImGui::IsKeyPressed(ImGuiKey_Y,false))) history(false);
    const auto previous=score;
    if (button("Clear notes")) for (auto& part:score.parts) { part.beats={}; part.offbeats={}; }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove the notes while keeping tracks, sounds and mix settings.");
    if (button("Example")) { score=exampleArrangement(); resetSelection(); }
    if (button("Orchestra")) { score=symphony(); resetSelection(); }
    if (button("Blank",!rendering)) {
      score=Arrangement{};
      score.parts.resize(1);
      score.parts[0].automatic=true;
      resetSelection();
      message.clear();
      if (preview) action=Action::Stop;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Start with four empty bars and one piano track. Undo restores your score.");
    ImGui::AlignTextToFramePadding();
    ui::caption("4/4");
    slider("##bpm",score.bpm,48,200,"%d BPM",175);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Base tempo. Use Passage > Shape tempo to change individual bars.");
    slider("##bars",score.bars,1,maxBars,score.bars==1 ? "%d bar" : "%d bars",155);
    clampSelection();
    if (gridKeys) editKeys();
    slider("##humanize",score.humanize,0,100,"Humanize %d%%",175);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Subtle variations in attack, level and entrance timing.");
    slider("##hall",score.hall,0,100,"Hall %d%%",140);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Add stereo reflections. Set to 0 for a dry mix.");
    slider("##swing",score.swing,50,75,"Swing %d%%",150);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Delays the second eighth of each beat. 50%% is straight, 67%% gives a triplet feel.");
    char info[96];
    const BeatGrid timing(score,48000);
    const double seconds=timing.frame[8*score.bars]/48000.;
    if (playingBpm>0)
      std::snprintf(info,sizeof info,"%.1f seconds  /  Playing %d BPM",seconds,playingBpm);
    else if (std::any_of(score.tempo.begin(),score.tempo.begin()+8*score.bars,[](int bpm){return bpm!=0;}))
      std::snprintf(info,sizeof info,"%.1f seconds  /  Cell %d BPM",seconds,score.bpmAt(tick));
    else std::snprintf(info,sizeof info,"%.1f seconds",seconds);
    ui::sameLineIfFits(ImGui::CalcTextSize(info).x);
    ImGui::TextUnformatted(info);
    if (score!=saved) {
      ui::sameLineIfFits(ImGui::CalcTextSize("Unsaved edits").x);
      ImGui::TextColored(colors[2],"Unsaved edits");
    }
    if (rendering) ImGui::ProgressBar(progress,{-1,0},progress<1 ? "Rendering the mix..." : "Finishing...");
    else if (!message.empty()) ImGui::TextWrapped("%s",message.c_str());
    else if (playing>=0) ui::caption("Playing the current take. Press Play mix again to hear edits.");
    else if (hint) ui::caption(hint);
    else ui::caption("Arrows move by cell or track. Shift+Left/Right jumps a bar. Delete clears a cell. Space plays or stops.");
    ImGui::Spacing();
    trackControls();
    grid(playing);
    ImGui::Spacing();
    const float width=ImGui::GetContentRegionAvail().x;
    const bool side=width>880*ui::unit();
    const auto flags=ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize;
    if (ImGui::BeginChild("mixer",{side ? width*.35f : 0,0},flags)) mixer(action,rendering);
    ImGui::EndChild();
    if (side) ImGui::SameLine();
    if (ImGui::BeginChild("beat-editor",{},flags)) editor(action,rendering);
    ImGui::EndChild();
    ImGui::Spacing();
    auto& cell = score.parts[track].at(tick);
    const auto selected = beatNotes(cell);
    // Keep the same keys under the pointer while entering a run of notes.
    if (cell.root || !stepEntry) {
      keys.root=cell.root ? cell.root : 60;
      keyboardLow=detailKeyboardStart(keys.root,selected);
    }
    const auto text = std::string(trackSound(score.parts[track]))+"   /   "+
                      (cell.root ? tuner::note(cell.root) : "Choose a pitch")+
                      (cell.chord>=0 && cell.root ? std::string(" ")+qualities[cell.chord].name : "");
    ImGui::TextColored(colorFor(track),"%s",text.c_str());
    ui::sameLineIfFits(ui::checkWidth("Play on click"));
    ImGui::Checkbox("Play on click",&keys.playOnClick);
    constexpr const char* steps[]={"Off","Beat","Eighth"};
    ui::sameLineIfFits(ui::comboWidth(steps)+ui::buttonWidth("Step entry"));
    ImGui::Combo(ui::field("Step entry",ui::comboWidth(steps),false).c_str(),&stepEntry,steps,IM_ARRAYSIZE(steps));
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Move after each piano click by a beat or an eighth note.\nEighth uses half a beat for new notes in empty cells.");
    const bool entered=keys.keyboard("entry-keys",keyboardLow,keyboardLow+24,
                                     cell.root ? selected : std::vector<int>{-1},-1,440,134*ui::unit());
    // The new selection can change the line count above the keyboard.
    if (keepKeyboardVisible) ImGui::SetScrollHereY(1);
    keepKeyboardVisible=entered && ImGui::GetScrollMaxY()>0 && ImGui::GetScrollY()>=ImGui::GetScrollMaxY()-1;
    if (entered) {
      auto next=cell;
      next.enter(keys.root,stepEntry==EighthStep);
      if (beatNotes(next).empty()) message="This chord goes above C8. Choose a lower root.";
      else {
        cell=next;
        if (keys.playOnClick && !rendering && score.parts[track].level) {
          auditionTick=tick;
          action=Action::Listen;
        }
        if (stepEntry && !lastStep()) { tick+=stepTicks(); follow=false; }
      }
      keys.audition.clear();
    }
    // A slider drag is one undo operation, regardless of frame rate.
    const bool dragging=ImGui::IsAnyItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
    if (previous!=score && !dragStart) dragStart=previous;
    if (dragStart && !dragging) { remember(*dragStart); dragStart.reset(); }
    return action;
  }
  std::optional<Arrangement> dragStart;
};
}  // namespace app::music

#pragma once

#include "piano_panel.h"
#include "tuner_controls.h"
#include <cstdio>

namespace app::tuner {
inline void diagram(const Shape& s, float width, float height = 0, bool showName = true,
                    const Tuning& tuning = tunings[0]) {
  const float u = ui::unit();
  if (height <= 0) height = 235*u;
  width = std::max(1.0f, std::min(width, ImGui::GetContentRegionAvail().x));
  ImGui::PushID(s.name);
  if (showName) ImGui::TextUnformatted(s.name);
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImGui::InvisibleButton("fretboard", {width, height});
  auto* d = ImGui::GetWindowDrawList();
  const int strings = tuning.strings;
  const float dx = std::max(16*u, std::min(48*u, (width-64*u)/(strings-1)));
  const float left = origin.x + (width-(strings-1)*dx)/2, top = origin.y+30*u;
  const float dy = (height-70*u)/5;
  const int first = firstFret(s);
  const auto ink = IM_COL32(143,167,185,255), dot = IM_COL32(89,217,186,255);
  // Pixel-align the grid so fractional DPI doesn't drop sections of the frets.
  const float stroke=std::max(1.0f,std::round(u));
  const float pairOffset=isCourseInstrument(tuning.instrument) ? std::max(1.0f,std::round(2*u)) : 0;
  for (int i=0; i<6; ++i) {
    const float x=std::round(left+dx*i), y=std::round(top+dy*i);
    d->AddRectFilled({std::round(left)-pairOffset,y},
                     {std::round(left+dx*(strings-1))+stroke+pairOffset,y+(i==0 && first==1 ? 4*u : stroke)}, ink);
    if (i < strings) {
      const auto drawString = [&](float at) {
        d->AddRectFilled({at,std::round(top)}, {at+stroke,std::round(top+dy*5)+stroke}, ink);
      };
      drawString(x-pairOffset);
      if (pairOffset > 0) drawString(x+pairOffset);
    }
  }
  // Draw barres first, so every finger number remains legible.
  for (int finger=1; finger<=4; ++finger) {
    for (int i=0; i<strings; ++i) if (s.fingers[i]==finger && s.frets[i]>0) {
      int last=i;
      for (int j=i+1; j<strings; ++j) if(s.fingers[j]==finger && s.frets[j]==s.frets[i]) last=j;
      if (last>i) {
        const float y=top+(static_cast<float>(s.frets[i]-first)+.5f)*dy;
        d->AddLine({left+dx*i,y}, {left+dx*last,y}, dot, 12*u);
        break;
      }
    }
  }
  const auto centered = [&](const char* text, float x, float y, ImU32 color) {
    const auto size=ImGui::CalcTextSize(text);
    d->AddText({x-size.x/2,y-size.y/2}, color, text);
  };
  for (int i=0; i<strings; ++i) {
    const float x=left+dx*i;
    if (s.frets[i]<=0) centered(s.frets[i]<0 ? "x" : "o",x,top-17*u,ink);
    else {
      const float y=top+(static_cast<float>(s.frets[i]-first)+.5f)*dy;
      d->AddCircleFilled({x,y},12*u,dot);
      const auto label=std::to_string(s.fingers[i]);
      centered(label.c_str(),x,y,IM_COL32(12,28,34,255));
    }
    centered(note(tuning.midi[i]).c_str(),x,top+dy*5+17*u,ink);
  }
  if (first>1) centered(std::to_string(first).c_str(),left-23*u,top+.5f*dy,ink);
  ImGui::TextWrapped("Notes: %s",shapeNotes(s, tuning).c_str());
  ImGui::PopID();
}

struct StringPractice {
  int tuning = -1;
  int selected = -1;  // physical index, or -1 for automatic detection
  int position = 0;   // semitones above the open string
  bool chromatic = false;
  bool assist = false;
  bool library = false;
  int shape = 0;

  void setTuning(int index) {
    *this = {};
    tuning = index;
  }

  void choose(int index, int offset = 0) {
    selected = index;
    position = offset;
    chromatic = false;
    if (index < 0) assist = false;
  }

  void tuningPicker(music::Explorer& player) {
    const auto& current = tunings[tuning];
    float width = 0;
    int count = 0;
    for (const auto& t : tunings) if (t.instrument == current.instrument) {
      width = std::max(width, ui::buttonWidth(t.name) + ImGui::GetFrameHeight() + 1);
      ++count;
    }
    if (count == 1) {
      ui::sameLineIfFits(ImGui::CalcTextSize(current.name).x);
      ui::caption(current.name);
      return;
    }
    ui::sameLineIfFits(width + ImGui::CalcTextSize("Tuning").x + ImGui::GetStyle().ItemInnerSpacing.x);
    if (ImGui::BeginCombo(ui::field("Tuning", width, false).c_str(), current.name)) {
      for (int i = 0; i < static_cast<int>(std::size(tunings)); ++i) {
        if (tunings[i].instrument != current.instrument) continue;
        if (ImGui::Selectable(tunings[i].name, i == tuning) && i != tuning) {
          setTuning(i);
          player.stopRequested = true;
          player.previewError.clear();
        }
      }
      ImGui::EndCombo();
    }
  }

  void targets(const Reading& heard, double a4) {
    const auto& t = tunings[tuning];
    const bool paired = isCourseInstrument(t.instrument);
    if (ui::button(paired ? "Auto courses" : "Auto strings", selected < 0 && !chromatic)) choose(-1);
    ui::sameLineIfFits(ui::buttonWidth("Chromatic"));
    if (ui::button("Chromatic", chromatic)) {
      choose(-1);
      chromatic = true;
    }
    const float minW = ui::buttonWidth("000.00 Hz") + 2 * ImGui::GetStyle().CellPadding.x;
    const int columns = std::clamp(static_cast<int>(ImGui::GetContentRegionAvail().x / minW),
                                   1, t.strings == 4 ? 2 : 3);
    if (ImGui::BeginTable("strings", columns, ImGuiTableFlags_SizingStretchSame)) {
      for (int i = 0; i < t.strings; ++i) {
        ImGui::TableNextColumn();
        const auto midi = t.midi[i];
        char label[48];
        std::snprintf(label, sizeof label, "%d   %s\n%.2f Hz", t.strings-i, note(midi).c_str(), frequency(midi,a4));
        const bool automatic = selected < 0 && !chromatic && heard.string == i;
        if (ui::button(label, automatic || (selected == i && position == 0), {-1,0})) choose(i);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Tune the open %s", note(midi).c_str());
      }
      ImGui::EndTable();
    }
    if (paired) ui::caption("Each numbered course has two strings. Tune one at a time.");
  }

  // String 1 is at the top. Split the octave into strips instead of shrinking
  // pitch names or hiding positions when the window gets narrow.
  void fingerboard(double a4, const Reading& heard, music::Explorer& player) {
    const auto& t = tunings[tuning];
    const bool fretless = instruments[t.instrument].fretless;
    const char* positionName = fretless ? "semitone" : "fret";
    const bool paired = isCourseInstrument(t.instrument);
    const char* stringName = paired ? "Course" : "String";
    ui::caption(fretless ? "Positions in semitones above each open string" : "Fret 0 is the open string");
    const float u = ui::unit(), gap = std::max(2.0f, 3*u);
    const float margin = ImGui::CalcTextSize("6").x + 10*u;
    const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x - margin);
    const float minCell = std::max(ImGui::CalcTextSize("C#").x, ImGui::CalcTextSize("12").x) + 7*u + gap;
    const int fit = std::clamp(static_cast<int>(width/minCell), 1, 13);
    const int strips = (13 + fit - 1) / fit;
    const int cols = (13 + strips - 1) / strips;
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {gap,gap});
    ImGui::PushStyleVarX(ImGuiStyleVar_FramePadding, 0);
    const float rowH = ImGui::GetFrameHeight() + 5*u;
    for (int start = 0; start < 13; start += cols) {
      const int end = std::min(start + cols, 13);
      const float step = width/static_cast<float>(end - start);
      const auto origin = ImGui::GetCursorScreenPos();
      for (int f = start; f < end; ++f) {
        const auto label = std::to_string(f);
        const float x = origin.x + margin + (f-start+.5f)*step - .5f*ImGui::CalcTextSize(label.c_str()).x;
        const auto ink = f == 0 || f == 12 ? ui::accent : ui::muted;
        ImGui::GetWindowDrawList()->AddText({x,origin.y},ImGui::GetColorU32(ink),label.c_str());
      }
      ImGui::Dummy({1,ImGui::GetTextLineHeight()+gap});
      for (int i = t.strings - 1; i >= 0; --i) {
        ImGui::PushID(i);
        const auto label = std::to_string(t.strings - i);
        const auto p = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddText({p.x,p.y+(rowH-ImGui::GetTextLineHeight())*.5f},
                                            ImGui::GetColorU32(ui::muted),label.c_str());
        ImGui::Dummy({margin-gap,rowH});
        for (int f = start; f < end; ++f) {
          const int midi = t.midi[i]+f;
          const bool chosen = selected == i && position == f;
          const bool live = heard.valid && heard.midi == midi;
          const auto fill = chosen ? ImVec4(.14f,.38f,.65f,1) : live ? ImVec4(.09f,.43f,.32f,1) :
                            f==0 ? ImVec4(.17f,.25f,.31f,1) :
                            f==3 || f==5 || f==7 || f==9 || f==12 ? ImVec4(.12f,.18f,.24f,1) :
                            ImVec4(.09f,.13f,.17f,1);
          ImGui::PushID(f);
          ImGui::SameLine();
          ImGui::PushStyleColor(ImGuiCol_Button,fill);
          if (ImGui::Button(pitchNames[midi%12], {std::max(1.0f,step-gap),rowH})) {
            choose(i, f);
            if (player.playOnClick) player.requestPreview({midi});
          }
          ImGui::PopStyleColor();
          if (live && chosen) ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(),ImGui::GetItemRectMax(),
              ImGui::GetColorU32(ui::accent),ImGui::GetStyle().FrameRounding,0,2*u);
          if (ImGui::IsItemHovered())
            ImGui::SetTooltip("%s %d, %s %d\n%s   %.2f Hz",stringName,t.strings-i,positionName,f,
                              note(midi).c_str(),frequency(midi,a4));
          ImGui::PopID();
        }
        ImGui::PopID();
      }
      ImGui::Spacing();
    }
    ImGui::PopStyleVar(2);
    ui::caption("Blue marks your target. Green shows every position for the note you play.");
    if (selected >= 0) {
      const int midi = t.midi[selected]+position;
      ImGui::TextWrapped("%s %d, %s %d    %s    %.2f Hz", stringName,t.strings-selected,positionName,
                         position,note(midi).c_str(),frequency(midi,a4));
    } else ui::caption("Select a note above to set the tuner target.");
    ImGui::BeginDisabled(selected < 0);
    if (ImGui::Button("Hear note")) player.requestPreview({t.midi[selected]+position});
    ImGui::EndDisabled();
    const char* hearOpen = paired ? "Hear open courses" : "Hear open strings";
    ui::sameLineIfFits(ui::buttonWidth(hearOpen));
    if (ImGui::Button(hearOpen))
      player.requestPreview(std::vector<int>(t.midi.begin(),t.midi.begin()+t.strings),true);
  }

  void draw(double a4, const Reading& heard, music::Explorer& player, bool canStrum = true) {
    const auto& t = tunings[tuning];
    const auto entries = chordLibrary(t);
    if (!entries.empty()) {
      if (ui::button("Fingerboard",!library)) library = false;
      ui::sameLineIfFits(ui::buttonWidth("Chord library"));
      if (ui::button("Chord library",library)) library = true;
    } else {
      library = false;
      ui::heading("Fingerboard",22);
    }
    if (!library) {
      ui::sameLineIfFits(ui::checkWidth("Play on click"));
      ImGui::Checkbox("Play on click",&player.playOnClick);
      fingerboard(a4,heard,player);
    } else {
      const bool paired = isCourseInstrument(t.instrument);
      ImGui::SetNextItemWidth(-1);
      if (ImGui::BeginCombo("##shape",entries[shape].name)) {
        for (int i = 0; i < static_cast<int>(entries.size()); ++i)
          if (ImGui::Selectable(entries[i].name,shape==i)) shape=i;
        ImGui::EndCombo();
      }
      const auto& chord = entries[shape];
      ui::heading(chord.name,32);
      diagram(chord,ImGui::GetContentRegionAvail().x,250*ui::unit(),false,t);
      ui::caption(paired ? "o  Open course     Numbers indicate fingers. Fret both strings together." :
                           "x  Skip string     o  Open string     Numbers indicate fingers");
      if (ImGui::Button("Hear chord")) player.requestPreview(shapePitches(chord,t));
      if (canStrum) {
        ui::sameLineIfFits(ui::buttonWidth("Strum"));
        if (ImGui::Button("Strum")) player.requestPreview(shapePitches(chord,t),false,true);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("%s", paired ? "Sweep all four courses from 4 to 1." :
                                          "Sweep the strings in order, skipping muted strings.");
      }
      ui::sameLineIfFits(ui::buttonWidth("Arpeggio"));
      if (ImGui::Button("Arpeggio")) player.requestPreview(shapePitches(chord,t),true);
    }
    ui::sameLineIfFits(ui::buttonWidth("Stop tone"));
    ImGui::BeginDisabled(!player.previewing);
    if (ImGui::Button("Stop tone")) player.stopRequested=true;
    ImGui::EndDisabled();
    if (!player.previewError.empty()) ImGui::TextWrapped("%s",player.previewError.c_str());
    if (entries.empty() && (t.instrument == Guitar || t.instrument == Ukulele))
      ui::caption(t.instrument == Guitar ? "Choose Standard E for the guitar chord library." :
                  "Choose High G or Low G for the ukulele chord library.");
  }
};
}  // namespace app::tuner

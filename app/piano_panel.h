#pragma once
#include <imgui.h>
#include <array>
#include <utility>
#include "desktop_style.h"
#include "music_explorer.h"

namespace app::music {
struct Explorer {
  int root=60, quality=0, inversion=0;
  int scale=0, scaleScrollFrames=0;
  std::vector<int> audition;
  bool playOnClick=false, arpeggiate=false, strum=false;
  bool previewing=false, stopRequested=false;
  std::string previewError;

  void requestPreview(std::vector<int> notes, bool broken=false, bool strummed=false) {
    audition=std::move(notes);
    arpeggiate=broken;
    strum=strummed;
  }

  bool keyboard(const char* id, int low, int high, const std::vector<int>& selected,
                int heard, double a4, float height, bool labels=true) {
    if(low<21 || high>108 || high<low) return false;
    const auto origin=ImGui::GetCursorScreenPos();
    const float width=std::max(1.0f,ImGui::GetContentRegionAvail().x);
    ImGui::InvisibleButton(id,{width,height});
    const auto mouse=ImGui::GetIO().MousePos;
    const bool hovered=ImGui::IsItemHovered();
    int whites=0;
    for(int n=low;n<=high;++n) if(!blackKey(n)) ++whites;
    if(!whites) return false;
    const float step=width/static_cast<float>(whites);

    // Resolve hits before drawing so a black key covers the white key below it.
    struct Key { int midi; ImVec2 a,b; };
    std::array<Key,88> keys;
    std::size_t count=0;
    int hit=-1;
    for(int pass=0;pass<2;++pass) {
      int white=0;
      for(int n=low;n<=high;++n) {
        const bool black=blackKey(n);
        const float x=origin.x+static_cast<float>(white)*step;
        if(!black) ++white;
        if(black!=(pass==1)) continue;
        const ImVec2 a{black?x-step*.31f:x,origin.y};
        const ImVec2 b{black?x+step*.31f:x+step,origin.y+height*(black?.61f:1)};
        if(hovered && mouse.x>=a.x && mouse.x<b.x && mouse.y>=a.y && mouse.y<b.y) hit=n;
        keys[count++]={n,a,{black?b.x:b.x-1,b.y}};
      }
    }

    const bool clicked=hit>=0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    if(clicked) {
      root=hit;
      if(playOnClick) requestPreview({root});
    }
    // The detail range may shift after a click. Keep the pressed note lit until release.
    const bool pressed=ImGui::IsItemActive();
    if(pressed) hit=root;
    auto* d=ImGui::GetWindowDrawList();
    for(std::size_t i=0;i<count;++i) {
      const auto& [n,a,b]=keys[i];
      const bool black=blackKey(n);
      const bool chosen=selected.empty() ? n==root : std::find(selected.begin(),selected.end(),n)!=selected.end();
      const auto color=n==hit ? (pressed ? IM_COL32(250,166,62,255) : IM_COL32(255,221,153,255)) :
                       n==heard?IM_COL32(85,218,183,255):chosen?IM_COL32(97,165,235,255):
                       black?IM_COL32(20,29,39,255):IM_COL32(220,229,234,255);
      d->AddRectFilled(a,b,color,2);
      if(labels && (chosen || n==hit || (!black && n%12==0))) {
        // Put the octave below an accidental if the full name would touch its neighbour.
        auto name=tuner::note(n);
        if(black && ImGui::CalcTextSize(name.c_str()).x+2 > step) name.insert(2,"\n");
        const auto size=ImGui::CalcTextSize(name.c_str());
        const ImVec2 pos{(a.x+b.x-size.x)/2,b.y-size.y-7*ui::unit()};
        if(black && size.x>b.x-a.x)
          d->AddRectFilled({pos.x-1,pos.y-1},{pos.x+size.x+1,pos.y+size.y+1},color,2);
        d->AddText(pos,IM_COL32(18,34,48,255),name.c_str());
      }
    }
    if(hit>=0 && hovered) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      // Leave the neighbouring keys visible when moving between notes.
      const float gap=ImGui::GetStyle().ItemInnerSpacing.y;
      if(origin.y>2*(ImGui::GetTextLineHeight()+ImGui::GetStyle().WindowPadding.y)+gap)
        ImGui::SetNextWindowPos({origin.x+width/2,origin.y-gap},ImGuiCond_Always,{.5f,1});
      ImGui::SetTooltip("%s  |  MIDI %d  |  %.2f Hz\n%s",tuner::note(hit).c_str(),hit,
                        tuner::frequency(hit,a4),playOnClick ? "Click to select and play" : "Click to select");
    }
    return clicked;
  }

  void scalePractice(double a4, int heard) {
    if (!ImGui::CollapsingHeader("Scale practice")) return;
    // The auto-sized card picks up its expanded height on the next frame.
    if (ImGui::IsItemToggledOpen()) scaleScrollFrames = 2;
    float fieldWidth = 0;
    for (const auto& pattern : scales)
      fieldWidth = std::max(fieldWidth, ui::buttonWidth(pattern.name) + ImGui::GetFrameHeight() + 1);
    if (ImGui::BeginCombo(ui::field("Scale",fieldWidth,false).c_str(), scales[scale].name)) {
      for (int i = 0; i < static_cast<int>(std::size(scales)); ++i) {
        if (ImGui::Selectable(scales[i].name, i == scale)) scale = i;
        if (i == scale) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
    const auto notes = practiceScale(root,scale);
    if (notes.empty()) return;
    ui::sameLineIfFits(ui::buttonWidth("Play up"));
    if (ImGui::Button("Play up")) requestPreview(scaleSequence(notes,false),true);
    ui::sameLineIfFits(ui::buttonWidth("Play down"));
    if (ImGui::Button("Play down")) requestPreview(scaleSequence(notes,true),true);
    ui::sameLineIfFits(ui::buttonWidth("Stop preview"));
    ImGui::BeginDisabled(!previewing);
    if (ImGui::Button("Stop preview")) stopRequested = true;
    ImGui::EndDisabled();
    if (notes.front().midi != root)
      ImGui::TextWrapped("Starting one octave below %s to stay within A0 to C8.",tuner::note(root).c_str());
    ui::caption("Select a degree to hear it. A flat (b) lowers a degree by one semitone.");

    // Fit whole buttons and balance the rows when the keyboard panel is narrow.
    std::vector<std::string> labels;
    float widest = 1;
    for (const auto& n : notes) {
      const int offset = n.midi - notes.front().midi;
      labels.push_back(std::string(n.degree) + "   " + n.name + "\n" + (offset ? interval(offset) : "Tonic"));
      widest = std::max(widest, ui::buttonWidth(labels.back().c_str()) + 1);
    }
    const float available = ImGui::GetContentRegionAvail().x, gap = ImGui::GetStyle().ItemSpacing.x;
    const int count = static_cast<int>(notes.size());
    const int fit = std::max(1,static_cast<int>((available + gap) / (widest + gap)));
    const int rows = (count + fit - 1) / fit;
    const int columns = (count + rows - 1) / rows;
    const float width = std::max(1.0f,std::floor((available + gap) / columns) - gap);
    for (int i = 0; i < count; ++i) {
      const auto& n = notes[i];
      if (i % columns) ImGui::SameLine();
      if (ui::button(labels[i].c_str(), heard == n.midi, {width,0})) requestPreview({n.midi});
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Piano key %s   %.2f Hz\n%d semitones above %s",tuner::note(n.midi).c_str(),
                          tuner::frequency(n.midi,a4),n.midi - notes.front().midi,notes.front().name.c_str());
    }
    if (scaleScrollFrames > 0) ImGui::SetScrollHereY(1);
  }

  void draw(double a4, int heard, bool orchestra = false) {
    const float u=ui::unit();
    ImGui::AlignTextToFramePadding();
    ui::caption(orchestra ? "ORCHESTRA KEYBOARD" : "PIANO & MUSIC MATH");
    ui::sameLineIfFits(ui::checkWidth("Play on click"));
    ImGui::Checkbox("Play on click",&playOnClick);
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("Play the selected note when you click either keyboard.");
    ui::heading((std::string(tuner::pitchNames[root%12])+" "+qualities[quality].name).c_str(),32);
    ImGui::TextWrapped("Choose a root key. Blue keys show the selected notes. Green marks the note the tuner hears.");
    const auto overview=voicing(root,quality,inversion);
    keyboard("88-keys",21,108,overview,heard,a4,55*u,false);
    const float left=ImGui::GetCursorPosX(), width=ImGui::GetContentRegionAvail().x;
    const float titleW=ImGui::CalcTextSize("All 88 piano keys").x;
    ui::caption("A0");
    if(width >= titleW + 2*(ImGui::CalcTextSize("A0").x + ImGui::GetStyle().ItemSpacing.x)) {
      ImGui::SameLine(left+(width-titleW)/2);
      ui::caption("All 88 piano keys");
    }
    ImGui::SameLine(left+width-ImGui::CalcTextSize("C8").x);
    ui::caption("C8");
    float chordW=0;
    for(const auto& q:qualities) chordW=std::max(chordW,ui::buttonWidth(q.name)+ImGui::GetFrameHeight());
    if(ImGui::BeginCombo(ui::field("Chord",chordW).c_str(),qualities[quality].name)) {
      for(int i=0;i<static_cast<int>(std::size(qualities));++i)
        if(ImGui::Selectable(qualities[i].name,quality==i)) { quality=i; inversion=0; }
      ImGui::EndCombo();
    }
    ImGui::SliderInt(ui::field("Root note (MIDI)",155*u).c_str(),&root,21,108,tuner::note(root).c_str(),ImGuiSliderFlags_AlwaysClamp);
    ImGui::SliderInt(ui::field("Inversion",155*u).c_str(),&inversion,0,qualities[quality].count-1,"%d",ImGuiSliderFlags_AlwaysClamp);
    auto notes=voicing(root,quality,inversion);
    const int low=detailKeyboardStart(root,notes);
    if(keyboard("detail-keys",low,low+24,notes,heard,a4,140*u))
      notes=voicing(root,quality,inversion);
    ImGui::Spacing();
    if(ImGui::Button("Hear root tone")) requestPreview({root});
    ui::sameLineIfFits(ui::buttonWidth("Hear chord tones"));
    ImGui::BeginDisabled(notes.empty());
    if(ImGui::Button("Hear chord tones")) requestPreview(notes);
    ui::sameLineIfFits(ui::buttonWidth("Arpeggio"));
    if(ImGui::Button("Arpeggio")) requestPreview(notes,true);
    if(ImGui::IsItemHovered()) ImGui::SetTooltip("Hear each chord tone in turn, from the lowest note to the highest.");
    ImGui::EndDisabled();
    ui::sameLineIfFits(ui::buttonWidth("Stop tone"));
    ImGui::BeginDisabled(!previewing);
    if(ImGui::Button("Stop tone")) stopRequested=true;
    ImGui::EndDisabled();
    ui::caption("Hear the chord together or as an arpeggio, one note at a time. Playback resumes after the preview.");
    if(!previewError.empty()) ImGui::TextWrapped("%s",previewError.c_str());
    if(notes.empty()) ImGui::TextWrapped("This voicing extends beyond C8. Choose a lower root or inversion.");
    else if(width < ImGui::CalcTextSize("Note  0000.00  Semitones  Ratio to root").x) {
      for(int n:notes)
        ImGui::TextWrapped("%s   %.2f Hz   %d semitones   %.5f x root",tuner::note(n).c_str(),
                           tuner::frequency(n,a4),n-root,std::exp2(static_cast<double>(n-root)/12));
    }
    else if(ImGui::BeginTable("note-math",4,ImGuiTableFlags_RowBg|ImGuiTableFlags_SizingStretchProp)) {
      for(const char* h:{"Note","Hz","Semitones","Ratio to root"})
        ImGui::TableSetupColumn(h);
      ImGui::TableHeadersRow();
      for(int n:notes) {
        ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextUnformatted(tuner::note(n).c_str());
        ImGui::TableNextColumn(); ImGui::Text("%.2f",tuner::frequency(n,a4));
        ImGui::TableNextColumn(); ImGui::Text("%d",n-root);
        ImGui::TableNextColumn(); ImGui::Text("%.5f",std::exp2(static_cast<double>(n-root)/12));
      }
      ImGui::EndTable();
    }
    // Group the two study sections without squeezing the keyboard above.
    ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, ImGui::GetStyle().ItemSpacing.y * .5f);
    const bool explain = ImGui::CollapsingHeader("Why these numbers?");
    ImGui::PopStyleVar();
    if(explain) {
      ImGui::TextWrapped("In equal temperament, frequency = A4 x 2^((MIDI - 69) / 12). One semitone is 100 cents. An octave doubles frequency.");
      if(!notes.empty() && inversion>0)
        ImGui::TextWrapped("The bass is %s. Intervals still use %s as the root.",
                           tuner::note(notes.front()).c_str(),tuner::note(root).c_str());
      for(int n:notes) {
        const int step=n-root;
        ImGui::TextWrapped("%s  %s, %d semitones (%d cents)",tuner::note(n).c_str(),interval(step),step,step*100);
      }
      ImGui::TextWrapped("A pure 3:2 fifth is 701.955 cents. The equal-tempered fifth is 700. Piano stretch tuning and string inharmonicity can shift measured frequencies away from this ideal grid.");
    }
    scalePractice(a4,heard);
  }
};
}

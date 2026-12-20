#pragma once

#include "desktop_style.h"
#include "help_topics.h"

namespace app::help {
struct Panel {
  bool requested=false, visible=false, navigating=false;
  bool goToTopic=false;
  int selected=Start;
  char query[128]{};
  Results results{""};

  void open(int topic) {
    selected=topic;
    requested=true;
  }

  static const char* destination(int topic) {
    switch (topic) {
      case Builder: return "Go to Player Builder";
      case Playback: return "Go to Analyzer";
      case Equalizer: return "Go to EQ";
      case Dynamics: return "Go to Dynamics";
      case Pitch: return "Go to Pitch/Time";
      case Repair: return "Go to Repair";
      case Export: return "Go to Settings";
      case Tuning: case Instruments: return "Go to Music & tuner";
      case Orchestra: case Notes: case Passages: case Saving: return "Go to Arrange";
      default: return nullptr;
    }
  }

  void draw(int& zoom) {
    goToTopic=false;
    constexpr const char* name="Help###desktop-help";
    if (requested) {
      query[0]=0;
      results=Results("");
      ImGui::OpenPopup(name);
    }
    const auto& io=ImGui::GetIO();
    const float u=ui::unit();
    const auto& style=ImGui::GetStyle();
    const auto gap=style.ItemSpacing;
    const float width=std::min(1050*u,io.DisplaySize.x*.95f);
    const float height=std::min(740*u,io.DisplaySize.y*.94f);
    ImGui::SetNextWindowPos({io.DisplaySize.x*.5f,io.DisplaySize.y*.5f},ImGuiCond_Always,{.5f,.5f});
    ImGui::SetNextWindowSize({width,height});
    visible=ImGui::BeginPopupModal(name,nullptr,ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoTitleBar);
    if (!visible) { requested=false; return; }
    const bool opening=requested;
    if (opening) navigating=io.NavVisible;
    requested=false;
    const bool dismiss=!opening && (ImGui::IsKeyPressed(ImGuiKey_F1,false) ||
        (ImGui::IsKeyPressed(ImGuiKey_Escape,false) &&
         !ImGui::IsPopupOpen(nullptr,ImGuiPopupFlags_AnyPopupId)));
    const float content=ImGui::GetContentRegionAvail().x;
    const float closeWidth=ui::buttonWidth("Close  Esc");
    ui::heading("Help",24);
    const float controls=ui::buttonWidth("A-")+ui::buttonWidth("100%")+ui::buttonWidth("A+")+3*gap.x;
    if (content>ImGui::GetItemRectSize().x+gap.x+controls+closeWidth) {
      ImGui::SameLine(style.WindowPadding.x+content-closeWidth-controls);
      if (ImGui::Button("A-")) zoom=std::max(90,zoom-10);
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("Smaller text");
      ImGui::SameLine();
      const std::string label=std::to_string(zoom)+"%###reset";
      if (ImGui::Button(label.c_str(),{ui::buttonWidth("100%"),0})) zoom=100;
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("Reset text size");
      ImGui::SameLine();
      if (ImGui::Button("A+")) zoom=std::min(150,zoom+10);
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("Larger text");
    }
    ui::sameLineIfFits(closeWidth);
    if (ImGui::Button("Close  Esc") || dismiss) {
      ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
      // Focusing search enables keyboard navigation even for users who
      // were editing cells with arrows or using Space for transport.
      ImGui::SetNavCursorVisible(navigating);
      visible=false;
      return;
    }

    const int previous=selected;
    const bool find=io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_F,false);
    if (opening || find) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(std::max(1.f,content-ui::buttonWidth("Clear")-gap.x));
    // Reserve Up/Down with the input widget so browsing results leaves
    // the cursor in the query and does not move focus into the sidebar.
    struct Search { Panel& panel; bool selectAll; } search{*this,find};
    const auto browse=[](ImGuiInputTextCallbackData* data) {
      auto& state=*static_cast<Search*>(data->UserData);
      auto& panel=state.panel;
      const int count=panel.results.count;
      if (state.selectAll) data->SelectAll();
      if (data->EventFlag==ImGuiInputTextFlags_CallbackHistory && count>1) {
        const int delta=data->EventKey==ImGuiKey_UpArrow ? -1 : 1;
        for (int i=0;i<count;++i) {
          if (panel.selected!=panel.results.ids[i]) continue;
          panel.selected=panel.results.ids[(i+delta+count)%count];
          break;
        }
      }
      return 0;
    };
    const bool typed=ImGui::InputTextWithHint("##search","Search help  (Ctrl+F)",query,sizeof(query),
        ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_CallbackHistory |
        ImGuiInputTextFlags_CallbackAlways,browse,&search);
    bool reset=opening || previous!=selected;
    ImGui::SameLine();
    ImGui::BeginDisabled(!query[0]);
    const bool clear=ImGui::Button("Clear");
    ImGui::EndDisabled();
    if (clear) query[0]=0;
    if (typed || clear) {
      results=Results(query);
      if (results.count) selected=results.ids[0];
      reset=true;
    }
    ImGui::Separator();
    if (!results.count) {
      ui::heading("No matching topics",20);
      ui::caption("Try fewer words, such as loop, microphone or export. Clear the search to browse all topics.");
    } else {
      const float available=ImGui::GetContentRegionAvail().y;
      float listWidth=0;
      for (const auto& topic:topics) listWidth=std::max(listWidth,ImGui::CalcTextSize(topic.title).x);
      listWidth+=style.ScrollbarSize+2*style.FramePadding.x;
      const bool wide=content>=listWidth+470*u && available>6*ImGui::GetFrameHeight();
      if (wide) {
        if (ImGui::BeginChild("topics",{listWidth,0},ImGuiChildFlags_None,ImGuiWindowFlags_NoBackground)) {
          for (int i=0;i<results.count;++i) {
            const auto id=results.ids[i];
            const bool current=id==selected;
            if (ImGui::Selectable(topics[id].title,current,ImGuiSelectableFlags_NoAutoClosePopups,
                                  {0,ImGui::GetTextLineHeight()+4*u})) {
              selected=id;
              reset=true;
            }
            if (reset && current) ImGui::SetScrollHereY(.5f);
          }
        }
        ImGui::EndChild();
        ImGui::SameLine();
      } else {
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##topics",topics[selected].title)) {
          for (int i=0;i<results.count;++i) {
            const auto id=results.ids[i];
            if (ImGui::Selectable(topics[id].title,id==selected)) { selected=id; reset=true; }
            if (id==selected) ImGui::SetItemDefaultFocus();
          }
          ImGui::EndCombo();
        }
      }
      if (reset) ImGui::SetNextWindowScroll({0,0});
      if (ImGui::BeginChild("instructions",{0,std::max(120*u,ImGui::GetContentRegionAvail().y)},
                            ImGuiChildFlags_Borders)) {
        const auto& topic=topics[selected];
        if (wide) ImGui::TextColored(ui::accent,"%s",topic.title);
        ui::heading(topic.goal,21);
        ImGui::Spacing();
        for (int i=0;i<4;++i) {
          ImGui::TextColored(ui::accent,"%d",i+1);
          ImGui::SameLine();
          ImGui::TextWrapped("%s",topic.steps[i]);
          ImGui::Spacing();
        }
        ImGui::Separator();
        ui::caption(topic.tip);
        if (const auto* label=destination(selected)) {
          ImGui::Spacing();
          if (ui::button(label,true)) goToTopic=true;
        }
      }
      ImGui::EndChild();
    }
    if (goToTopic) {
      visible=false;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
    if (goToTopic) ImGui::SetNavCursorVisible(navigating);
  }
};
}  // namespace app::help

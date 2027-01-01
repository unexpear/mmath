#pragma once
#include <imgui.h>
#include <cstdio>
#include <mmathen/analysis/pitch.h>
#include "tuner_controls.h"
#include "tuner_calibration.h"
#include "desktop_style.h"
#include "instrument_voice.h"
#include "string_panel.h"
#include "analysis_profiles.h"

namespace app::tuner {
struct Panel {
  int instrument=General;
  music::Explorer music;
  music::Performance performance{music::Voice::Sine};
  StringPractice strings;
  PitchRange pitchRange() const { return instrument == Guitar ? PitchRange::Guitar : PitchRange::Music; }
  int room=1;
  float a4=440, tolerance=3;
  bool microphone=false, refined=false, showCalibration=false;
  int calibrationScrollFrames=0;
  double referenceTone=440;
  Calibration calibration;
  Reading last;

  void selectInstrument(int index) {
    instrument = index;
    performance.voice = music::defaultVoice(index);
    strings.setTuning(defaultTuning(index));
    music.stopRequested = music.previewing;
    music.previewError.clear();
    last = {};
  }

  void sectionControls() {
    ui::sameLineIfFits(ui::buttonWidth("Section mix"));
    if (ImGui::Button("Section mix")) ImGui::OpenPopup("orchestra-mix");
    ImGui::SetNextWindowSize({std::min(410 * ui::unit(), ImGui::GetIO().DisplaySize.x * .9f),0});
    if (ImGui::BeginPopup("orchestra-mix")) {
      auto& levels = performance.sections;
      const auto silent = [&levels] {
        return std::all_of(levels.begin(), levels.end(), [](float v){ return v == 0; });
      };
      ui::caption(silent() ? "Raise a section level or reset the mix."
                           : "Balance the sections, then listen.");
      const auto previous = levels;
      for (std::size_t i = 0; i < levels.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(music::sectionNames[i]);
        ui::sameLineIfFits(ui::buttonWidth("Solo"));
        if (ImGui::SmallButton("Solo")) {
          levels.fill(0);
          levels[i] = 1;
        }
        ImGui::SetNextItemWidth(-1);
        float percent = levels[i] * 100;
        if (ImGui::SliderFloat("##volume",&percent,0,100,"%.0f%%",ImGuiSliderFlags_AlwaysClamp))
          levels[i] = percent / 100;
        ImGui::PopID();
      }
      if (ImGui::Button("Reset mix")) levels = music::Performance{}.sections;
      if (previous != levels) music.previewError.clear();
      ui::sameLineIfFits(ui::buttonWidth("Hear mix"));
      ImGui::BeginDisabled(silent());
      if (ImGui::Button("Hear mix")) {
        if (strings.tuning >= 0) {
          const int i = strings.selected >= 0 ? strings.selected : 0;
          music.requestPreview({tunings[strings.tuning].midi[i] + strings.position});
        } else {
          auto notes = music::voicing(music.root, music.quality, music.inversion);
          if (notes.empty()) notes.push_back(music.root);
          music.requestPreview(std::move(notes));
        }
      }
      ImGui::EndDisabled();
      ui::sameLineIfFits(ui::buttonWidth("Stop"));
      ImGui::BeginDisabled(!music.previewing);
      if (ImGui::Button("Stop")) music.stopRequested = true;
      ImGui::EndDisabled();
      ImGui::EndPopup();
    }
  }

  void soundControls() {
    float width = 0;
    const char* current = "";
    for (const auto& item : music::voices) {
      if (item.voice == performance.voice) current = item.name;
      width = std::max(width, ui::buttonWidth(item.name) + ImGui::GetFrameHeight() + 1);
    }
    width += ImGui::GetStyle().ScrollbarSize;
    ui::sameLineIfFits(width + ImGui::CalcTextSize("Sound").x + ImGui::GetStyle().ItemInnerSpacing.x);
    if (ImGui::BeginCombo(ui::field("Sound", width, false).c_str(), current, ImGuiComboFlags_HeightLarge)) {
      for (const auto& item : music::voices) {
        switch (item.voice) {
          case music::Voice::Orchestra: ImGui::SeparatorText("Ensembles"); break;
          case music::Voice::Violin: ImGui::SeparatorText("Strings"); break;
          case music::Voice::Piccolo: ImGui::SeparatorText("Woodwinds"); break;
          case music::Voice::Trumpet: ImGui::SeparatorText("Brass"); break;
          case music::Voice::Timpani: ImGui::SeparatorText("Percussion"); break;
          case music::Voice::Harp: ImGui::SeparatorText("Plucked strings"); break;
          case music::Voice::ModelViolin: ImGui::SeparatorText("Physical models"); break;
          case music::Voice::FeltPiano: ImGui::SeparatorText("Mutes and felt"); break;
          case music::Voice::ViolinDuo: ImGui::SeparatorText("Section players"); break;
          case music::Voice::AltoFlute: ImGui::SeparatorText("Low woodwinds"); break;
          case music::Voice::ChamberStrings: ImGui::SeparatorText("Small ensembles"); break;
          default: break;
        }
        const bool chosen = item.voice == performance.voice;
        if (ImGui::Selectable(item.name, chosen) && !chosen) {
          performance.voice = item.voice;
          music.previewError.clear();
          music.stopRequested = music.previewing;
        }
        if (chosen) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Change the preview sound without changing the tuner target.");
    ui::sameLineIfFits(ui::buttonWidth("Playing style"));
    if (ImGui::Button("Playing style")) ImGui::OpenPopup("preview-style");
    const float popupWidth = std::min(380 * ui::unit(), ImGui::GetIO().DisplaySize.x * .9f);
    ImGui::SetNextWindowSize({popupWidth,0});
    if (ImGui::BeginPopup("preview-style")) {
      const bool pure = performance.voice == music::Voice::Sine;
      ImGui::BeginDisabled(pure);
      ImGui::SliderFloat(ui::field("Touch",145*ui::unit()).c_str(), &performance.touch,
                         0, 1, "%.2f", ImGuiSliderFlags_AlwaysClamp);
      ImGui::EndDisabled();
      ui::caption(pure ? "Pure tone plays a steady sine wave for tuning." :
                         "A lighter touch gives a softer, darker note.");
      ImGui::SliderInt(ui::field("Note spacing",145*ui::unit()).c_str(), &performance.stepMs,
                       150,900,"%d ms",ImGuiSliderFlags_AlwaysClamp);
      ui::caption("Spacing applies to arpeggios and open strings.");
      if (ImGui::Button("Reset sound and style")) {
        performance = {music::defaultVoice(instrument)};
        music.stopRequested = music.previewing;
        music.previewError.clear();
      }
      ImGui::EndPopup();
    }
    if (performance.voice == music::Voice::Orchestra) sectionControls();
  }

  void tunerCard(const mmathen::PitchEstimate& p, double level, bool active, double gate) {
    const float u=ui::unit();
    ui::caption("LIVE TUNER");
    if (strings.tuning < 0 || strings.chromatic) ui::caption("Chromatic - follows any single note");
    else if (strings.selected < 0) ui::caption(isCourseInstrument(instrument) ?
        "Auto courses - play one open course" : "Auto strings - play one open string");
    else {
      const auto& t = tunings[strings.tuning];
      ImGui::TextWrapped("%s %d, %s %d", isCourseInstrument(instrument) ? "Course" : "String",
                         t.strings-strings.selected, instruments[instrument].fretless ? "semitone" : "fret",
                         strings.position);
    }
    const auto color=!last.valid ? ui::muted : std::abs(last.deviation)<=tolerance
                     ? ui::accent : ImVec4(1,.76f,.45f,1);
    ImGui::PushStyleColor(ImGuiCol_Text,color);
    ui::heading(last.valid ? note(last.midi).c_str() : "--",64);
    ImGui::PopStyleColor();
    if(last.valid) ImGui::TextWrapped("%.2f Hz    %+.1f cents",last.rawHz,
                                     std::abs(last.deviation) < .05 ? 0.0 : last.deviation);
    else ui::caption("Listening for one clear note");
    const char* message=!active ? "Choose a microphone or play a recording" : level<=gate
        ? "Too quiet - play a clear note" : !last.valid ? "Let one note ring"
        : last.string>=0 && std::abs(last.deviation)>100 ? "Check the string or octave" : verdict(last,tolerance);
    ImGui::PushTextWrapPos();
    ImGui::TextColored(color,"%s",message);
    ImGui::PopTextWrapPos();
    if (last.valid) ui::caption(refined ? "Fine tracking" : "Following the note");
    else ImGui::Dummy({0,ImGui::GetTextLineHeight()}); // Avoid moving calibration controls as notes start or stop.
    const auto o=ImGui::GetCursorScreenPos();
    const float width=ImGui::GetContentRegionAvail().x;
    ImGui::InvisibleButton("cents-meter",{width,100*u});
    auto* d=ImGui::GetWindowDrawList();
    const float padding=16*u, span=std::max(1.0f,width-2*padding);
    const auto x=[&](double c){ return o.x+padding+span*static_cast<float>((c+50)/100); };
    d->AddRectFilled({x(-tolerance),o.y+14*u},{x(tolerance),o.y+62*u},IM_COL32(28,83,70,255),4*u);
    const bool compact=span/10 < ImGui::CalcTextSize("-50").x+ImGui::GetStyle().ItemInnerSpacing.x;
    for(int c=-50; c<=50; c+=10) {
      d->AddLine({x(c),o.y+32*u},{x(c),o.y+56*u},IM_COL32(123,148,167,255),u);
      if(compact && c!=0 && std::abs(c)!=20 && std::abs(c)!=50) continue;
      const auto label=std::to_string(c);
      d->AddText({x(c)-ImGui::CalcTextSize(label.c_str()).x/2,o.y+68*u},IM_COL32(148,169,186,255),label.c_str());
    }
    if(last.valid) d->AddCircleFilled({x(std::clamp(last.deviation,-50.0,50.0)),o.y+24*u},7*u,ImGui::ColorConvertFloat4ToU32(color));
    const int target = strings.selected >= 0 ? tunings[strings.tuning].midi[strings.selected] + strings.position
                                             : last.targetMidi;
    if(target >= 0) ImGui::TextWrapped("Target %s  /  %.2f Hz",note(target).c_str(),frequency(target,a4));
    else ImGui::Dummy({0,ImGui::GetTextLineHeight()});
    if(last.harmonic!=1) ImGui::TextWrapped("Harmonic assist: %.2f Hz / %.1f = %.2f Hz",last.rawHz,last.harmonic,last.hz);
    if(strings.tuning>=0) strings.targets(last,a4);
    if(ImGui::CollapsingHeader("Tuning settings")) {
      ImGui::SliderFloat(ui::field("A4 reference",160*u).c_str(),&a4,430,450,"%.1f Hz",ImGuiSliderFlags_AlwaysClamp);
      ImGui::SliderFloat(ui::field("Green window",160*u).c_str(),&tolerance,1,5,"+/- %.1f cents",ImGuiSliderFlags_AlwaysClamp);
      ImGui::Combo(ui::field("Room",160*u).c_str(),&room,"Quiet\0Normal\0Noisy\0");
      if(strings.tuning>=0) {
        ImGui::BeginDisabled(strings.selected<0);
        ImGui::Checkbox("Harmonic assist",&strings.assist);
        ImGui::EndDisabled();
        ImGui::TextWrapped("Assist adjusts harmonics toward the selected target. The heard frequency stays visible.");
      }
    }
    if(ImGui::CollapsingHeader("Signal details")) {
      ImGui::TextWrapped("Level %.1f dBFS  |  Confidence %.2f",level,p.confidence);
      ImGui::TextWrapped("Effects are bypassed in the tuner. The green window is a display tolerance, not an accuracy guarantee.");
      if(instrument!=Guitar) ImGui::TextWrapped("The tuner tracks one note at a time from 25 to 4500 Hz, limited by the recording sample rate.");
      if(instrument==Piano) ImGui::TextWrapped("Piano targets use equal temperament without stretch tuning.");
      if (calibration.applied && microphone) ImGui::TextWrapped("Before device correction: %.4f Hz",p.frequencyHz);
    }
    const bool requestedCalibration=showCalibration;
    if(showCalibration) { ImGui::SetNextItemOpen(true); showCalibration=false; }
    if(ImGui::CollapsingHeader("Device calibration")) {
      const bool justOpened=ImGui::IsItemToggledOpen();
      ImGui::TextWrapped("Use an independent reference tone with a known frequency. A tone from an uncalibrated computer cannot verify absolute accuracy.");
      ImGui::TextWrapped("This corrects microphone readings for this session. Changing the audio source clears it. A4 tuning and recording playback are separate.");
      ImGui::BeginDisabled(!microphone || calibration.collecting);
      const float inputW=ui::buttonWidth("1000.0000")+2*(ImGui::GetFrameHeight()+ImGui::GetStyle().ItemInnerSpacing.x);
      ImGui::InputDouble(ui::field("Reference tone (Hz)",inputW).c_str(),&referenceTone,.1,1,"%.4f");
      if(ImGui::Button("Measure reference")) calibration.start(referenceTone);
      ImGui::EndDisabled();
      if(!microphone) ui::caption("Choose a microphone to measure a reference");
      if(calibration.collecting) {
        ImGui::ProgressBar(static_cast<float>(calibration.progress()),{-1,0},"Hold the reference tone steady");
        if(ImGui::Button("Cancel measurement")) calibration.cancel();
      }
      if(calibration.applied) {
        ImGui::Text("Device correction: %+.2f ppm",calibration.ppm());
        if(ImGui::Button("Clear correction")) calibration.reset();
      }
      ImGui::TextWrapped("%s",calibration.message.c_str());
      if(justOpened || requestedCalibration) calibrationScrollFrames=2;
    }
  }

  void draw(const mmathen::PitchEstimate& p,double level,bool active) {
    const float u=ui::unit();
    ImGui::BeginChild("tuner-layout");
    const int previous=instrument;
    const float pickerWidth=std::max(190*u,ui::buttonWidth("General music")+ImGui::GetFrameHeight()+1);
    if(ImGui::BeginCombo(ui::field("Instrument",pickerWidth,false).c_str(),instruments[instrument].name,ImGuiComboFlags_HeightLarge)) {
      for(int i=0; i<static_cast<int>(std::size(instruments)); ++i) {
        if(ImGui::Selectable(instruments[i].name,instrument==i) && i!=instrument) selectInstrument(i);
        if(instrument==i) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }
    active = active && previous == instrument;
    if(strings.tuning>=0) strings.tuningPicker(music);
    soundControls();
    // Keep the fingerboard live when the tuner card is scrolled out of view.
    const double gate=room==0 ? -60 : room==2 ? -48 : -55;
    last=read(calibration.correct(p.frequencyHz,microphone),active && p.voiced && level>gate,
              strings.chromatic ? -1 : strings.tuning, strings.selected, a4, strings.assist, strings.position);
    // Stack both cards in one scrollable region when the keyboard would be too narrow.
    const float width=ImGui::GetContentRegionAvail().x-ImGui::GetStyle().ItemSpacing.x;
    const bool wide=width>900*u;
    const auto flags=ImGuiChildFlags_Borders | (wide ? 0 : ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysAutoResize);
    if(ImGui::BeginChild("tuner-card",{wide ? width*5/9 : 0,0},flags)) {
      tunerCard(p,level,active,gate);
      if(wide && calibrationScrollFrames>0) ImGui::SetScrollHereY(1);
    }
    ImGui::EndChild();
    if(!wide && calibrationScrollFrames>0) ImGui::SetScrollHereY(1);
    if(calibrationScrollFrames>0) --calibrationScrollFrames;
    if(wide) ImGui::SameLine();
    if(ImGui::BeginChild("chord-card",{0,0},flags)) {
      if(strings.tuning>=0) strings.draw(a4,last,music,performance.voice != music::Voice::Sine);
      else music.draw(a4,last.valid ? last.midi : -1, instrument == Orchestra);
    }
    ImGui::EndChild();
    if(strings.tuning<0 && music.scaleScrollFrames>0) {
      if(!wide) ImGui::SetScrollHereY(1);
      --music.scaleScrollFrames;
    }
    ImGui::EndChild();
  }
};
}

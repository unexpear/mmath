#pragma once
#include <imgui.h>

#include <algorithm>
#include <string>

namespace app::ui {
inline const ImVec4 accent{.35f, .85f, .73f, 1};
inline const ImVec4 muted{.58f, .66f, .73f, 1};
inline float unit() { return ImGui::GetFontSize() / 16.0f; }
inline float buttonWidth(const char* label) {
  return ImGui::CalcTextSize(label, nullptr, true).x + 2.0f * ImGui::GetStyle().FramePadding.x;
}
inline float checkWidth(const char* label) {
  return ImGui::GetFrameHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(label, nullptr, true).x;
}
inline void sameLineIfFits(float nextWidth) {
  const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + nextWidth <= right) ImGui::SameLine();
}
// Reserve the arrow and widest preview, even when a shorter option is selected.
inline float comboWidth(const auto& labels) {
  float widest = 0.0f;
  for (const char* label : labels) widest = std::max(widest, buttonWidth(label));
  return widest + ImGui::GetFrameHeight() + 1.0f;
}
// Move the label above the widget when both cannot fit beside one another.
inline std::string field(const char* label, float minWidth, bool expand = true) {
  const float available = ImGui::GetContentRegionAvail().x;
  const float labelWidth = ImGui::CalcTextSize(label).x + ImGui::GetStyle().ItemInnerSpacing.x;
  if (minWidth > available - labelWidth) {
    ImGui::TextWrapped("%s", label);
    ImGui::SetNextItemWidth(-1.0f);
    return std::string("###") + label;
  }
  ImGui::SetNextItemWidth(expand ? std::clamp(available * 0.55f, minWidth, available - labelWidth) : minWidth);
  return label;
}
// Selectable doesn't wrap automatically. Let the popup size itself to whole lines.
inline bool wrappedSelectable(const char* label, bool selected) {
  const float maxWidth = ImGui::GetIO().DisplaySize.x * 0.8f;
  if (ImGui::CalcTextSize(label).x <= maxWidth) return ImGui::Selectable(label, selected);
  std::string lines;
  const char* end = label + std::char_traits<char>::length(label);
  while (label < end) {
    const char* next = ImGui::GetFont()->CalcWordWrapPosition(ImGui::GetFontSize(), label, end, maxWidth);
    if (!lines.empty()) lines += '\n';
    lines.append(label, next);
    label = next;
    while (label < end && *label == ' ') ++label;
  }
  return ImGui::Selectable(lines.c_str(), selected);
}
inline void heading(const char* text, float size = 24) {
  ImGui::PushFont(nullptr, size);
  ImGui::TextWrapped("%s", text);
  ImGui::PopFont();
}
inline void caption(const char* text) {
  ImGui::PushTextWrapPos();
  ImGui::TextColored(muted, "%s", text);
  ImGui::PopTextWrapPos();
}
inline bool button(const char* text, bool selected, ImVec2 size = {}) {
  if (selected) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(.16f, .38f, .36f, 1));
    ImGui::PushStyleColor(ImGuiCol_Text, accent);
  }
  const bool clicked = ImGui::Button(text, size);
  if (selected) ImGui::PopStyleColor(2);
  return clicked;
}
inline void theme(float dpi) {
  ImGui::StyleColorsDark();
  auto& s = ImGui::GetStyle();
  s.WindowPadding = {20, 18}; s.FramePadding = {12, 7}; s.ItemSpacing = {10, 10};
  s.ChildRounding = 12; s.FrameRounding = 6; s.PopupRounding = 8;
  s.GrabRounding = 5; s.TabRounding = 6; s.ScrollbarRounding = 6;
  s.WindowBorderSize = 0; s.ChildBorderSize = 1; s.FrameBorderSize = 0;
  s.Colors[ImGuiCol_WindowBg] = {.045f, .061f, .082f, 1};
  s.Colors[ImGuiCol_ChildBg] = {.065f, .09f, .12f, 1};
  s.Colors[ImGuiCol_ModalWindowDimBg] = {.01f, .02f, .035f, .72f};
  s.Colors[ImGuiCol_PopupBg] = {.08f, .11f, .15f, 1};
  s.Colors[ImGuiCol_Border] = {.15f, .20f, .25f, 1};
  s.Colors[ImGuiCol_Text] = {.90f, .94f, .97f, 1};
  s.Colors[ImGuiCol_TextDisabled] = muted;
  s.Colors[ImGuiCol_FrameBg] = {.105f, .145f, .19f, 1};
  s.Colors[ImGuiCol_FrameBgHovered] = {.15f, .23f, .28f, 1};
  s.Colors[ImGuiCol_FrameBgActive] = {.18f, .30f, .32f, 1};
  s.Colors[ImGuiCol_Button] = {.12f, .18f, .23f, 1};
  s.Colors[ImGuiCol_ButtonHovered] = {.18f, .30f, .35f, 1};
  s.Colors[ImGuiCol_ButtonActive] = {.20f, .40f, .39f, 1};
  s.Colors[ImGuiCol_Header] = {.10f, .17f, .22f, 1};
  s.Colors[ImGuiCol_HeaderHovered] = {.17f, .29f, .33f, 1};
  s.Colors[ImGuiCol_HeaderActive] = {.18f, .36f, .36f, 1};
  s.Colors[ImGuiCol_CheckMark] = accent;
  // Slider values are drawn over the grip, so keep it dark enough for light text.
  s.Colors[ImGuiCol_SliderGrab] = {.10f, .40f, .37f, 1};
  s.Colors[ImGuiCol_SliderGrabActive] = {.11f, .46f, .41f, 1};
  s.ScaleAllSizes(dpi); s.FontScaleDpi = dpi;
}
}

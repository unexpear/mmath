#pragma once
// Step 23: the Player Builder window. Pick an instrument, shape how the
// player plays it with plain-English sliders (grouped; each with a tooltip,
// where its default comes from, and a Reset), listen to a short phrase
// rendered in the background, and keep named players in
// %APPDATA%\mmathEn\players.txt (player_builder.h). Step 24.1: a file that
// exists but can't be read blocks Save and Delete (nothing is overwritten),
// each save re-reads the file and keeps players.txt.bak, and lines the app
// can't use are kept and listed with their line numbers.
// Step 24.2: the saved-players logic lives in player_library.h (tested);
// this panel adds the confirmations: unsaved changes before a load or
// replacing a saved player, import name clashes; Revert to saved;
// Export / Import (.mmplayer) and Open folder; help on keyboard focus.
//
// The panel owns its render thread. The app takes finished audio from
// takeAudio() and plays it through its normal transport; wantStop() asks it
// to stop playback.

#include "desktop_style.h"
#include "player_audition.h"
#include "player_library.h"

#include <mmathen/instruments/player_builder.h>

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <functional>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace app::builder {

struct PlayRequest {
  std::vector<double> mono;  // 48 kHz, already levelled for playback
  std::string name;
};

class Panel {
 public:
  Panel() = default;
  Panel(const Panel&) = delete;
  Panel& operator=(const Panel&) = delete;
  ~Panel() { shutdown(); }

  // The window file dialogs belong to (set by the app).
  SDL_Window* window = nullptr;
  std::function<bool(const std::filesystem::path&)> allowWrite;
  [[nodiscard]] const std::filesystem::path& playersPath() const { return lib_.path(); }
  [[nodiscard]] bool failed() const { return renderFailed_; }
  [[nodiscard]] bool dialogOpen() const {
    return dialog_ || exporting_.has_value() || !importing_.players.empty() || pendingTrack_.has_value();
  }
  [[nodiscard]] std::optional<CustomPlayer> takeTrackPlayer() { return std::exchange(trackPlayer_, std::nullopt); }
  // Copy the track before navigating. The score remains untouched until
  // Use on track, and the original draft stays intact until confirmation.
  [[nodiscard]] bool editTrack(PlayerInstrument i, const PlayerValues& settings) {
    if (dialogOpen() || pendingLoad_ >= 0) return false;
    trackEditCancelled_ = false;
    return openTrack(i, settings, false);
  }
  [[nodiscard]] bool trackEditCancelled() { return std::exchange(trackEditCancelled_, false); }
  void update() {
    poll();
    takeDialogResults();
  }
  void playbackEnded() {
    // update() may already have produced the next audio for takeAudio().
    if (playing_ && !ready_) setStatus("Preview finished.", false);
  }
  void cancelPlayback() {
    if (job_ || playing_) setStatus("Stopped.", false);
    stopAudition();
    stopPlayback_ = false;
    dialog_.reset();  // Detach any late callbacks from the previous view.
    exporting_.reset();
    importing_ = {};
    askImport_ = false;
    pendingTrack_.reset();
    pendingLoad_ = -1;
    askLoad_ = false;
    trackEditCancelled_ = false;
    trackPlayer_.reset();
  }
  void shutdown() {
    cancelPlayback();
    stopWorker();
  }

  // Another saved-players file (set before the first draw).
  void setPlayersPath(const std::filesystem::path& p) { lib_.setPath(p); }
  void select(PlayerInstrument i) {
    if (lib_.instrument() == i) return;
    stopAudition();
    lib_.select(i);
    setStatus("Press Play to hear this player.", false);
  }
  [[nodiscard]] bool busy() const { return job_ != nullptr; }
  [[nodiscard]] std::optional<PlayRequest> takeAudio() { return std::exchange(ready_, std::nullopt); }
  [[nodiscard]] bool wantStop() { return std::exchange(stopPlayback_, false); }
  // Starts a render as the Play button does (for --builder captures).
  void play(bool compare = false) { start(compare); }
  // Loads a saved player by "instrument:name", or by name alone when only
  // one player has it (for --builder-load captures). On failure the reason
  // is in loadError().
  bool loadByName(const std::string& spec) {
    lib_.ensureLoaded();
    const int k = mmathen::findPlayer(lib_.players(), spec, loadError_);
    if (k < 0) return false;
    savedSel_ = k;
    loadNow(k);
    return true;
  }
  [[nodiscard]] const std::string& loadError() const { return loadError_; }

  [[nodiscard]] bool anyUnsaved() const { return lib_.anyUnsaved(); }
  [[nodiscard]] std::string unsavedPlayers() const {
    std::string names;
    for (auto i : lib_.unsavedInstruments()) {
      if (!names.empty()) names += ", ";
      names += mmathen::playerInstrumentInfo(i).label;
    }
    return names;
  }

  void draw() {
    update();
    lib_.ensureLoaded();
    (void)lib_.values();
    const float u = ui::unit();
    const auto avail = ImGui::GetContentRegionAvail();
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    ImGui::BeginDisabled(dialog_ != nullptr || pendingTrack_.has_value());
    if (avail.x < 1070 * u || avail.y < 460 * u) {
      // Keep listening and editing accessible without horizontal scrolling.
      ImGui::BeginChild("pb-compact");
      ImGui::SetNextItemWidth(-1);
      if (ImGui::BeginCombo("##instrument", mmathen::playerInstrumentInfo(lib_.instrument()).label)) {
        drawInstrumentList();
        ImGui::EndCombo();
      }
      drawListen();
      ImGui::Separator();
      if (ui::button("Shape player", !showSaved_)) showSaved_ = false;
      ui::sameLineIfFits(ui::buttonWidth("My players"));
      if (ui::button("My players", showSaved_)) showSaved_ = true;
      if (showSaved_) drawSaved();
      else drawSliders();
      ImGui::EndChild();
    } else {
      const float leftW = std::clamp(avail.x * 0.18f, 235.0f * u, 280.0f * u);
      const float rightW = std::clamp(avail.x * 0.29f, 350.0f * u, 450.0f * u);
      const float midW = avail.x - leftW - rightW - 2 * gap;
      ImGui::BeginChild("pb-instruments", ImVec2(leftW, 0), ImGuiChildFlags_Borders);
      drawInstrumentList();
      ImGui::EndChild();
      ImGui::SameLine();
      ImGui::BeginChild("pb-sliders", ImVec2(midW, 0), ImGuiChildFlags_Borders);
      drawSliders();
      ImGui::EndChild();
      ImGui::SameLine();
      ImGui::BeginChild("pb-right", ImVec2(0, 0), ImGuiChildFlags_Borders);
      drawListen();
      ImGui::Separator();
      drawSaved();
      ImGui::EndChild();
    }
    ImGui::EndDisabled();
    drawPrompts();
  }

 private:
  struct Job {
    std::thread thread;
    std::atomic<bool> cancel{false}, done{false};
    std::atomic<float> progress{0.0f}, progress2{0.0f};  // built-in render, then yours
    bool compare = false;
    PlayerInstrument instrument{};
    audition::Phrase phrase{};
    mmathen::PlayerRig custom, standard;
    bool needStandard = false, customized = false, renderError = false;
    audition::Audition standardOut, customOut;
    std::string label;
  };
  struct CacheKey {
    PlayerInstrument i;
    audition::Phrase p;
    bool operator<(const CacheKey& o) const {
      return std::make_pair(static_cast<int>(i), static_cast<int>(p)) < std::make_pair(static_cast<int>(o.i), static_cast<int>(o.p));
    }
  };
  struct Dialog {
    std::optional<CustomPlayer> player;  // empty for import
    std::string initialPath, chosen;
    bool error = false;
    std::atomic<bool> done{false};
  };
  struct Export {
    CustomPlayer player;
    std::filesystem::path path;
  };

  PlayerLibrary lib_;
  audition::Phrase phrase_ = audition::Phrase::Tune;
  std::unique_ptr<Job> job_;
  std::map<CacheKey, std::vector<double>> standard_;  // the built-in player's render, per phrase
  std::optional<PlayRequest> ready_;
  bool stopPlayback_ = false, renderFailed_ = false, showSaved_ = false;
  std::optional<CustomPlayer> trackPlayer_;
  std::string status_ = "Pick an instrument, move a slider, then press Play.";
  bool statusWarn_ = false, playing_ = false;
  int savedSel_ = -1;
  struct DraftName { char text[256] = "My player"; };  // kPlayerNameMaxChars UTF-8 characters fit
  std::map<PlayerInstrument, DraftName> names_;
  std::string pendingDelete_;
  std::string loadError_;
  int pendingLoad_ = -1;          // a load waiting for "discard unsaved changes?"
  std::optional<CustomPlayer> pendingTrack_;
  bool trackEditCancelled_ = false;
  bool askLoad_ = false, askOverwrite_ = false, askDelete_ = false, askWarnings_ = false;
  std::string pendingSaveName_;
  std::shared_ptr<Dialog> dialog_;
  std::optional<Export> exporting_;
  PlayerLibrary::ImportFile importing_;
  bool askImport_ = false;

  static bool selectable(const char* id, const std::string& label, bool selected, ImGuiSelectableFlags flags = 0) {
    const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float height = ImGui::CalcTextSize(label.c_str(), nullptr, false, width).y;
    const bool clicked = ImGui::Selectable(id, selected, flags, {width, height});
    ImGui::GetWindowDrawList()->AddText(nullptr, 0, pos, ImGui::GetColorU32(ImGuiCol_Text), label.c_str(), nullptr, width);
    return clicked;
  }
  static bool modal(const char* title) {
    const ImVec2 size = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize({std::min(520.0f * ui::unit(), size.x * .94f), 0});
    ImGui::SetNextWindowSizeConstraints({0, 0}, {size.x * .94f, size.y * .94f});
    return ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize);
  }

  // --- 1. instrument list ---------------------------------------------------
  void drawInstrumentList() {
    ui::heading("Pick an instrument", 19);
    ImGui::Spacing();
    std::string category;
    for (const auto& info : mmathen::playerInstruments()) {
      if (category != info.category) {
        category = info.category;
        ImGui::Spacing();
        ui::caption(info.category);
      }
      const bool sel = info.id == lib_.instrument();
      const bool unsaved = lib_.unsaved(info.id);
      std::string label = std::string("  ") + info.label;
      if (unsaved) label += "  *";
      // Switching keeps every instrument's edits (marked *), so nothing
      // is lost and no question is needed.
      if (selectable((std::string("##pbi") + info.key).c_str(), label, sel)) select(info.id);
      if (unsaved && (ImGui::IsItemHovered() || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible)))
        ImGui::SetTooltip("Changed and not saved yet. The changes stay while you look at other instruments.");
    }
  }

  // --- 2. sliders -------------------------------------------------------------
  static const char* sourceText(mmathen::FieldSource s) {
    using S = mmathen::FieldSource;
    switch (s) {
      case S::Measured: return "measured";
      case S::Verify: return "from research";
      case S::Tuned: return "tuned by ear";
      default: return "best guess";
    }
  }
  static ImVec4 sourceColor(mmathen::FieldSource s) {
    using S = mmathen::FieldSource;
    switch (s) {
      case S::Measured: return ImVec4(.35f, .85f, .55f, 1);
      case S::Verify: return ImVec4(.95f, .78f, .35f, 1);
      case S::Tuned: return ImVec4(.45f, .70f, 1.0f, 1);
      default: return ui::muted;
    }
  }
  static std::string shown(const PlayerField& f, double stored) {
    char buf[64];
    if (f.toggle) return stored >= 0.5 ? "on" : "off";
    const double x = stored * f.displayScale;
    const int dp = displayDecimals(f);
    std::snprintf(buf, sizeof buf, "%.*f", dp, x);
    std::string s = buf;
    if (std::string(f.unit) == "x") return s + "x";
    if (f.unit[0]) s += std::string(" ") + f.unit;
    return s;
  }
  static std::string sliderFormat(const PlayerField& f) {
    const std::string unit = f.unit;
    const std::string fmt = "%." + std::to_string(displayDecimals(f)) + "f";
    if (unit == "%") return fmt + " %%";
    if (unit == "x") return fmt + "x";
    if (!unit.empty()) return fmt + " " + unit;
    return fmt;
  }
  // Help for a setting: on mouse hover, and on keyboard focus (Tab / arrows).
  static bool wantsHelp() { return ImGui::IsItemHovered() || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible); }

  void drawField(const PlayerField& f, float labelW) {
    const float u = ui::unit();
    const double stored = lib_.values()[f.key];
    const bool changed = stored != f.defaultValue;
    const float width = ImGui::GetContentRegionAvail().x;
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float endW = ImGui::CalcTextSize("from research").x + ui::buttonWidth("Reset") + 2 * gap;
    const bool singleRow = width >= labelW + gap + 150 * u + endW;
    const bool stackSource = width < 150 * u + endW;
    ImGui::PushID(f.key);
    if (singleRow) ImGui::AlignTextToFramePadding();
    if (changed) ImGui::PushStyleColor(ImGuiCol_Text, ui::accent);
    ImGui::TextWrapped("%s", f.label);
    if (changed) ImGui::PopStyleColor();
    const bool hoverLabel = ImGui::IsItemHovered();
    if (singleRow) ImGui::SameLine(0, labelW - ImGui::GetItemRectSize().x + gap);
    ImGui::SetNextItemWidth(stackSource ? -1 : ImGui::GetContentRegionAvail().x - endW);
    if (f.toggle) {
      bool on = stored >= 0.5;
      if (ImGui::Checkbox(on ? "On" : "Off", &on)) lib_.setValue(f, on ? 1.0 : 0.0);
    } else if (f.integer) {
      int x = static_cast<int>(std::llround(stored));
      if (ImGui::SliderInt("##v", &x, static_cast<int>(f.minValue), static_cast<int>(f.maxValue), "%d", ImGuiSliderFlags_AlwaysClamp))
        lib_.setValue(f, x);
    } else {
      float x = static_cast<float>(stored * f.displayScale);
      const std::string fmt = sliderFormat(f);
      if (ImGui::SliderFloat("##v", &x, static_cast<float>(f.minValue * f.displayScale), static_cast<float>(f.maxValue * f.displayScale),
                             fmt.c_str(), ImGuiSliderFlags_AlwaysClamp))
        lib_.setValue(f, static_cast<double>(x) / f.displayScale);  // snapped: back on the default reads as unchanged
    }
    const bool helpSlider = wantsHelp();
    if (!stackSource) ImGui::SameLine();
    ImGui::TextColored(sourceColor(f.source), "%s", sourceText(f.source));
    const bool hoverSource = ImGui::IsItemHovered();
    ui::sameLineIfFits(ui::buttonWidth("Reset"));
    ImGui::BeginDisabled(!changed);
    if (ImGui::Button("Reset")) lib_.resetField(f);
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible))
      ImGui::SetTooltip("Back to the built-in player's %s.", shown(f, f.defaultValue).c_str());
    if (hoverLabel || helpSlider || hoverSource) {
      ImGui::BeginTooltip();
      ImGui::PushTextWrapPos(std::min(ImGui::GetFontSize() * 30.0f, ImGui::GetIO().DisplaySize.x * .8f));
      ImGui::TextUnformatted(f.tooltip);
      ImGui::TextColored(ui::muted, "Built-in player: %s   Safe range: %s to %s", shown(f, f.defaultValue).c_str(),
                         shown(f, f.minValue).c_str(), shown(f, f.maxValue).c_str());
      ImGui::TextColored(sourceColor(f.source), "Where the default comes from (%s): %s", sourceText(f.source), f.citation);
      ImGui::PopTextWrapPos();
      ImGui::EndTooltip();
    }
    if (stored != lib_.values().at(f.key)) settingsChanged();
    ImGui::PopID();
  }

  void drawSliders() {
    const PlayerInstrument inst = lib_.instrument();
    const auto& info = mmathen::playerInstrumentInfo(inst);
    ui::heading("Shape the player", 19);
    const int changed = lib_.changedFromBuiltIn(inst);
    const auto saved = lib_.savedName(inst);
    const bool track = lib_.fromTrack(inst);
    const char* revert = track ? "Revert to track" : "Revert to saved";
    ui::sameLineIfFits(ui::buttonWidth(revert));
    ImGui::BeginDisabled(!lib_.canRevert());
    if (ImGui::Button(revert)) {
      lib_.revertToSaved();
      settingsChanged();
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible))
      ImGui::SetTooltip("%s", track ? "Restore the settings copied from the track when you opened it."
                                    : saved ? ("Put every slider back to the saved player \"" + *saved + "\".").c_str()
                                    : "Load or save a player first; then this undoes changes made since.");
    ui::sameLineIfFits(ui::buttonWidth("Reset all"));
    ImGui::BeginDisabled(changed == 0);
    if (ImGui::Button("Reset all")) {
      lib_.resetToBuiltIn();
      settingsChanged();
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible))
      ImGui::SetTooltip("Put every slider back to the built-in player.");
    std::string line = info.label;
    if (track) line += ", editing a copy from Arrange.  ";
    else if (saved) line += ", editing your saved player \"" + *saved + "\".  ";
    else line += std::string(", starting from the built-in \"") +
                 mmathen::builtInPlayerName(mmathen::builtInPlayer(inst)) + "\" player.  ";
    line += changed == 0 ? "Same as the built-in player." : std::to_string(changed) + (changed == 1 ? " setting differs" : " settings differ") + " from the built-in player.";
    if (lib_.unsaved(inst)) line += "  Not saved.";
    ui::caption(line.c_str());
    ui::caption("Hover or Tab to any setting for what it does and where its starting value comes from.");
    ImGui::Separator();
    const auto fields = mmathen::playerFields(inst);
    // Groups in first-seen order.
    std::vector<std::string> groups;
    for (const auto& f : fields)
      if (std::find(groups.begin(), groups.end(), f.group) == groups.end()) groups.emplace_back(f.group);
    // Mistakes go last.
    std::stable_partition(groups.begin(), groups.end(), [](const std::string& g) { return g != "Mistakes"; });
    float labelW = 0;
    for (const auto& f : fields) labelW = std::max(labelW, ImGui::CalcTextSize(f.label).x);
    for (const auto& g : groups) {
      ImGui::SetNextItemOpen(true, ImGuiCond_Once);
      if (!ImGui::CollapsingHeader(g.c_str())) continue;
      for (const auto& f : fields)
        if (g == f.group) drawField(f, labelW);
      ImGui::Spacing();
    }
  }

  void drawListen() {
    ui::heading("Listen", 19);
    const char* cur = audition::phraseLabel(lib_.instrument(), phrase_);
    const bool small = ui::buttonWidth(cur) + ImGui::GetFrameHeight() > ImGui::GetContentRegionAvail().x;
    if (small) ImGui::TextWrapped("%s", cur);
    ImGui::SetNextItemWidth(-1);
    if (ImGui::BeginCombo("##phrase", small ? "Choose phrase" : cur)) {
      for (audition::Phrase p : {audition::Phrase::Tune, audition::Phrase::Scale}) {
        if (ui::wrappedSelectable(audition::phraseLabel(lib_.instrument(), p), p == phrase_) && phrase_ != p) {
          phrase_ = p;
          stopAudition();
          setStatus("Press Play to hear this phrase.", false);
        }
      }
      ImGui::EndCombo();
    }
    ImGui::BeginDisabled(busy());
    if (ImGui::Button("Play")) start(false);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Hear your player play the phrase.");
    ui::sameLineIfFits(ui::buttonWidth("Compare"));
    if (ImGui::Button("Compare")) start(true);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("Hear the built-in player first, then yours with the same gain.");
    ImGui::EndDisabled();
    ui::sameLineIfFits(ui::buttonWidth("Stop"));
    if (ImGui::Button("Stop")) {
      stopAudition();
      setStatus("Stopped.", false);
    }
    ui::sameLineIfFits(ui::buttonWidth("Use on track"));
    if (ImGui::Button("Use on track")) {
      trackPlayer_ = CustomPlayer{mmathen::cleanPlayerName(names_[lib_.instrument()].text),
                                  lib_.instrument(), lib_.trackValues(), {}};
    }
    if (wantsHelp()) ImGui::SetTooltip("Apply this instrument and its current settings to the selected arranger track.");
    if (job_) {
      const float p = job_->needStandard && job_->customized
          ? 0.5f * (job_->progress.load() + job_->progress2.load()) : job_->progress.load() + job_->progress2.load();
      char buf[64];
      std::snprintf(buf, sizeof buf, "Rendering %.0f%%", 100.0 * static_cast<double>(p));
      ImGui::ProgressBar(p, ImVec2(-1, 0), buf);
    } else {
      ImGui::Spacing();
    }
    ImGui::PushTextWrapPos(0);
    if (statusWarn_) ImGui::TextColored(ImVec4(1, .68f, .38f, 1), "%s", status_.c_str());
    else ui::caption(status_.c_str());
    ImGui::PopTextWrapPos();
  }

  // --- 4. saved players -----------------------------------------------------------
  [[nodiscard]] bool hasSel() const { return savedSel_ >= 0 && savedSel_ < static_cast<int>(lib_.players().size()); }
  void drawSaved() {
    const float u = ui::unit();
    ui::heading("My players", 19);
    const float box = ImGui::GetContentRegionAvail().x - ui::buttonWidth("Save") - ImGui::GetStyle().ItemSpacing.x;
    const bool inlineSave = box > ui::buttonWidth("Name this player");
    ImGui::SetNextItemWidth(inlineSave ? box : -1);
    auto& name = names_[lib_.instrument()].text;
    ImGui::PushID(static_cast<int>(lib_.instrument()));
    ImGui::InputTextWithHint("##name", "Name this player", name, sizeof name);
    ImGui::PopID();
    if (inlineSave) ImGui::SameLine();
    const std::string clean = mmathen::cleanPlayerName(name);
    const bool canSave = lib_.canSave();
    ImGui::BeginDisabled(clean.empty() || !canSave);
    if (ImGui::Button("Save") && canEditLibrary()) {
      if (lib_.nameTaken(clean)) {
        pendingSaveName_ = clean;
        askOverwrite_ = true;
      } else {
        save(clean);
      }
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible))
      ImGui::SetTooltip("%s", canSave ? "Keep these settings under this name (asks before replacing one)."
                                      : "Saving is off until the players file can be read (see the note below the list).");
    const float listH = std::clamp(ImGui::GetContentRegionAvail().y - 6 * ImGui::GetFrameHeightWithSpacing(), 110 * u, 300 * u);
    ImGui::BeginChild("pb-list", ImVec2(0, listH), ImGuiChildFlags_FrameStyle);
    const auto& players = lib_.players();
    if (players.empty()) ui::caption("No saved players yet.");
    for (int k = 0; k < static_cast<int>(players.size()); ++k) {
      const auto& p = players[static_cast<std::size_t>(k)];
      const std::string label = p.name + "   (" + mmathen::playerInstrumentInfo(p.instrument).label + ")";
      if (selectable(("##pbs" + std::to_string(k)).c_str(), label, k == savedSel_, ImGuiSelectableFlags_AllowDoubleClick)) {
        savedSel_ = k;
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) askToLoad(k);
      }
    }
    ImGui::EndChild();
    const bool has = hasSel();
    ImGui::BeginDisabled(!has);
    if (ImGui::Button("Load")) askToLoad(savedSel_);
    ui::sameLineIfFits(ui::buttonWidth("Delete"));
    ImGui::BeginDisabled(!canSave);
    if (ImGui::Button("Delete")) {
      pendingDelete_ = lib_.players()[static_cast<std::size_t>(savedSel_)].name;
      askDelete_ = true;
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();

    ImGui::BeginDisabled(!has);
    if (ImGui::Button("Export...")) startExport();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible))
      ImGui::SetTooltip("Save the selected player as one .mmplayer file to share.");
    ui::sameLineIfFits(ui::buttonWidth("Import..."));
    ImGui::BeginDisabled(!canSave);
    if (ImGui::Button("Import...")) startImport();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible))
      ImGui::SetTooltip("Add players from a .mmplayer (or players.txt) file.");
    ui::sameLineIfFits(ui::buttonWidth("Open folder"));
    if (ImGui::Button("Open folder")) openFolder();
    if (ImGui::IsItemHovered() || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible))
      ImGui::SetTooltip("Show the folder with players.txt and its backup.");
    drawFileNotice();
    const std::string where = "Saved in " + utf8(lib_.path());
    ui::caption(where.c_str());
  }

  // Keep modal IDs independent of which child window opened them. Resizing
  // across the compact layout breakpoint must not dismiss a confirmation.
  void drawPrompts() {
    if (std::exchange(askDelete_, false)) ImGui::OpenPopup("Delete player?");
    if (modal("Delete player?")) {
      ImGui::TextWrapped("Delete \"%s\"? The previous file is kept as players.txt.bak.", pendingDelete_.c_str());
      if (ImGui::Button("Delete")) {
        if (canEditLibrary()) report(lib_.remove(savedSel_));
        savedSel_ = -1;
        ImGui::CloseCurrentPopup();
      }
      ui::sameLineIfFits(ui::buttonWidth("Keep it"));
      if (ImGui::Button("Keep it")) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
    drawFileWarnings();
    drawLoadPrompt();
    drawOverwritePrompt();
    drawImportPrompt();
    drawExportPrompt();
  }

  // The players file's state: a red note when it can't be read (Save and
  // Delete are off, with Try again), an orange one listing the lines the
  // app kept but could not use.
  void drawFileNotice() {
    ImGui::PushTextWrapPos();
    using S = mmathen::PlayersFileState;
    if (lib_.state() == S::Unreadable) {
      ImGui::TextColored(ImVec4(1, .45f, .40f, 1), "Can't read the players file, so saving is off.");
      if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s (%s).\nNothing has been changed in it.", utf8(lib_.path()).c_str(), lib_.fileError().c_str());
      ui::sameLineIfFits(ui::buttonWidth("Try again"));
      if (ImGui::SmallButton("Try again")) reloadList();
    } else if (lib_.state() == S::Newer) {
      ImGui::TextColored(ImVec4(1, .68f, .38f, 1), "Saved by a newer version: read-only here.");
    }
    const auto& warnings = lib_.warnings();
    if (!warnings.empty()) {
      char line[96];
      std::snprintf(line, sizeof line, "%d line%s in the file need%s a look (kept unchanged).", static_cast<int>(warnings.size()),
                    warnings.size() == 1 ? "" : "s", warnings.size() == 1 ? "s" : "");
      ImGui::TextColored(ImVec4(1, .68f, .38f, 1), "%s", line);
      ui::sameLineIfFits(ui::buttonWidth("Show"));
      if (ImGui::SmallButton("Show")) askWarnings_ = true;
    }
    ImGui::PopTextWrapPos();
  }
  void drawFileWarnings() {
    if (std::exchange(askWarnings_, false)) ImGui::OpenPopup("Players file problems");
    if (modal("Players file problems")) {
      ImGui::TextWrapped("%s", utf8(lib_.path()).c_str());
      ui::caption("Lines the app could not use. They stay in the file exactly as written; fix them in a text editor, then press Reload.");
      ImGui::BeginChild("pb-warn", ImVec2(0, ImGui::GetIO().DisplaySize.y * .4f), ImGuiChildFlags_FrameStyle);
      for (const auto& w : lib_.warnings()) ImGui::TextWrapped("line %d: %s", w.line, w.message.c_str());
      ImGui::EndChild();
      if (ImGui::Button("Reload")) reloadList();
      ui::sameLineIfFits(ui::buttonWidth("Close"));
      if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
  }

  // --- confirmations ------------------------------------------------------------------
  bool openTrack(PlayerInstrument i, const PlayerValues& settings, bool discard) {
    switch (lib_.loadTrack(i, settings, discard)) {
      case PlayerLibrary::TrackLoad::Invalid:
        return false;
      case PlayerLibrary::TrackLoad::ConfirmDiscard:
        pendingTrack_ = CustomPlayer{{}, i, settings, {}};
        askLoad_ = true;
        break;
      case PlayerLibrary::TrackLoad::Opened:
        stopAudition();
        if (!lib_.unsaved(i)) names_[i] = {};
        savedSel_ = -1;
        showSaved_ = false;
        setStatus("Use on track sends these settings back to Arrange. Save keeps a separate player.", false);
        break;
    }
    return true;
  }
  void askToLoad(int k) {
    if (lib_.loadWouldDiscard(k)) {
      pendingLoad_ = k;
      askLoad_ = true;
    } else {
      loadNow(k);
    }
  }
  void loadNow(int k) {
    const Outcome r = lib_.load(k);
    report(r);
    if (r.ok) {
      stopAudition();
      auto& name = names_[lib_.instrument()].text;
      std::snprintf(name, sizeof name, "%s", lib_.players()[static_cast<std::size_t>(k)].name.c_str());
    }
  }
  void drawLoadPrompt() {
    if (askLoad_) {
      ImGui::OpenPopup("Unsaved player changes");
      askLoad_ = false;
    }
    if (modal("Unsaved player changes")) {
      const bool ok = pendingLoad_ >= 0 && pendingLoad_ < static_cast<int>(lib_.players().size());
      if (pendingTrack_) {
        ImGui::TextWrapped("You have unsaved %s settings in Player Builder.",
                           mmathen::playerInstrumentInfo(pendingTrack_->instrument).label);
        ImGui::TextWrapped("Discard them and load the settings from Arrange?");
      } else if (ok) {
        const auto& p = lib_.players()[static_cast<std::size_t>(pendingLoad_)];
        ImGui::TextWrapped("Your %s changes are not saved.", mmathen::playerInstrumentInfo(p.instrument).label);
        ImGui::TextWrapped("Load \"%s\" and lose them?", p.name.c_str());
      }
      if (ImGui::Button("Discard and load")) {
        if (pendingTrack_) {
          const auto track = std::exchange(pendingTrack_, std::nullopt);
          if (!openTrack(track->instrument, track->values, true))
            setStatus("Could not open these track settings. Your edits have been kept.", true);
        } else if (ok) loadNow(pendingLoad_);
        pendingLoad_ = -1;
        ImGui::CloseCurrentPopup();
      }
      ui::sameLineIfFits(ui::buttonWidth("Cancel"));
      if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        trackEditCancelled_ = pendingTrack_.has_value();
        pendingTrack_.reset();
        pendingLoad_ = -1;
        ImGui::CloseCurrentPopup();
      }
      ImGui::EndPopup();
    } else if (!ImGui::IsPopupOpen("Unsaved player changes")) {
      // Another app modal can close this prompt. Treat that as a cancel,
      // without retaining a selection index or blocking future file opens.
      if (pendingTrack_) trackEditCancelled_ = true;
      pendingTrack_.reset();
      pendingLoad_ = -1;
    }
  }
  void drawOverwritePrompt() {
    if (askOverwrite_) {
      ImGui::OpenPopup("Replace saved player?");
      askOverwrite_ = false;
    }
    if (modal("Replace saved player?")) {
      ImGui::TextWrapped("You already have a %s player called \"%s\".", mmathen::playerInstrumentInfo(lib_.instrument()).label, pendingSaveName_.c_str());
      ImGui::TextWrapped("Replace it with these settings? The previous file is kept as a backup.");
      if (ImGui::Button("Replace")) {
        if (canEditLibrary()) save(pendingSaveName_);
        ImGui::CloseCurrentPopup();
      }
      ui::sameLineIfFits(ui::buttonWidth("Cancel"));
      if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
  }
  void drawImportPrompt() {
    if (askImport_) {
      ImGui::OpenPopup("Import players");
      askImport_ = false;
    }
    if (modal("Import players")) {
      ImGui::TextWrapped("%d player%s to import.", static_cast<int>(importing_.players.size()), importing_.players.size() == 1 ? "" : "s");
      if (importing_.warnings > 0) ImGui::TextWrapped("%d line%s in that file could not be used and are left out.", importing_.warnings, importing_.warnings == 1 ? "" : "s");
      ImGui::TextWrapped("%d of them %s the same instrument and name as one of yours.", importing_.clashes, importing_.clashes == 1 ? "has" : "have");
      auto finish = [&](PlayerLibrary::Clash c) {
        if (canEditLibrary()) report(lib_.importPlayers(importing_.players, c));
        savedSel_ = -1;
        importing_ = {};
        ImGui::CloseCurrentPopup();
      };
      if (ImGui::Button("Keep both")) finish(PlayerLibrary::Clash::KeepBoth);
      if (ImGui::IsItemHovered() || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible)) ImGui::SetTooltip("Imported ones get \" (2)\" added to the name.");
      ui::sameLineIfFits(ui::buttonWidth("Replace mine"));
      if (ImGui::Button("Replace mine")) finish(PlayerLibrary::Clash::Replace);
      ui::sameLineIfFits(ui::buttonWidth("Skip those"));
      if (ImGui::Button("Skip those")) finish(PlayerLibrary::Clash::Skip);
      ui::sameLineIfFits(ui::buttonWidth("Cancel"));
      if (ImGui::Button("Cancel")) {
        importing_ = {};
        ImGui::CloseCurrentPopup();
      }
      ImGui::EndPopup();
    }
  }
  bool canEditLibrary() {
    if (!allowWrite || (allowWrite(lib_.path()) && allowWrite(lib_.backupPath()))) return true;
    setStatus("The library or its backup is in use by another file. Choose separate paths.", true);
    return false;
  }
  void publish(const Export& out, bool replace) {
    if (allowWrite && !allowWrite(out.path)) {
      setStatus("That path is in use. Export to a different file.", true);
      return;
    }
    report(lib_.exportCopy(out.player, out.path, replace));
  }
  void drawExportPrompt() {
    if (!exporting_) return;
    if (!ImGui::IsPopupOpen("Replace exported player?")) ImGui::OpenPopup("Replace exported player?");
    if (modal("Replace exported player?")) {
      ImGui::TextWrapped("Replace the existing file with %s?", exporting_->player.name.c_str());
      ImGui::TextWrapped("%s", utf8(exporting_->path).c_str());
      if (ImGui::Button("Replace")) {
        publish(*exporting_, true);
        exporting_.reset();
        ImGui::CloseCurrentPopup();
      }
      ui::sameLineIfFits(ui::buttonWidth("Cancel"));
      if (ImGui::Button("Cancel")) {
        exporting_.reset();
        ImGui::CloseCurrentPopup();
      }
      ImGui::EndPopup();
    }
  }

  // SDL may complete a dialog on another thread after navigation or shutdown.
  // The callback owns only a reference to a request, never an app or panel.
  static void SDLCALL onChosen(void* user, const char* const* list, int) {
    std::unique_ptr<std::shared_ptr<Dialog>> holder(static_cast<std::shared_ptr<Dialog>*>(user));
    auto& pending = **holder;
    pending.error = !list;
    if (list && list[0]) {
      try {
        pending.chosen = list[0];
      } catch (const std::exception&) {
        pending.error = true;
      }
    }
    pending.done.store(true);
  }
  void takeDialogResults() {
    if (!dialog_ || !dialog_->done.load()) return;
    const auto done = std::move(dialog_);
    if (done->error) {
      setStatus("Could not open the file picker. Check your desktop dialog service.", true);
      return;
    }
    if (done->chosen.empty()) return;
    std::filesystem::path p(std::u8string(reinterpret_cast<const char8_t*>(done->chosen.data()), done->chosen.size()));
    if (done->player) {
      if (p.extension().empty()) p += std::string(".") + kPlayerExportExtension;
      if (lib_.reserved(p) || (allowWrite && !allowWrite(p))) {
        setStatus("That path is in use. Export to a different file.", true);
        return;
      }
      std::error_code ec;
      const auto st = std::filesystem::symlink_status(p, ec);
      if (st.type() == std::filesystem::file_type::not_found) publish({*done->player, p}, false);
      else if (std::filesystem::is_regular_file(st)) exporting_ = Export{*done->player, p};
      else setStatus("Choose a regular file for the export.", true);
    } else {
      importing_ = lib_.readImport(p);
      if (!importing_.ok) {
        setStatus(importing_.message, true);
      } else if (importing_.clashes == 0 && importing_.warnings == 0) {
        if (canEditLibrary()) report(lib_.importPlayers(importing_.players, PlayerLibrary::Clash::KeepBoth));
        importing_ = {};
        savedSel_ = -1;
      } else {
        askImport_ = true;
      }
    }
  }
  void startExport() {
    if (!hasSel() || dialogOpen()) return;
    static const SDL_DialogFileFilter filters[] = {{"MMathEn player", kPlayerExportExtension}};
    dialog_ = std::make_shared<Dialog>();
    dialog_->player = lib_.players()[static_cast<std::size_t>(savedSel_)];
    const auto name = exportFileName(*dialog_->player);
    const std::u8string utf8Name(reinterpret_cast<const char8_t*>(name.data()), name.size());
    dialog_->initialPath = utf8(lib_.folder() / utf8Name);
    SDL_ShowSaveFileDialog(onChosen, new std::shared_ptr<Dialog>(dialog_), window, filters, 1, dialog_->initialPath.c_str());
  }
  void startImport() {
    if (dialogOpen()) return;
    static const SDL_DialogFileFilter filters[] = {{"MMathEn player", kPlayerExportExtension}, {"Players file", "txt"}};
    dialog_ = std::make_shared<Dialog>();
    dialog_->initialPath = utf8(lib_.folder() / "");
    SDL_ShowOpenFileDialog(onChosen, new std::shared_ptr<Dialog>(dialog_), window, filters, 2, dialog_->initialPath.c_str(), false);
  }
  void openFolder() {
    std::error_code ec;
    std::filesystem::create_directories(lib_.folder(), ec);
    if (ec) {
      setStatus("Could not create " + utf8(lib_.folder()) + ": " + ec.message(), true);
      return;
    }
    const auto folder = std::filesystem::absolute(lib_.folder(), ec);
    if (ec || !SDL_OpenURL(fileUrl(folder).c_str()))
      setStatus("Could not open " + utf8(lib_.folder()) + ": " + SDL_GetError(), true);
  }
  // SDL and ImGui take UTF-8.
  static std::string utf8(const std::filesystem::path& p) { return mmathen::pathText(p); }

  void save(const std::string& name) {
    const auto saved = lib_.save(name);
    report(saved);
    savedSel_ = -1;
    if (saved.ok) selectSaved(lib_.instrument(), name);
  }
  void selectSaved(PlayerInstrument i, const std::string& name) {
    const auto& players = lib_.players();
    for (int k = 0; k < static_cast<int>(players.size()); ++k)
      if (players[static_cast<std::size_t>(k)].instrument == i && players[static_cast<std::size_t>(k)].name == name) savedSel_ = k;
  }
  void reloadList() {
    savedSel_ = -1;
    lib_.reload();
    if (lib_.state() == mmathen::PlayersFileState::Unreadable)
      setStatus("Can't read " + utf8(lib_.path()) + " (" + lib_.fileError() + "). Saving is off so nothing in it is lost.", true);
    else
      setStatus("Players file read again.", false);
  }
  void report(const Outcome& r) { setStatus(r.message, !r.ok); }
  void setStatus(std::string s, bool warn) {
    status_ = std::move(s);
    statusWarn_ = warn;
    playing_ = false;
  }

  // --- background render ------------------------------------------------------------
  void stopAudition() {
    if (job_) job_->cancel.store(true);
    ready_.reset();
    stopPlayback_ = true;
  }
  void settingsChanged() {
    if (!job_ && !ready_) return;
    stopAudition();
    setStatus("Settings changed. Press Play to hear this version.", false);
  }
  void start(bool compare) {
    if (job_) return;
    ready_.reset();
    renderFailed_ = false;
    stopPlayback_ = true;  // stop the last phrase while the next one renders
    auto j = std::make_unique<Job>();
    j->compare = compare;
    j->instrument = lib_.instrument();
    j->phrase = phrase_;
    j->customized = lib_.changedFromBuiltIn(j->instrument) != 0;
    if (j->customized) j->custom = mmathen::makePlayer(j->instrument, lib_.values());
    j->standard = mmathen::builtInPlayer(lib_.instrument());
    j->needStandard = standard_.find(CacheKey{lib_.instrument(), phrase_}) == standard_.end();
    j->label = std::string(mmathen::playerInstrumentInfo(j->instrument).label) + ", " +
               (compare ? "built-in player then yours" : (j->customized ? "your player" : "built-in player"));
    Job* raw = j.get();
    try {
      raw->thread = std::thread([raw] {
        try {
          // Reuse the cached reference for unchanged players and for gain.
          if (raw->needStandard)
            raw->standardOut = audition::renderAudition(raw->standard, raw->phrase, &raw->cancel, &raw->progress);
          if (raw->customized && !raw->cancel.load() && (!raw->needStandard || raw->standardOut.ok))
            raw->customOut = audition::renderAudition(raw->custom, raw->phrase, &raw->cancel, &raw->progress2);
        } catch (const std::exception&) {
          raw->renderError = true;
        }
        raw->done.store(true);
      });
    } catch (const std::system_error&) {
      renderFailed_ = true;
      setStatus("Could not start the preview. Try again.", true);
      return;
    }
    job_ = std::move(j);
    setStatus("Rendering the phrase...", false);
  }
  void stopWorker() {
    if (!job_) return;
    job_->cancel.store(true);
    if (job_->thread.joinable()) job_->thread.join();
    job_.reset();
  }
  void poll() {
    if (!job_ || !job_->done.load()) return;
    job_->thread.join();
    std::unique_ptr<Job> j = std::move(job_);
    const CacheKey key{j->instrument, j->phrase};
    if (j->cancel.load()) return;
    if (j->renderError) {
      renderFailed_ = true;
      setStatus("Could not render the phrase. Check available memory and try again.", true);
      return;
    }
    if (j->needStandard) {
      if (!j->standardOut.ok) {
        renderFailed_ = true;
        setStatus("The built-in player could not be played: " + j->standardOut.error, true);
        return;
      }
      standard_[key] = std::move(j->standardOut.mono);
    }
    if (j->customized && !j->customOut.ok) {
      renderFailed_ = true;
      setStatus("These settings could not be played (" + j->customOut.error + "). Try moving the last slider back.", true);
      return;
    }
    const std::vector<double>& base = standard_[key];
    const double basePeak = audition::peakOf(base);
    double gain = basePeak > 0.0 ? 0.5 / basePeak : 1.0;
    const auto& custom = j->customized ? j->customOut.mono : base;
    const double customPeak = j->customized ? audition::peakOf(custom) : basePeak;
    bool turnedDown = false;
    if (customPeak * gain > 0.98) {
      gain = 0.98 / customPeak;
      turnedDown = true;
    }
    if (!(customPeak > 0.0)) {
      renderFailed_ = true;
      setStatus("These settings make no sound. Try moving the last slider back.", true);
      return;
    }
    PlayRequest r;
    if (j->compare) {
      r.mono = base;
      r.mono.resize(r.mono.size() + static_cast<std::size_t>(0.6 * audition::kRate), 0.0);
      r.mono.insert(r.mono.end(), custom.begin(), custom.end());
    } else if (j->customized) {
      r.mono = std::move(j->customOut.mono);
    } else {
      r.mono = base;
    }
    for (double& x : r.mono) x *= gain;
    r.name = "Player builder: " + j->label;
    ready_ = std::move(r);
    setStatus(turnedDown ? "Playing. Your player is much louder, so the volume was turned down to avoid distortion."
                         : (j->compare ? "Playing: the built-in player, a short gap, then yours." : "Playing."),
              false);
    playing_ = true;
  }
};

}  // namespace app::builder

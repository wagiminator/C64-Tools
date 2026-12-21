#include "romui.h"
#include "app.h"
#include "ui.h"

namespace romui {

void Window::draw(const roms::Set& cur) {
  if (open && !ImGui::IsPopupOpen("ROMs")) ImGui::OpenPopup("ROMs");
  ImGui::SetNextWindowSize(ImVec2(ui::s(640), 0), ImGuiCond_Appearing);
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  if (!ImGui::BeginPopupModal("ROMs", &open, ImGuiWindowFlags_NoSavedSettings)) return;
  ui::rich("The C64 runs on the original Commodore ROMs when they are found, otherwise on the free <b>MEGA65 Open ROMs</b> that come with the program. "
           "The original ROMs are not included (copyright Commodore); they are part of VICE, for example.");
  ImGui::Dummy(ImVec2(0, ui::s(6)));
  struct K { const char* kind; const char* label; bool orig; const std::string* from; };
  K ks[4] = { { "kernal", "KERNAL", cur.original[0], &cur.kernalFrom }, { "basic", "BASIC", cur.original[1], &cur.basicFrom },
              { "chargen", "Character ROM", cur.original[2], &cur.chargenFrom }, { "dos1541", "1541 DOS", !cur.dos.empty(), &cur.dosFrom } };
  if (ImGui::BeginTable("##roms", 3, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingFixedFit)) {
    ImGui::TableSetupColumn("k", ImGuiTableColumnFlags_WidthFixed, ui::s(120));
    ImGui::TableSetupColumn("f", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("b", ImGuiTableColumnFlags_WidthFixed, ui::s(200));
    for (int i = 0; i < 4; i++) {
      if (i == 3 && !drive) continue;
      K& k = ks[i];
      ImGui::TableNextRow();
      ImGui::PushID(i);
      ImGui::TableSetColumnIndex(0);
      ImGui::AlignTextToFramePadding();
      ImGui::PushFont(app::fontBold, 0); ImGui::TextUnformatted(k.label); ImGui::PopFont();
      ImGui::TableSetColumnIndex(1);
      if (k.orig) ui::rich("<ok>Original</ok>  <soft>" + app::baseName(*k.from) + "</soft>");
      else ui::rich(i == 3 ? "<soft>not found: the drive works without its ROM (fast loading only)</soft>" : "<soft>Open ROMs</soft>");
      if (k.orig && ImGui::IsItemHovered()) ui::tooltip(k.from->c_str());
      ImGui::TableSetColumnIndex(2);
      std::string kind = k.kind;
      if (ui::button("Choose\xE2\x80\xA6")) {
        app::openFile({ { "ROM files", "bin;rom;*" } }, [this, kind](std::vector<std::string> f) {
          if (f.empty()) return;
          std::vector<uint8_t> d; std::string err;
          if (!app::readFile(f[0], d) || !roms::validate(kind, d, err)) { app::message("ROMs", err.empty() ? std::string("This file does not fit.") : err); return; }
          roms::setUserFile(kind, f[0]);
          if (onChange) onChange();
        }, false, "rom");
      }
      if (!roms::userFile(kind).empty()) {
        ImGui::SameLine();
        if (ui::button("Automatic")) { roms::setUserFile(kind, ""); if (onChange) onChange(); }
        if (ImGui::IsItemHovered()) ui::tooltip("Forget the chosen file and search again");
      }
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  ImGui::Dummy(ImVec2(0, ui::s(4)));
  std::string dirs = "Searched: ";
  auto d = roms::searchDirs();
  for (size_t i = 0; i < d.size() && i < 6; i++) dirs += (i ? ", " : "") + d[i];
  ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
  ImGui::TextDisabled("%s", dirs.c_str());
  ImGui::PopTextWrapPos();
  ImGui::Dummy(ImVec2(0, ui::s(6)));
  float bw = ui::s(100);
  ImGui::SetCursorPosX(ImGui::GetWindowWidth() - bw - ImGui::GetStyle().WindowPadding.x);
  if (ui::button("Close", true, bw) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { open = false; ImGui::CloseCurrentPopup(); }
  ImGui::EndPopup();
}

}  // namespace romui

// Search for the original Commodore ROM files (chosen by the user, in data/roms, in a VICE installation).
// Kept apart from the emulator so that tools which only need the character ROM can use it.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace roms {
// kind: "kernal" | "basic" | "chargen" | "dos1541"; user choice stored under "rom.<kind>"
bool locate(const std::string& kind, std::vector<uint8_t>& out, std::string& from);
bool validate(const std::string& kind, const std::vector<uint8_t>& data, std::string& err);
void setUserFile(const std::string& kind, const std::string& path);   // "" = automatic
std::string userFile(const std::string& kind);
std::vector<std::string> searchDirs();     // where the automatic search looks
}  // namespace roms

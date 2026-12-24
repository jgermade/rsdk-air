// The games rsdk-air knows about. The launcher reads this table instead of loading
// engine modules, so no engine is ever loaded into the launcher's process.
#pragma once

#include <span>
#include <string_view>
#include <vector>

namespace rsdkair {

enum class Validator {
    None,       // the required files only have to exist
    S3kLockOn,  // Sonic & Knuckles + Sonic 3 ROM (4 MB, serial MK-1563)
    MdSonic1,   // Mega Drive Sonic 1, revision 01 (512 KB), exactly
    MdSonic2,   // Mega Drive Sonic 2, revision 01 (1 MB), exactly
};

struct GameSpec {
    std::string_view id;      // also the folder name under games/ and saves/
    std::string_view title;
    std::string_view module;  // engine module, e.g. "rsdkv4" -> engines/rsdkv4.so
    std::span<const std::string_view> required;  // relative to games/<id>/
    Validator validator;
    int year;                 // original release, shown under the cover in the picker
    std::string_view cover;   // art/covers/<cover>.jpg
    std::string_view drop_name;        // the name of its first required file in <root>/roms/
    std::string_view version = {};     // name in the picker's version choice; empty: no choice
    std::string_view version_of = {};  // id of the game whose cover offers this one; empty: its own cover
};

// All known games, in the order the picker shows them.
std::span<const GameSpec> catalog();

// The games that have a cover of their own, in order, each with the indices in catalog() of
// all its versions: itself first, then the ones that name it in version_of.
std::vector<std::vector<int>> catalog_versions();

// nullptr if the id is unknown.
const GameSpec *find_game(std::string_view id);

} // namespace rsdkair

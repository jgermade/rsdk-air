#include <rsdkair/catalog.hpp>

#include <array>

namespace rsdkair {

namespace {

constexpr std::array<std::string_view, 1> kDataRsdk = {"Data.rsdk"};
constexpr std::array<std::string_view, 1> kS3kRom = {"Sonic_Knuckles_wSonic3.bin"};
constexpr std::array<std::string_view, 1> kMdSonic1Rom = {"sonic1.bin"};
constexpr std::array<std::string_view, 1> kMdSonic2Rom = {"sonic2.bin"};

constexpr std::array<GameSpec, 7> kGames = {{
    {"sonic1", "Sonic the Hedgehog", "rsdkv4", kDataRsdk, Validator::None, 1991, "sonic1", "Sonic1.rsdk", "RSDK"},
    {"sonic2", "Sonic the Hedgehog 2", "rsdkv4", kDataRsdk, Validator::None, 1992, "sonic2", "Sonic2.rsdk", "RSDK"},
    {"soniccd", "Sonic CD", "rsdkv3", kDataRsdk, Validator::None, 1993, "soniccd", "SonicCD.rsdk"},
    {"s3air", "Sonic 3 A.I.R.", "sonic3air", kS3kRom, Validator::S3kLockOn, 1994, "s3air", "Sonic3K.md"},
    {"mania", "Sonic Mania", "rsdkv5", kDataRsdk, Validator::None, 2017, "mania", "SonicMania.rsdk"},
    // The same games' original Mega Drive versions, chosen on the covers of the ones above.
    {"sonic1md", "Sonic 1 (Mega Drive)", "nativemd_sonic1", kMdSonic1Rom, Validator::MdSonic1, 1991, "sonic1", "Sonic1.md",
     "nativeMD", "sonic1"},
    {"sonic2md", "Sonic 2 (Mega Drive)", "nativemd_sonic2", kMdSonic2Rom, Validator::MdSonic2, 1992, "sonic2", "Sonic2.md",
     "nativeMD", "sonic2"},
}};

} // namespace

std::span<const GameSpec> catalog() { return kGames; }

std::vector<std::vector<int>> catalog_versions()
{
    std::vector<std::vector<int>> covers;
    for (std::size_t i = 0; i < kGames.size(); ++i) {
        if (!kGames[i].version_of.empty())
            continue;
        std::vector<int> &versions = covers.emplace_back(1, static_cast<int>(i));
        for (std::size_t k = 0; k < kGames.size(); ++k) {
            if (kGames[k].version_of == kGames[i].id)
                versions.push_back(static_cast<int>(k));
        }
    }
    return covers;
}

const GameSpec *find_game(std::string_view id)
{
    for (const GameSpec &game : kGames) {
        if (game.id == id)
            return &game;
    }
    return nullptr;
}

} // namespace rsdkair

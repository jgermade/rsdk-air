#include <rsdkair/detect.hpp>

#include <rsdkair/engines.hpp>
#include <rsdkair/paths.hpp>
#include <rsdkair/rom.hpp>

#include <algorithm>
#include <system_error>

namespace rsdkair {

namespace fs = std::filesystem;

fs::path game_data_dir(const fs::path &root, const GameSpec &game)
{
    return root / "games" / path_from_utf8(std::string(game.id));
}

fs::path drop_dir(const fs::path &root) { return root / "roms"; }

namespace {

// A file name as find_dropped() compares it.
std::string drop_key(const std::string &name)
{
    std::string key;
    for (const char c : name) {
        if (c == ' ' || c == '-' || c == '_')
            continue;
        key += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    }
    for (const std::string_view rom : {".bin", ".gen"}) {
        if (key.ends_with(rom))
            key.replace(key.size() - rom.size(), rom.size(), ".md");
    }
    return key;
}

// Whether a file is the one the game needs.
Check check_data(const GameSpec &game, const fs::path &file)
{
    switch (game.validator) {
    case Validator::S3kLockOn: return check_s3k_rom_file(file);
    case Validator::MdSonic1: return check_md_rom_file(file, kMdSonic1);
    case Validator::MdSonic2: return check_md_rom_file(file, kMdSonic2);
    case Validator::None: break;
    }
    return {true, {}};
}

} // namespace

fs::path find_dropped(const fs::path &root, std::string_view name)
{
    const std::string wanted = drop_key(std::string(name));
    std::vector<fs::path> found;
    std::error_code ec;
    for (fs::directory_iterator it(drop_dir(root), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code file_ec;
        if (it->is_regular_file(file_ec) && drop_key(path_to_utf8(it->path().filename())) == wanted)
            found.push_back(it->path());
    }
    // Folders have no order of their own: with several, always the same one.
    return found.empty() ? fs::path() : *std::min_element(found.begin(), found.end());
}

fs::path find_definitive(const fs::path &root)
{
    for (const std::string_view name : {"SonicDefinitive.md", "Sonic1Definitive.md"}) {
        if (const fs::path path = find_dropped(root, name); !path.empty())
            return path;
    }
    return {};
}

fs::path game_save_dir(const fs::path &root, const GameSpec &game)
{
    return root / "saves" / path_from_utf8(std::string(game.id));
}

std::string probe_engine(std::string_view module)
{
    if (std::find(kBuiltEngines.begin(), kBuiltEngines.end(), module) == kBuiltEngines.end())
        return "this build of rsdk-air does not include the " + std::string(module) + " engine";
#if !defined(__ANDROID__)
    // On Android the module is a library inside the APK, found by name only.
    const fs::path path = module_path(module);
    std::error_code ec;
    if (!fs::is_regular_file(path, ec))
        return "missing engine module " + path_to_utf8(path);
#endif
    return {};
}

GameStatus detect_game(const fs::path &root, const GameSpec &game, const EngineProbe &probe)
{
    GameStatus status;
    status.spec = &game;
    status.data_dir = game_data_dir(root, game);
    status.save_dir = game_save_dir(root, game);
    status.drop_dir = drop_dir(root);

    status.reason = probe(game.module);
    if (!status.reason.empty())
        return status;
    status.engine_found = true;

    // roms/ first; if its file is missing or not valid, the game's own folder.
    const fs::path dropped = find_dropped(root, game.drop_name);
    if (!dropped.empty()) {
        const Check check = check_data(game, dropped);
        if (check.ok) {
            status.data_file = dropped;
            status.available = true;
            return status;
        }
        status.reason = path_to_utf8(dropped.filename()) + ": " + check.reason;
    }

    for (std::string_view file : game.required) {
        std::error_code ec;
        const fs::path path = status.data_dir / path_from_utf8(std::string(file));
        if (!fs::is_regular_file(path, ec)) {
            if (status.reason.empty())
                status.reason = "missing " + path_to_utf8(path);
            return status;
        }
    }
    status.data_file = status.data_dir / path_from_utf8(std::string(game.required.front()));
    const Check check = check_data(game, status.data_file);
    if (!check.ok) {
        status.reason = check.reason;
        return status;
    }

    status.reason.clear();
    status.available = true;
    return status;
}

std::vector<GameStatus> detect_games(const fs::path &root, const EngineProbe &probe)
{
    std::vector<GameStatus> result;
    for (const GameSpec &game : catalog())
        result.push_back(detect_game(root, game, probe));
    return result;
}

} // namespace rsdkair

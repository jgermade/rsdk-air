// rsdk-air entry point.
//
// Two roles, chosen by the command line (src/core/include/rsdkair/cli.hpp):
// - launcher: finds the game data and shows the picker. It never loads an engine module;
//   it starts a game process instead (a child process on desktop, GameActivity in the
//   ":game" process on Android).
// - game process (--game <id>): loads that game's engine module and runs it.
//
// The picker is a mosaic of game covers (picker.cpp, Dear ImGui). If no window can be
// opened it falls back to a plain SDL message box with one button per game.

#include "game_menu.hpp"
#include "picker.hpp"

#include <rsdkair/catalog.hpp>
#include <rsdkair/cli.hpp>
#include <rsdkair/detect.hpp>
#include <rsdkair/engine.h>
#include <rsdkair/ini.hpp>
#include <rsdkair/paths.hpp>
#include <rsdkair/process.hpp>
#include <rsdkair/run_engine.hpp>
#include <rsdkair/s3air.hpp>
#include <rsdkair/version.hpp>

#include <SDL.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>
#include <initializer_list>
#include <iterator>
#include <string_view>
#include <string>
#include <vector>

#if defined(__ANDROID__)
#include <jni.h>
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace fs = std::filesystem;
using namespace rsdkair;

namespace {

constexpr const char *kAppName = "rsdk-air";

fs::path default_data_root()
{
    char *pref = SDL_GetPrefPath("", kAppName);
    if (!pref)
        return fs::current_path();
    fs::path root = path_from_utf8(pref);
    SDL_free(pref);
    return root;
}

#if defined(__ANDROID__)
// Sonic 3 A.I.R. on Android is played in its official app (sonic3air.org), which takes
// the ROM the way it takes one from a file manager. See LauncherActivity.java.
constexpr const char *kS3airPackage = "org.eukaryot.sonic3air";

// Calls a LauncherActivity method (boolean result) with string arguments.
bool call_activity(const char *method, const char *signature, std::initializer_list<std::string> args)
{
    auto *env = static_cast<JNIEnv *>(SDL_AndroidGetJNIEnv());
    auto activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (!env || !activity)
        return false;
    jclass cls = env->GetObjectClass(activity);
    jmethodID id = env->GetMethodID(cls, method, signature);
    bool result = false;
    if (id) {
        std::vector<jstring> jargs;
        for (const std::string &arg : args)
            jargs.push_back(env->NewStringUTF(arg.c_str()));
        if (jargs.size() == 1)
            result = env->CallBooleanMethod(activity, id, jargs[0]);
        else if (jargs.size() == 2)
            result = env->CallBooleanMethod(activity, id, jargs[0], jargs[1]);
        for (jstring j : jargs)
            env->DeleteLocalRef(j);
    }
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        result = false;
    }
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
    return result;
}
#endif

// Whether this build can run a game's engine. Sonic 3 A.I.R. is not an engine module: on
// Android it counts as available when its official app is installed, on desktop when
// rsdk-air has installed its official build (src/core/s3air.cpp). Everything else is a
// module of this build.
EngineProbe platform_probe(const fs::path &root)
{
    return [root](std::string_view module) -> std::string {
        if (module == "sonic3air") {
#if defined(__ANDROID__)
            (void)root;
            if (call_activity("isAppInstalled", "(Ljava/lang/String;)Z", {kS3airPackage}))
                return {};
            return "the Sonic 3 A.I.R. app is not installed";
#else
            if (!s3air_package())
                return "there is no official Sonic 3 A.I.R. build for this system";
            if (s3air_installed(root))
                return {};
            return "Sonic 3 A.I.R. is not installed (the picker can install it)";
#endif
        }
        return probe_engine(module);
    };
}

void show_error(const std::string &title, const std::string &message)
{
    std::fprintf(stderr, "%s: %s\n", title.c_str(), message.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title.c_str(), message.c_str(), nullptr);
}

int list_games(const fs::path &root)
{
    std::printf("Data folder: %s\n", path_to_utf8(root).c_str());
#if !defined(__ANDROID__)
    std::printf("Your game files: %s (", path_to_utf8(drop_dir(root)).c_str());
    for (const GameSpec &game : catalog())
        std::printf("%s%s", &game == &catalog().front() ? "" : ", ", std::string(game.drop_name).c_str());
    std::printf(")\n");
#endif
    std::printf("\n");
    for (const GameStatus &status : detect_games(root, platform_probe(root))) {
        std::printf("%-8s %-22s %s\n", std::string(status.spec->id).c_str(), std::string(status.spec->title).c_str(),
                    status.available ? "available" : ("not available: " + status.reason).c_str());
    }
    return kExitOk;
}

#if !defined(__ANDROID__)
// The package of a game that is played by its own official build, or nullptr with an error shown.
const S3airPackage *find_package(const std::string &id)
{
    const GameSpec *game = find_game(id);
    if (!game || game->module != "sonic3air") {
        std::fprintf(stderr, "%s has no package to install\n", id.c_str());
        return nullptr;
    }
    const S3airPackage *package = s3air_package();
    if (!package)
        std::fprintf(stderr, "there is no official Sonic 3 A.I.R. build for this system\n");
    return package;
}

// For other programs that show rsdk-air's games: one "name value" line for each thing.
int print_package(const Options &options, const fs::path &root)
{
    const S3airPackage *package = find_package(options.game);
    if (!package)
        return kExitGameUnavailable;
    std::error_code ec;
    const fs::path base = fs::absolute(root, ec);
    std::printf("version %s\nsize %llu\nurl %s\nfolder %s\nprogram %s\n", std::string(package->version).c_str(),
                static_cast<unsigned long long>(package->size), std::string(package->url).c_str(),
                path_to_utf8(s3air_install_dir(base).parent_path()).c_str(),
                path_to_utf8(s3air_executable(base)).c_str());
    return kExitOk;
}

// The same as the picker's install_game(), without a window: each line of the output is a
// stage, and the download's has its bytes ("downloading 1234 19877172").
int install_package(const Options &options, const fs::path &root)
{
    const S3airPackage *package = find_package(options.game);
    if (!package)
        return kExitGameUnavailable;
    S3airInstallState state;
    std::string error;
    std::atomic<bool> finished{false};
    bool ok = false;
    std::thread worker([&] {
        ok = s3air_install(root, state, error);
        finished = true;
    });
    std::string last;
    while (!finished) {
        std::string line;
        switch (state.stage.load()) {
        case S3airInstallState::Downloading:
            line = "downloading " + std::to_string(s3air_downloaded(state)) + " " + std::to_string(package->size);
            break;
        case S3airInstallState::Verifying: line = "verifying"; break;
        case S3airInstallState::Extracting: line = "unpacking"; break;
        default: break;
        }
        if (!line.empty() && line != last) {
            std::printf("%s\n", line.c_str());
            std::fflush(stdout);
            last = line;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    worker.join();
    if (!ok) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return kExitInstallFailed;
    }
    std::printf("done\n");
    return kExitOk;
}
#endif

int run_game(const Options &options, const fs::path &root)
{
    const GameSpec *game = find_game(options.game);
    if (!game) {
        show_error(kAppName, "Unknown game: " + options.game);
        return kExitGameUnavailable;
    }
    const GameStatus status = detect_game(root, *game, platform_probe(root));
    if (!status.available) {
        show_error(std::string(game->title), status.reason);
        return status.engine_found ? kExitGameUnavailable : kExitModuleMissing;
    }

#if !defined(__ANDROID__)
    if (game->module == "sonic3air") {
        // The official build, as a separate program, from its own folder.
        std::string error;
        if (!s3air_prepare_launch(root, error)) {
            show_error(std::string(game->title), error);
            return kExitGameUnavailable;
        }
        const fs::path exe = s3air_executable(root);
        const int code = run_child(exe, {}, error, exe.parent_path());
        if (code < 0) {
            show_error(std::string(game->title), error);
            return kExitModuleMissing;
        }
        return code;
    }
#endif

    // The in-game menu (start screen and pause menu), drawn over the engine's window.
    GameMenu menu(std::string(game->id), std::string(game->title), status.save_dir / "rsdk-air.ini");

    EngineRun run;
    run.module = module_path(game->module);
    run.game_id = std::string(game->id);
    run.data_dir = status.data_dir;
    run.data_file = status.data_file;
    run.save_dir = status.save_dir;
    run.extra_args = options.extra_args;
    if (game->module.starts_with("nativemd")) {
        // Its sprites become an option of the game; the player's own arguments come after.
        if (const fs::path hack = find_definitive(root); !hack.empty())
            run.extra_args.insert(run.extra_args.begin(), {"--mod", "sonic-sprites-file=" + path_to_utf8(hack)});
    }
    run.host = menu.host();

    std::string error;
    const int code = run_engine(run, error);
    if (!error.empty())
        show_error(std::string(game->title), error);
    return code;
}

#if defined(__ANDROID__)
// Asks LauncherActivity (android/) to start GameActivity in the ":game" process.
// Waits until the player comes back from a game (another activity or app).
bool wait_for_return(std::string &error)
{
    SDL_Event event;
    while (SDL_WaitEvent(&event)) {
        if (event.type == SDL_APP_DIDENTERFOREGROUND)
            return true;
        if (event.type == SDL_QUIT) {
            error.clear();
            return false;
        }
    }
    return true;
}

bool start_game_process(const GameSpec &game, const fs::path &root, const std::vector<std::string> &args,
                        std::string &error)
{
    if (game.module == "sonic3air") {
        const fs::path rom = game_data_dir(root, game) / path_from_utf8(std::string(game.required.front()));
        if (!call_activity("startExternalGame", "(Ljava/lang/String;Ljava/lang/String;)Z",
                           {kS3airPackage, path_to_utf8(rom)})) {
            error = "the Sonic 3 A.I.R. app could not open the ROM";
            return false;
        }
        return wait_for_return(error);
    }

    auto *env = static_cast<JNIEnv *>(SDL_AndroidGetJNIEnv());
    auto activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (!env || !activity) {
        error = "no Android activity";
        return false;
    }
    jclass cls = env->GetObjectClass(activity);
    jmethodID start = env->GetMethodID(cls, "startGame", "(Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;)V");
    if (start) {
        jstring id = env->NewStringUTF(std::string(game.id).c_str());
        jstring data_root = env->NewStringUTF(path_to_utf8(root).c_str());
        jclass string_cls = env->FindClass("java/lang/String");
        jobjectArray jargs = env->NewObjectArray(static_cast<jsize>(args.size()), string_cls, nullptr);
        for (std::size_t i = 0; i < args.size(); ++i) {
            jstring a = env->NewStringUTF(args[i].c_str());
            env->SetObjectArrayElement(jargs, static_cast<jsize>(i), a);
            env->DeleteLocalRef(a);
        }
        env->CallVoidMethod(activity, start, id, data_root, jargs);
        env->DeleteLocalRef(jargs);
        env->DeleteLocalRef(string_cls);
        env->DeleteLocalRef(id);
        env->DeleteLocalRef(data_root);
    }
    const bool failed = !start || env->ExceptionCheck();
    if (env->ExceptionCheck())
        env->ExceptionClear();
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
    if (failed) {
        error = "LauncherActivity.startGame failed";
        return false;
    }

    return wait_for_return(error);
}
#else
bool start_game_process(const GameSpec &game, const fs::path &root, const std::vector<std::string> &args,
                        std::string &error)
{
    const fs::path exe = self_executable();
    if (exe.empty()) {
        error = "cannot find the rsdk-air executable";
        return false;
    }
    std::vector<std::string> child_args = {"--game", std::string(game.id), "--data-root", path_to_utf8(root)};
    if (!args.empty()) {
        child_args.emplace_back("--");  // the rest goes to the engine module
        child_args.insert(child_args.end(), args.begin(), args.end());
    }
    const int code = run_child(exe, child_args, error);
    if (code < 0)
        return false;
    if (code != kExitOk) {
        // The game process already showed its own error, if it had one.
        std::fprintf(stderr, "%s: %s\n", std::string(game.title).c_str(), describe_exit_code(code).c_str());
    }
    return true;
}
#endif

// Fallback picker for when the cover mosaic cannot open a window.
int run_message_box_picker(const fs::path &root)
{
    for (;;) {
        const std::vector<GameStatus> games = detect_games(root, platform_probe(root));
        std::vector<const GameStatus *> available;
        for (const GameStatus &status : games) {
            if (status.available)
                available.push_back(&status);
        }

        std::vector<SDL_MessageBoxButtonData> buttons;
        std::vector<std::string> labels;
        labels.reserve(available.size());
        for (std::size_t i = 0; i < available.size(); ++i) {
            labels.emplace_back(available[i]->spec->title);
            buttons.push_back({0, static_cast<int>(i), labels.back().c_str()});
        }
        const int retry = -2;
        const int quit = -1;
        if (available.empty())
            buttons.push_back({SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, retry, "Look again"});
        buttons.push_back({SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, quit, "Quit"});

        std::string message;
        if (available.empty()) {
            message = "No games found. Put your own game files in " + path_to_utf8(drop_dir(root)) + ":\n\n";
            for (const GameStatus &status : games) {
                if (!status.engine_found)
                    continue;  // this build cannot run it anyway
                message += "  " + std::string(status.spec->title) + ": " + std::string(status.spec->drop_name) + "\n";
            }
        } else {
            message = "Which game do you want to play?";
        }

        const std::string title = std::string(kAppName) + " " + kVersion;
        SDL_MessageBoxData box{};
        box.flags = SDL_MESSAGEBOX_INFORMATION;
        box.title = title.c_str();
        box.message = message.c_str();
        box.numbuttons = static_cast<int>(buttons.size());
        box.buttons = buttons.data();

        int choice = quit;
        if (SDL_ShowMessageBox(&box, &choice) != 0) {
            std::fprintf(stderr, "cannot show the picker: %s\n", SDL_GetError());
            break;
        }
        if (choice == quit)
            break;
        if (choice == retry)
            continue;

        std::string error;
        const GameSpec &game = *available[static_cast<std::size_t>(choice)]->spec;
        if (!start_game_process(game, root, {}, error)) {
            if (error.empty())
                break;  // the app is quitting
            show_error(std::string(game.title), error);
        }
    }
    return kExitOk;
}

// Installs Sonic 3 A.I.R.'s official build (desktop), with a progress dialog.
void install_game(Picker &picker, const GameSpec &game, const fs::path &root)
{
#if defined(__ANDROID__)
    (void)picker;
    (void)game;
    (void)root;
#else
    S3airInstallState state;
    std::string error;
    std::atomic<bool> finished{false};
    bool ok = false;
    std::thread worker([&] {
        ok = s3air_install(root, state, error);
        finished = true;
    });
    const S3airPackage &package = *s3air_package();
    auto megabytes = [](std::uint64_t bytes) {
        char text[32];
        std::snprintf(text, sizeof(text), "%.1f", static_cast<double>(bytes) / 1e6);
        return std::string(text);
    };
    picker.busy(
        "Installing " + std::string(game.title),
        [&]() -> std::string {
            switch (state.stage.load()) {
            case S3airInstallState::Downloading:
                return "Downloading the official version " + std::string(package.version) + " from GitHub: " +
                       megabytes(s3air_downloaded(state)) + " of " + megabytes(package.size) + " MB";
            case S3airInstallState::Verifying: return "Checking the download (SHA-256)";
            case S3airInstallState::Extracting: return "Unpacking";
            case S3airInstallState::Finishing:
            case S3airInstallState::Done: return "Finishing";
            default: return "Starting";
            }
        },
        [&]() -> float {
            if (state.stage == S3airInstallState::Downloading)
                return static_cast<float>(s3air_downloaded(state)) / static_cast<float>(package.size);
            return -1.0f;
        },
        [&] { return finished.load(); });
    worker.join();
    if (!ok)
        show_error(std::string(game.title), "Could not install Sonic 3 A.I.R.: " + error);
#endif
}

#if defined(__ANDROID__)
// State of an import in LauncherActivity: {state, bytes copied, total bytes (-1 unknown)}.
// States match LauncherActivity.IMPORT_*.
enum ImportState { kImportIdle = 0, kImportRunning = 1, kImportDone = 2, kImportCancelled = 3, kImportFailed = 4 };

struct ImportStatus {
    long long state = kImportFailed, done = 0, total = -1;
    std::string error;
};

ImportStatus import_status()
{
    ImportStatus status;
    auto *env = static_cast<JNIEnv *>(SDL_AndroidGetJNIEnv());
    auto activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (!env || !activity) {
        status.error = "no Android activity";
        return status;
    }
    jclass cls = env->GetObjectClass(activity);
    if (jmethodID id = env->GetMethodID(cls, "getImportStatus", "()[J")) {
        auto arr = static_cast<jlongArray>(env->CallObjectMethod(activity, id));
        if (arr && !env->ExceptionCheck() && env->GetArrayLength(arr) == 3) {
            jlong v[3] = {};
            env->GetLongArrayRegion(arr, 0, 3, v);
            status.state = v[0];
            status.done = v[1];
            status.total = v[2];
        }
        if (arr)
            env->DeleteLocalRef(arr);
    }
    if (jmethodID id = env->GetMethodID(cls, "getImportError", "()Ljava/lang/String;")) {
        auto str = static_cast<jstring>(env->CallObjectMethod(activity, id));
        if (str && !env->ExceptionCheck()) {
            const char *chars = env->GetStringUTFChars(str, nullptr);
            status.error = chars ? chars : "";
            if (chars)
                env->ReleaseStringUTFChars(str, chars);
        }
        if (str)
            env->DeleteLocalRef(str);
    }
    if (env->ExceptionCheck())
        env->ExceptionClear();
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(activity);
    return status;
}
#endif

// Android: lets the player pick their own data file with the system file picker and copies
// it into the game's data folder (private to the app, so there is no other way in).
void import_game_data(Picker &picker, const GameSpec &game, const fs::path &root)
{
#if defined(__ANDROID__)
    const std::string file(game.required.front());
    const fs::path dest = game_data_dir(root, game) / path_from_utf8(file);
    if (!call_activity("importFile", "(Ljava/lang/String;)Z", {path_to_utf8(dest)})) {
        show_error(std::string(game.title), "Cannot open the file picker.");
        return;
    }
    // The file picker is another activity: SDL blocks in its event loop while it is open,
    // and LauncherActivity copies the chosen file on its own thread.
    ImportStatus status = import_status();
    picker.busy(
        "Importing " + file,
        [&]() -> std::string {
            if (status.done <= 0)
                return "Choose your " + file + " for " + std::string(game.title) + ".";
            char text[64];
            std::snprintf(text, sizeof(text), "Copying: %.1f MB", static_cast<double>(status.done) / 1e6);
            return text;
        },
        [&]() -> float {
            return status.total > 0 ? static_cast<float>(status.done) / static_cast<float>(status.total) : -1.0f;
        },
        [&] {
            status = import_status();
            return status.state != kImportRunning;
        });
    picker.resume();  // input from the file picker must not reach the picker
    if (status.state == kImportFailed)
        show_error(std::string(game.title), "Could not import the file: " + status.error);
#else
    (void)picker;
    (void)game;
    (void)root;
#endif
}

int run_picker(const fs::path &root)
{
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    struct SdlQuit {
        ~SdlQuit() { SDL_Quit(); }
    } sdl_quit;  // declared before the picker, so it runs after the picker is destroyed

#if !defined(__ANDROID__)
    // The folder the picker asks to put the game files in: there to be found.
    std::error_code ec;
    fs::create_directories(drop_dir(root), ec);
#endif

    Picker picker;
    std::string error;
    if (!picker.open(error)) {
        std::fprintf(stderr, "%s; using the simple picker\n", error.c_str());
        return run_message_box_picker(root);
    }

    // The last version played of each cover that has several ([Versions] sonic1=sonic1md).
    const fs::path settings = root / "rsdk-air.ini";
    {
        std::ifstream in(settings, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        for (const GameSpec &game : catalog()) {
            if (!game.version.empty() && game.version_of.empty())
                picker.prefer(ini_get(text, "Versions", game.id));
        }
    }

    for (;;) {
        const std::vector<GameStatus> games = detect_games(root, platform_probe(root));  // again after each game
        const int choice = picker.choose(games);
        if (choice <= Picker::kImportBase) {
            import_game_data(picker, *games[static_cast<std::size_t>(Picker::kImportBase - choice)].spec, root);
            continue;
        }
        if (choice <= Picker::kInstallBase) {
            install_game(picker, *games[static_cast<std::size_t>(Picker::kInstallBase - choice)].spec, root);
            continue;
        }
        if (choice < 0)
            break;
        const GameSpec &game = *games[static_cast<std::size_t>(choice)].spec;
        if (!game.version.empty())  // not being able to write it only forgets the choice
            ini_set_file(settings, "Versions", game.version_of.empty() ? game.id : game.version_of, game.id);
        std::vector<std::string> args;
#if !defined(__ANDROID__)
        if (game.module.starts_with("nativemd"))
            args = {"--window", picker.window_placement()};
#endif
        picker.suspend();
        const bool started = start_game_process(game, root, args, error);
        picker.resume();
        if (!started) {
            if (error.empty())
                break;  // the app is quitting
            show_error(std::string(game.title), error);
        }
    }
    return kExitOk;
}

} // namespace

#if defined(_WIN32)
// rsdk-air is a GUI program on Windows (no console window of its own). Started from a
// terminal, its output goes to that terminal; started from Explorer, there is none.
// Output already redirected to a file or pipe (a valid descriptor) is left alone.
static void attach_parent_console()
{
    if (!AttachConsole(ATTACH_PARENT_PROCESS))
        return;
    FILE *f = nullptr;
    if (_fileno(stdout) < 0)
        freopen_s(&f, "CONOUT$", "w", stdout);
    if (_fileno(stderr) < 0)
        freopen_s(&f, "CONOUT$", "w", stderr);
}
#endif

int main(int argc, char **argv)
{
#if defined(_WIN32)
    attach_parent_console();
#endif
    const Options options = parse_args(argc, argv);
    if (!options.error.empty()) {
        std::fprintf(stderr, "%s\n\n%s", options.error.c_str(), usage().c_str());
        return kExitUsage;
    }

    switch (options.mode) {
    case Options::Mode::Help: std::printf("%s", usage().c_str()); return kExitOk;
    case Options::Mode::Version:
        std::printf("%s %s (engine ABI %d, Plus %s)\n", kAppName, kVersion, RSDKAIR_ABI_VERSION,
                    kPlusEnabled ? "on" : "off");
        return kExitOk;
    default: break;
    }

    const fs::path root = options.data_root ? *options.data_root : default_data_root();
    switch (options.mode) {
    case Options::Mode::List: return list_games(root);
    case Options::Mode::Game: return run_game(options, root);
#if !defined(__ANDROID__)
    case Options::Mode::Package: return print_package(options, root);
    case Options::Mode::Install: return install_package(options, root);
#endif
    default: return run_picker(root);
    }
}

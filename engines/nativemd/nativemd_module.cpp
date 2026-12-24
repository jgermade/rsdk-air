// nativemd engine modules: the rsdk-air ABI (include/rsdkair/engine.h) around nativemd, a
// native implementation of the Mega Drive, and one of nativemd-hedge's games as C (Sonic 1
// or Sonic 2, chosen by the file game_*.c linked in; see nativemd_game.h).
//
// This file is nativemd's host (nmd_host): window, picture, sound, input and pace, with the
// launcher's in-game menu over the game. The player's ROM is read from the data folder;
// options and the saved state live in the save folder.
//
// Extra arguments:
//   --region jp|us|eu   the console (eu: 50 Hz)
//   --mod NAME[=VALUE]  a game option (nativemd-hedge's README, "Mods"); not saved
//   --width N           a widescreen picture's width; not saved
//   --window X,Y,W,H[,max|,full]  opens where the launcher's window is, as it is
//   --windowed          a window, whatever the settings say
//   --frames N          stops after N frames (checks)
//
// SPDX-License-Identifier: MIT (this file); it links nativemd (MIT) and nativemd-hedge
// (non-commercial decompilation license).

#include "menu_glue.hpp"
#include "nativemd_game.h"

#include <rsdkair/engine.h>
#include <rsdkair/ini.hpp>
#include <rsdkair/paths.hpp>

#include <SDL.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

#ifdef _WIN32
// The fopen of nativemd-hedge's C (windows_compat.h): paths are UTF-8.
extern "C" FILE *rsdkair_nmd_fopen(const char *path, const char *mode)
{
    const std::wstring wide_mode(mode, mode + std::strlen(mode));
    return _wfopen(rsdkair::path_from_utf8(path).c_str(), wide_mode.c_str());
}
#endif

namespace {

const RsdkairNmdGame &g_game = rsdkair_nmd_game;

constexpr int kAudioRate = 48000;
constexpr double kAudioDepth = 0.05;    // seconds of sound queued, aimed at
constexpr double kAudioStretch = 0.005; // most a frame's sound is stretched to keep that depth
constexpr int kStickDead = 12000;

fs::path g_ini;         // <save>/rsdk-air.ini
fs::path g_state_file;  // <save>/state.nmsv
std::string g_ini_text; // as it was at the start

SDL_Window *g_window = nullptr;
SDL_Renderer *g_renderer = nullptr;
SDL_Texture *g_texture = nullptr;
int g_texture_w = 0, g_texture_h = 0;
SDL_AudioDeviceID g_audio = 0;
std::vector<std::int16_t> g_samples;

rsdkair_menu::Glue g_menu;
unsigned g_touch_pad = 0;   // on-screen controls held (RSDKAIR_PAD_*)
int g_start_frames = 0;     // a tap on the screen gives the game Start this many frames
bool g_running = true;
bool g_restart = false;     // back to the console's reset, between frames
bool g_load = false;        // the saved state, asked for on the start screen
bool g_wait_release[2] = {false, false};  // after the menu: buttons count once let go
std::array<SDL_GameController *, 2> g_pads{};

int g_volume = 100;
int g_region = 1;           // index into kRegions; a change applies at the next start
bool g_fullscreen = false;
bool g_maximized = false;
SDL_Rect g_place = {SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 720};  // as the launcher's
double g_frame_s = 1.0 / 59.922;
Uint64 g_next = 0;          // when the next frame is due (performance counter); 0: now
std::uint64_t g_frames_total = 0;

const char *const kOnOff[] = {"Off", "On", nullptr};
const char *const kRegionKeys[] = {"jp", "us", "eu"};
const char *const kRegions[] = {"Japan (60 Hz)", "USA (60 Hz)", "Europe (50 Hz)", nullptr};
const char *const kSmoothing[] = {"Off",    "Soft edges", "Smooth 2x", "Smooth 3x",        "Smooth 4x",
                                  "xBR 2x", "xBR 3x",     "xBR 4x",    "Soft edges (xBR)", nullptr};
constexpr int kSmoothingCount = 9;

std::string ini(const char *key) { return rsdkair::ini_get(g_ini_text, "nativemd", key); }
void save_ini(const char *key, const std::string &value) { rsdkair::ini_set_file(g_ini, "nativemd", key, value); }

int ini_int(const char *key, int fallback, int min, int max)
{
    const std::string text = ini(key);
    char *end = nullptr;
    const long v = std::strtol(text.c_str(), &end, 10);
    return text.empty() || *end || v < min || v > max ? fallback : static_cast<int>(v);
}

// Demos, logos, titles and menus: screens where the game itself waits for Start.
bool wants_start()
{
    const nmd_game *game = g_game.game;
    return nmd_frame_count() > 0 && game->menu_allowed && !game->menu_allowed();
}

bool two_players() { return g_game.game->two_players && g_game.game->two_players(); }

// ---- Settings (in-game menu) -----------------------------------------------------------

// The game's own options (widescreen, see-through effects, bug fixes...).
struct Option {
    const nmd_option *option;
    std::vector<const char *> values;  // NULL-terminated
};
std::vector<Option> g_options;

void find_options(bool has_sprites)
{
    static const char *const off_on[] = {"Off", "On"};
    for (std::size_t i = 0; i < g_game.game->option_count; ++i) {
        const nmd_option &o = g_game.game->options[i];
        // Sprites of a hack, from the player's own copy of it: only with --mod so far.
        if (!o.get || !o.set || (std::strcmp(o.name, "sonic-sprites") == 0 && !has_sprites))
            continue;
        Option option{&o, {}};
        const char *const *values = o.values ? o.values : off_on;
        for (int v = 0; v < (o.count > 0 ? o.count : 2); ++v)
            option.values.push_back(values[v]);
        option.values.push_back(nullptr);
        g_options.push_back(std::move(option));
    }
}

enum Setting { Volume, Region, Smoothing, Fullscreen, kOwnSettings };

int setting_count() { return kOwnSettings + static_cast<int>(g_options.size()); }

int setting_get(int i, RsdkAirSetting *s)
{
    switch (i) {
    case Volume: *s = {"Volume", RSDKAIR_SETTING_RANGE, 0, 100, 10, nullptr, g_volume, 0}; return 1;
    case Region: *s = {"Region", RSDKAIR_SETTING_CHOICE, 0, 0, 0, kRegions, g_region, 1}; return 1;
    case Smoothing:
        *s = {"Smoothing", RSDKAIR_SETTING_CHOICE, 0, 0, 0, kSmoothing, nmd_get_smoothing(), 0};
        return 1;
    case Fullscreen: *s = {"Fullscreen", RSDKAIR_SETTING_CHOICE, 0, 0, 0, kOnOff, g_fullscreen ? 1 : 0, 0}; return 1;
    default: break;
    }
    if (i < 0 || i >= setting_count())
        return 0;
    const Option &o = g_options[static_cast<std::size_t>(i - kOwnSettings)];
    *s = {o.option->label ? o.option->label : o.option->name, RSDKAIR_SETTING_CHOICE, 0, 0, 0, o.values.data(),
          o.option->get(), 0};
    return 1;
}

void set_fullscreen(bool on)
{
    g_fullscreen = on;
    SDL_SetWindowFullscreen(g_window, on ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
}

void setting_set(int i, int v)
{
    switch (i) {
    case Volume:
        g_volume = std::clamp(v, 0, 100);
        save_ini("Volume", std::to_string(g_volume));
        return;
    case Region:
        g_region = std::clamp(v, 0, 2);
        save_ini("Region", kRegionKeys[g_region]);
        return;
    case Smoothing:
        nmd_set_smoothing(std::clamp(v, 0, kSmoothingCount - 1));
        save_ini("Smoothing", std::to_string(nmd_get_smoothing()));
        return;
    case Fullscreen:
        set_fullscreen(v != 0);
        save_ini("Fullscreen", v ? "1" : "0");
        return;
    default: break;
    }
    if (i < 0 || i >= setting_count())
        return;
    const Option &o = g_options[static_cast<std::size_t>(i - kOwnSettings)];
    if (v < 0 || v + 1 >= static_cast<int>(o.values.size()))
        return;
    o.option->set(v);
    save_ini((std::string("Option.") + o.option->name).c_str(), o.values[static_cast<std::size_t>(o.option->get())]);
}

// The saved options, by their values' names, except those the command line gives.
void apply_saved_options(const std::vector<std::string> &given)
{
    for (const Option &o : g_options) {
        const std::string name = o.option->name;
        const std::string value = ini(("Option." + name).c_str());
        if (value.empty() || std::find(given.begin(), given.end(), name) != given.end())
            continue;
        for (std::size_t v = 0; v + 1 < o.values.size(); ++v) {
            if (value == o.values[v])
                o.option->set(static_cast<int>(v));
        }
    }
}

// ---- The menu's own entries: one saved state, and the console's reset ------------------

enum class Entry { SaveState, LoadState, Restart };
std::vector<Entry> g_entries;

bool can_save()
{
    if (nmd_frame_count() == 0 || !g_game.game->resume)
        return false;
    nmd_resume r{};
    r.regs = M68K;
    return g_game.game->resume(&r) == nullptr;
}

void find_entries()
{
    g_entries.clear();
    std::error_code ec;
    if (can_save())
        g_entries.push_back(Entry::SaveState);
    if (g_game.game->resume && fs::is_regular_file(g_state_file, ec))
        g_entries.push_back(Entry::LoadState);
    if (nmd_frame_count() > 0)
        g_entries.push_back(Entry::Restart);
}

const char *entry_name(int i)
{
    if (i < 0 || i >= static_cast<int>(g_entries.size()))
        return "";
    switch (g_entries[static_cast<std::size_t>(i)]) {
    case Entry::SaveState: return "Save state";
    case Entry::LoadState: return "Load state";
    case Entry::Restart: return "Restart the game";
    }
    return "";
}

void report(const char *what, const char *why)
{
    std::fprintf(stderr, "%s: %s: %s\n", g_game.id, what, why);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, what, why, g_window);
}

void run_entry(int i)
{
    if (i < 0 || i >= static_cast<int>(g_entries.size()))
        return;
    char why[160] = "";
    bool ok = true;
    const std::string file = rsdkair::path_to_utf8(g_state_file);
    switch (g_entries[static_cast<std::size_t>(i)]) {
    case Entry::SaveState: {
        // Written next to it first: a failed save must not cost the one there was.
        const std::string temp = file + ".new";
        std::error_code ec;
        ok = nmd_savestate_save(temp.c_str(), why, sizeof(why));
        if (ok) {
            fs::rename(rsdkair::path_from_utf8(temp), g_state_file, ec);
            if (ec) {
                ok = false;
                std::snprintf(why, sizeof(why), "%s", ec.message().c_str());
            }
        }
        break;
    }
    case Entry::LoadState:
        // From the start screen, after the first frame: the game's widescreen has then taken
        // the window's width, which the state was saved with (the HUD's place).
        if (nmd_frame_count() == 0)
            g_load = true;
        else
            ok = nmd_savestate_load(file.c_str(), why, sizeof(why));
        break;
    case Entry::Restart: g_restart = true; break;
    }
    if (!ok)
        report(entry_name(i), why);
}

void setup_menu(const RsdkAirHost *host)
{
    g_menu.host = host;
    RsdkAirEngineControl &c = g_menu.control;
    c.gfx = RSDKAIR_GFX_SDL_RENDERER;
    c.renderer = g_renderer;
    c.set_paused = [](int paused) {
        if (g_audio)
            SDL_PauseAudioDevice(g_audio, paused);
        if (!paused) {
            g_next = 0;
            g_wait_release[0] = g_wait_release[1] = true;
        }
    };
    c.request_exit = [] { g_running = false; };
    c.screen_count = [] {
        find_entries();
        return static_cast<int>(g_entries.size());
    };
    c.screen_name = entry_name;
    c.load_screen = run_entry;
    c.setting_count = setting_count;
    c.setting_get = setting_get;
    c.setting_set = setting_set;
    c.set_pad = [](unsigned buttons) { g_touch_pad = buttons; };
    c.hide_touch_controls = [](int) {};  // the game has none
}

// ---- Input -----------------------------------------------------------------------------

// Opens the controllers there are: the first is player 1's, the second player 2's. Looked
// at every frame and not by events, as the menu takes the events while it is open.
void refresh_pads()
{
    for (SDL_GameController *&pad : g_pads) {
        if (pad && !SDL_GameControllerGetAttached(pad)) {
            SDL_GameControllerClose(pad);
            pad = nullptr;
        }
    }
    for (int i = 0; i < SDL_NumJoysticks() && (!g_pads[0] || !g_pads[1]); ++i) {
        if (!SDL_IsGameController(i))
            continue;
        const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
        const auto is_open = [id](SDL_GameController *pad) {
            return pad && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad)) == id;
        };
        if (is_open(g_pads[0]) || is_open(g_pads[1]))
            continue;
        (g_pads[0] ? g_pads[1] : g_pads[0]) = SDL_GameControllerOpen(i);
    }
}

void handle_events()
{
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (g_menu.event(&e))
            continue;
        switch (e.type) {
        case SDL_QUIT: g_running = false; break;
        case SDL_KEYDOWN:
            if (!e.key.repeat && e.key.keysym.sym == SDLK_RETURN && (e.key.keysym.mod & (KMOD_ALT | KMOD_GUI)))
                setting_set(Fullscreen, g_fullscreen ? 0 : 1);
            break;
        case SDL_FINGERDOWN:
            // The on-screen controls have no Start: a tap anywhere else on the screens
            // that wait for it.
            if (e.tfinger.fingerId >= 0 && wants_start())
                g_start_frames = 4;
            break;
        case SDL_RENDER_DEVICE_RESET:  // Android: back from another app
            if (g_texture)
                SDL_DestroyTexture(g_texture);
            g_texture = nullptr;
            break;
        default: break;
        }
    }
}

struct Key {
    SDL_Scancode key;
    std::uint16_t button;
};

template <std::size_t N>
std::uint16_t held(const Key (&keys)[N])
{
    const Uint8 *state = SDL_GetKeyboardState(nullptr);
    std::uint16_t buttons = 0;
    for (const Key &k : keys) {
        if (state[k.key])
            buttons = static_cast<std::uint16_t>(buttons | k.button);
    }
    return buttons;
}

// Alone: the arrows and A / S / D or Z / X / C. Two players: each at a side of the keyboard,
// by the keys' places, as in nativemd's own host.
std::uint16_t keyboard(int port)
{
    static const Key alone[] = {
        {SDL_SCANCODE_UP, NMD_PAD_UP},     {SDL_SCANCODE_DOWN, NMD_PAD_DOWN}, {SDL_SCANCODE_LEFT, NMD_PAD_LEFT},
        {SDL_SCANCODE_RIGHT, NMD_PAD_RIGHT}, {SDL_SCANCODE_A, NMD_PAD_A},     {SDL_SCANCODE_S, NMD_PAD_B},
        {SDL_SCANCODE_D, NMD_PAD_C},       {SDL_SCANCODE_Z, NMD_PAD_A},       {SDL_SCANCODE_X, NMD_PAD_B},
        {SDL_SCANCODE_C, NMD_PAD_C}};
    static const Key left[] = {
        {SDL_SCANCODE_R, NMD_PAD_UP},    {SDL_SCANCODE_F, NMD_PAD_DOWN}, {SDL_SCANCODE_D, NMD_PAD_LEFT},
        {SDL_SCANCODE_G, NMD_PAD_RIGHT}, {SDL_SCANCODE_Q, NMD_PAD_A},    {SDL_SCANCODE_A, NMD_PAD_B},
        {SDL_SCANCODE_Z, NMD_PAD_C},     {SDL_SCANCODE_1, NMD_PAD_START}};
    static const Key right[] = {
        {SDL_SCANCODE_UP, NMD_PAD_UP},       {SDL_SCANCODE_DOWN, NMD_PAD_DOWN}, {SDL_SCANCODE_LEFT, NMD_PAD_LEFT},
        {SDL_SCANCODE_RIGHT, NMD_PAD_RIGHT}, {SDL_SCANCODE_J, NMD_PAD_A},       {SDL_SCANCODE_K, NMD_PAD_B},
        {SDL_SCANCODE_L, NMD_PAD_C}};
    static const Key enter[] = {{SDL_SCANCODE_RETURN, NMD_PAD_START}, {SDL_SCANCODE_KP_ENTER, NMD_PAD_START}};
    const bool two = two_players();
    if (port == 1 && !two)
        return 0;
    if (port == 0 && two)
        return held(left);
    std::uint16_t buttons = two ? held(right) : held(alone);
    if (!(SDL_GetModState() & (KMOD_ALT | KMOD_GUI)))  // Alt+Enter is fullscreen
        buttons = static_cast<std::uint16_t>(buttons | held(enter));
    return buttons;
}

std::uint16_t controller(SDL_GameController *pad)
{
    static const struct {
        SDL_GameControllerButton from;
        unsigned button;
    } map[] = {{SDL_CONTROLLER_BUTTON_DPAD_UP, NMD_PAD_UP},     {SDL_CONTROLLER_BUTTON_DPAD_DOWN, NMD_PAD_DOWN},
               {SDL_CONTROLLER_BUTTON_DPAD_LEFT, NMD_PAD_LEFT}, {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, NMD_PAD_RIGHT},
               {SDL_CONTROLLER_BUTTON_A, NMD_PAD_A},            {SDL_CONTROLLER_BUTTON_B, NMD_PAD_B},
               {SDL_CONTROLLER_BUTTON_X, NMD_PAD_C},            {SDL_CONTROLLER_BUTTON_START, NMD_PAD_START}};
    if (!pad)
        return 0;
    unsigned buttons = 0;
    const int x = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX);
    const int y = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY);
    if (std::abs(x) > kStickDead)
        buttons |= x < 0 ? NMD_PAD_LEFT : NMD_PAD_RIGHT;
    if (std::abs(y) > kStickDead)
        buttons |= y < 0 ? NMD_PAD_UP : NMD_PAD_DOWN;
    for (const auto &m : map) {
        if (SDL_GameControllerGetButton(pad, m.from))
            buttons |= m.button;
    }
    return static_cast<std::uint16_t>(buttons);
}

std::uint16_t touch()
{
    unsigned buttons = 0;
    if (g_touch_pad & RSDKAIR_PAD_UP)
        buttons |= NMD_PAD_UP;
    if (g_touch_pad & RSDKAIR_PAD_DOWN)
        buttons |= NMD_PAD_DOWN;
    if (g_touch_pad & RSDKAIR_PAD_LEFT)
        buttons |= NMD_PAD_LEFT;
    if (g_touch_pad & RSDKAIR_PAD_RIGHT)
        buttons |= NMD_PAD_RIGHT;
    if (g_touch_pad & RSDKAIR_PAD_A)
        buttons |= wants_start() ? NMD_PAD_START : NMD_PAD_A;
    if (g_start_frames > 0) {
        --g_start_frames;
        buttons |= NMD_PAD_START;
    }
    return static_cast<std::uint16_t>(buttons);
}

std::uint16_t poll_pad(void *, int port, std::uint64_t)
{
    if (port < 0 || port > 1)
        return 0;
    unsigned buttons = keyboard(port) | controller(g_pads[static_cast<std::size_t>(port)]);
    if (port == 0)
        buttons |= touch();
    if (g_wait_release[port]) {
        if (buttons)
            return 0;
        g_wait_release[port] = false;
    }
    return static_cast<std::uint16_t>(buttons);
}

// ---- Picture and pace ------------------------------------------------------------------

// The picture width that fills this many pixels at 224 lines: 320, or 336-416 in steps of 16.
unsigned fit_width(int w, int h)
{
    if (w <= 0 || h <= 0)
        return 0;
    const unsigned most = NMD_WIDTH_MAX & ~15u;
    const unsigned fit = static_cast<unsigned>((224.0 * w / h + 8) / 16) * 16;
    return fit < 336 ? 320 : std::min(fit, most);
}

// The picture's scale: all of it in the window, or, when only a few of its lines or columns
// are in the way of filling the window, without them. The width goes in steps of 16 pixels up
// to NMD_WIDTH_MAX, so it is seldom the window's own; a 20:9 phone lacks 18 pixels of it, or
// 8 lines of 224. Nothing the games write is in the first and last 8 lines.
float picture_scale(int out_w, int out_h, int view_w, int view_h)
{
    const float across = static_cast<float>(out_w) / static_cast<float>(view_w);
    const float down = static_cast<float>(out_h) / static_cast<float>(view_h);
    const float fit = std::min(across, down), fill = std::max(across, down);
    const float lines = static_cast<float>(view_h) - static_cast<float>(out_h) / fill;
    const float columns = static_cast<float>(view_w) - static_cast<float>(out_w) / fill;
    if (columns > 8 || lines > 24)
        return fit;  // another shape: bars
    return std::min(fill, static_cast<float>(out_h) / static_cast<float>(view_h - 16));
}

// Holds the frame until its time. With VSync at the game's rate, SDL_RenderPresent has
// already waited and there is little left; on a faster display, or with the window hidden,
// this is what sets the pace.
void pace()
{
    const Uint64 freq = SDL_GetPerformanceFrequency();
    const auto step = static_cast<Uint64>(g_frame_s * static_cast<double>(freq));
    Uint64 now = SDL_GetPerformanceCounter();
    if (g_next == 0 || now > g_next + 4 * step)
        g_next = now;  // starting, or late: from here on
    while (now < g_next) {
        const Uint64 ms = (g_next - now) * 1000 / freq;
        if (ms > 2)
            SDL_Delay(static_cast<Uint32>(ms - 1));
        now = SDL_GetPerformanceCounter();
    }
    g_next += step;
}

void present(void *, std::uint64_t, const std::uint32_t *argb, int width, int height)
{
    ++g_frames_total;
    if (!g_texture || width != g_texture_w || height != g_texture_h) {
        if (g_texture)
            SDL_DestroyTexture(g_texture);
        g_texture = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, width, height);
        g_texture_w = width;
        g_texture_h = height;
    }
    int out_w = 0, out_h = 0, view_w = 0, view_h = 0;
    SDL_GetRendererOutputSize(g_renderer, &out_w, &out_h);
    nmd_set_fit_width(fit_width(out_w, out_h));  // widescreen "auto" follows the window
    nmd_framebuffer_view(&view_w, &view_h);
    view_w = std::max(view_w, 320);  // the 256-pixel mode fills the same width on a TV

    SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 255);
    SDL_RenderClear(g_renderer);
    if (g_texture && view_h > 0) {
        SDL_UpdateTexture(g_texture, nullptr, argb, static_cast<int>(nmd_framebuffer_stride() * sizeof(*argb)));
        const float scale = picture_scale(out_w, out_h, view_w, view_h);
        // More picture than window (a smoothing scale, both fields): averaged, not dropped.
        const bool shrunk = static_cast<float>(height) > static_cast<float>(view_h) * scale;
        SDL_SetTextureScaleMode(g_texture, shrunk ? SDL_ScaleModeLinear : SDL_ScaleModeNearest);
        float w = static_cast<float>(view_w) * scale;
        const float h = static_cast<float>(view_h) * scale;
        if (w < static_cast<float>(out_w) && w > static_cast<float>(out_w) * 0.98f)
            w = static_cast<float>(out_w);  // a 21:9 screen: 1% wider rather than two thin bars
        const SDL_FRect dst = {(static_cast<float>(out_w) - w) / 2, (static_cast<float>(out_h) - h) / 2, w, h};
        SDL_RenderCopyF(g_renderer, g_texture, nullptr, &dst);
    }
    handle_events();
    refresh_pads();
    g_menu.frame(g_window);
    SDL_RenderPresent(g_renderer);
    pace();
}

// ---- Sound -----------------------------------------------------------------------------

// Queues a frame's sound, stretched or squeezed a little so that the queue neither runs dry
// nor grows: the display's clock and the sound card's are never the same.
void push_audio(void *, const std::int16_t *in, std::size_t frames)
{
    if (!g_audio || frames < 2)
        return;
    const double depth = kAudioRate * kAudioDepth;
    double queued = SDL_GetQueuedAudioSize(g_audio) / 4.0;
    if (queued > 3 * depth)
        return;
    if (queued == 0) {  // starting, or run dry
        g_samples.assign(static_cast<std::size_t>(depth) * 2, 0);
        SDL_QueueAudio(g_audio, g_samples.data(), static_cast<Uint32>(g_samples.size() * sizeof(g_samples[0])));
        queued = depth;
    }
    const double stretch = std::clamp((depth - queued) / depth, -1.0, 1.0) * kAudioStretch;
    const auto out = static_cast<std::size_t>(std::lround(static_cast<double>(frames) * (1.0 + stretch)));
    const double volume = g_volume / 100.0;
    g_samples.resize(out * 2);
    for (std::size_t i = 0; i < out; ++i) {
        const double pos = static_cast<double>(i) * static_cast<double>(frames - 1) / static_cast<double>(out - 1);
        const auto a = static_cast<std::size_t>(pos);
        const std::size_t b = std::min(a + 1, frames - 1);
        const double f = pos - static_cast<double>(a);
        for (std::size_t c = 0; c < 2; ++c) {
            const double v = in[a * 2 + c] * (1.0 - f) + in[b * 2 + c] * f;
            g_samples[i * 2 + c] = static_cast<std::int16_t>(std::lround(v * volume));
        }
    }
    SDL_QueueAudio(g_audio, g_samples.data(), static_cast<Uint32>(g_samples.size() * sizeof(g_samples[0])));
}

// ---- Start and end ---------------------------------------------------------------------

void close_sdl()
{
    for (SDL_GameController *&pad : g_pads) {
        if (pad)
            SDL_GameControllerClose(pad);
        pad = nullptr;
    }
    if (g_audio)
        SDL_CloseAudioDevice(g_audio);
    if (g_texture)
        SDL_DestroyTexture(g_texture);
    if (g_renderer)
        SDL_DestroyRenderer(g_renderer);
    if (g_window)
        SDL_DestroyWindow(g_window);
    g_audio = 0;
    g_texture = nullptr;
    g_renderer = nullptr;
    g_window = nullptr;
}

bool open_sdl()
{
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "%s: SDL_Init: %s\n", g_game.id, SDL_GetError());
        return false;
    }
    Uint32 flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
    if (g_fullscreen)
        flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
    else if (g_maximized)
        flags |= SDL_WINDOW_MAXIMIZED;
    g_window = SDL_CreateWindow(g_game.title, g_place.x, g_place.y, g_place.w, g_place.h, flags);
    if (g_window)
        g_renderer = SDL_CreateRenderer(g_window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (g_window && !g_renderer)
        g_renderer = SDL_CreateRenderer(g_window, -1, SDL_RENDERER_SOFTWARE);
    if (!g_renderer) {
        std::fprintf(stderr, "%s: cannot open a window: %s\n", g_game.id, SDL_GetError());
        return false;
    }
    // X11 places a new window by its title bar, not by its picture, and says so a moment later.
    // After the renderer, which may make the window anew.
    const char *driver = SDL_GetCurrentVideoDriver();
    if (!g_fullscreen && !g_maximized && !SDL_WINDOWPOS_ISCENTERED(g_place.x) && driver &&
        std::strcmp(driver, "x11") == 0) {
        int x = g_place.x, y = g_place.y;
        for (int i = 0; i < 20 && x == g_place.x && y == g_place.y; ++i) {
            SDL_Delay(10);
            SDL_PumpEvents();
            SDL_GetWindowPosition(g_window, &x, &y);
        }
        SDL_SetWindowPosition(g_window, g_place.x, g_place.y);
    }
    SDL_StopTextInput();  // macOS: a held letter key would open the accents' picker

    SDL_AudioSpec want{}, have{};
    want.freq = kAudioRate;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 512;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0)
        g_audio = SDL_OpenAudioDevice(nullptr, 0, &want, &have, 0);  // converted by SDL if need be
    if (g_audio)
        SDL_PauseAudioDevice(g_audio, 0);
    else
        std::fprintf(stderr, "%s: no sound: %s\n", g_game.id, SDL_GetError());
    return true;
}

[[noreturn]] void fatal(const char *message)
{
    // The game's process ends here: nativemd cannot go on, and is inside its coroutine.
    std::fprintf(stderr, "%s: nativemd: %s (frame %llu)\n", g_game.id, message,
                 static_cast<unsigned long long>(nmd_frame_count()));
    std::_Exit(RSDKAIR_EXIT_ENGINE_FAILED);
}

std::string read_text(const fs::path &path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// --window: the launcher's window (Picker::window_placement).
bool parse_place(const char *text)
{
    SDL_Rect r{};
    int used = 0;
    if (std::sscanf(text, "%d,%d,%d,%d%n", &r.x, &r.y, &r.w, &r.h, &used) != 4 || r.w < 1 || r.h < 1)
        return false;
    const std::string state = text + used;
    if (!state.empty() && state != ",max" && state != ",full")
        return false;
    if (state.empty()) {
        g_place = r;
    } else {
        // Only which display: leaving that state goes back to a window of the usual size.
        g_maximized = state == ",max";
        g_fullscreen = g_fullscreen || state == ",full";
        g_place.x = r.x + (r.w - g_place.w) / 2;
        g_place.y = r.y + (r.h - g_place.h) / 2;
    }
    return true;
}

int bad_args(const char *what)
{
    std::fprintf(stderr, "%s: bad argument %s\n", g_game.id, what);
    return RSDKAIR_EXIT_BAD_ARGS;
}

const char *const g_required[] = {g_game.rom, nullptr};
const RsdkAirGameInfo g_info = {g_game.id, g_game.title, g_required};
const RsdkAirGameInfo *const g_games[] = {&g_info, nullptr};

} // namespace

extern "C" {

RSDKAIR_EXPORT int rsdkair_engine_abi_version(void) { return RSDKAIR_ABI_VERSION; }

RSDKAIR_EXPORT const RsdkAirGameInfo *const *rsdkair_engine_games(void) { return g_games; }

RSDKAIR_EXPORT int rsdkair_engine_main(const RsdkAirEngineArgs *args)
{
    if (!args || args->abi_version != RSDKAIR_ABI_VERSION || !args->game_id || !args->data_file || !args->save_dir ||
        std::strcmp(args->game_id, g_game.id) != 0)
        return RSDKAIR_EXIT_BAD_ARGS;

    const fs::path save_dir = rsdkair::path_from_utf8(args->save_dir);
    g_ini = save_dir / "rsdk-air.ini";
    g_state_file = save_dir / "state.nmsv";
    g_ini_text = read_text(g_ini);

    // Settings, then the arguments over them.
    g_volume = ini_int("Volume", 100, 0, 100);
    g_fullscreen = ini_int("Fullscreen", 0, 0, 1) != 0;
    for (int i = 0; i < 3; ++i) {
        if (ini("Region") == kRegionKeys[i])
            g_region = i;
    }
    unsigned width = 0;
    std::uint64_t frames = 0;
    bool has_sprites = false;
    std::vector<std::string> given;  // options the command line sets
    std::vector<char *> game_args = {const_cast<char *>(g_game.id)};
    for (int i = 0; i < args->argc; ++i) {
        const std::string a = args->argv[i];
        char *value = i + 1 < args->argc ? args->argv[i + 1] : nullptr;
        if (a == "--windowed") {
            g_fullscreen = false;
            continue;
        }
        if (!value)
            return bad_args(a.c_str());
        ++i;
        if (a == "--region") {
            const auto *found = std::find_if(std::begin(kRegionKeys), std::end(kRegionKeys),
                                             [value](const char *key) { return std::strcmp(key, value) == 0; });
            if (found == std::end(kRegionKeys))
                return bad_args(value);
            g_region = static_cast<int>(found - std::begin(kRegionKeys));
        } else if (a == "--window") {
            if (!parse_place(value))
                return bad_args(value);
        } else if (a == "--frames") {
            char *end = nullptr;
            frames = std::strtoull(value, &end, 10);
            if (*end || frames == 0)
                return bad_args(value);
        } else if (a == "--width" || a == "--mod") {
            if (a == "--width") {
                const int w = std::atoi(value);
                if (w < 336 || w > NMD_WIDTH_MAX || w % 16)
                    return bad_args(value);
                width = static_cast<unsigned>(w);
                given.emplace_back("width");
            } else {
                const std::string mod = value;
                given.push_back(mod.substr(0, mod.find('=')));
                has_sprites = has_sprites || mod.rfind("sonic-sprites", 0) == 0;
            }
            game_args.push_back(args->argv[i - 1]);
            game_args.push_back(value);
        } else {
            return bad_args(a.c_str());
        }
    }
#if defined(__ANDROID__)
    g_fullscreen = true;
#endif

    const fs::path rom_path = rsdkair::path_from_utf8(args->data_file);
    const std::string rom = read_text(rom_path);
    if (rom.empty()) {
        std::fprintf(stderr, "%s: cannot read %s\n", g_game.id, rsdkair::path_to_utf8(rom_path).c_str());
        return RSDKAIR_EXIT_ENGINE_FAILED;
    }

    if (!open_sdl()) {
        close_sdl();
        return RSDKAIR_EXIT_ENGINE_FAILED;
    }
    setup_menu(args->host);

    g_game.mods_defaults();
    g_game.mods_from_args(static_cast<int>(game_args.size()), game_args.data());
    find_options(has_sprites);

    nmd_config config{};
    config.video = g_region == 2 ? NMD_VIDEO_PAL : NMD_VIDEO_NTSC;
    config.overseas = g_region != 0;
    config.early_display = true;  // for play: a frame less of input lag
    config.width = width;
    config.host.present_frame = present;
    config.host.push_audio = push_audio;
    config.host.poll_pad = poll_pad;
    config.host.audio_rate = kAudioRate;
    g_frame_s = g_region == 2 ? 1.0 / 49.701 : 1.0 / 59.922;

    nmd_set_fatal_handler(fatal);
    const auto *rom_bytes = reinterpret_cast<const std::uint8_t *>(rom.data());
    if (!nmd_init(&config, g_game.game, rom_bytes, rom.size())) {
        close_sdl();
        return RSDKAIR_EXIT_ENGINE_FAILED;
    }
    nmd_set_smoothing(ini_int("Smoothing", g_game.smoothing, 0, kSmoothingCount - 1));
    apply_saved_options(given);

    g_menu.attach(g_window, true);  // the start screen
    while (g_running && !nmd_game_finished() && (frames == 0 || g_frames_total < frames)) {
        nmd_run_frames(1);
        if (g_load && g_frames_total >= 2) {
            g_load = false;
            char why[160] = "";
            if (!nmd_savestate_load(rsdkair::path_to_utf8(g_state_file).c_str(), why, sizeof(why)))
                report("Load state", why);
        }
        if (g_restart && g_running) {
            // The options are the game's own variables and stay as they are.
            g_restart = false;
            const int smoothing = nmd_get_smoothing();
            config.width = nmd_get_width();
            nmd_shutdown();
            if (!nmd_init(&config, g_game.game, rom_bytes, rom.size()))
                break;
            nmd_set_smoothing(smoothing);
        }
    }
    nmd_shutdown();
    close_sdl();
    return RSDKAIR_EXIT_OK;
}

} // extern "C"

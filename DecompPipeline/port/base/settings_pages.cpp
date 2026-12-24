// Every setting of the launcher and the menu bar as pages of rows (settings_pages.h), for a game's own menu to show: the user, 2026-12-23,
// "a new 'PC Settings' menu in the game's main menu itself ... adjustments to all of the settings available on the launcher and top bar
// settings menu". The rows read and change the same values the menu bar does (host_menu.cpp, host_menu_extra.cpp's PortMenuItem entries,
// host_menu_kbm.cpp, host_resolution.cpp) and write the same settings.txt keys, so the three always agree. An entry with no place of its
// own below (a new option of the base's, the console's or the game's) still shows, at the end of the page of its menu.
// Nearest existing: host_menu.cpp - the same settings as a Win32 menu; it draws and picks through menu handles, which a game's own menu
// cannot show, and its commands are its own.
#include <cctype>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>
#include "autoload.h"
#include "console.h"
#include "game_log.h"
#include "host.h"
#include "host_internal.hpp"
#include "present.h"
#include "settings_pages.h"

namespace {

struct Row {
    std::string name;
    std::function<std::string()> value; // none: a page or an action
    std::function<void(int)> step;      // -1, 1: the value before or after; 0: chosen
    std::function<bool()> offered;      // none: always
    int page = -1;                      // opens this page
};
struct Page {
    std::string title;
    int parent;
    std::vector<Row> rows;
};
std::vector<Page> g_pages;
std::map<std::string, std::string> g_keep; // the settings file's lines to write at the next rest

const char *on_off(bool on) { return on ? "on" : "off"; }
int moved(int now, int n, int by) // the next index: round when chosen, held at the ends by a step
{
    if (n <= 0) return 0;
    if (!by) return (now + 1) % n;
    int to = now + by;
    return to < 0 ? 0 : to >= n ? n - 1 : to;
}
std::string lower(std::string s)
{
    for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// A menu label in short: no &, a path's last part, nothing from " (" or ": " on
std::string shorter(const char *label)
{
    std::string s;
    for (const char *c = label ? label : ""; *c; c++)
        if (*c != '&') s += *c;
    size_t at = s.rfind("> ");
    if (at != std::string::npos) s = s.substr(at + 2);
    for (const char *cut : {" (", ": "})
        if ((at = s.find(cut)) != std::string::npos && at) s = s.substr(0, at);
    return s;
}

std::string titled(std::string s) // "Infinite health" as the rows here are written: "Infinite Health"
{
    for (size_t i = 1; i < s.size(); i++)
        if (s[i - 1] == ' ') s[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[i])));
    return s;
}

// The names of a mask's bits, joined ("A + Start"), or "None"
std::string names_of(u32 mask, unsigned n, const char *(*name)(unsigned))
{
    std::string s;
    for (unsigned i = 1; i < n; i++)
        if (mask >> i & 1u) s += (s.empty() ? "" : " + ") + host::button_words(name(i));
    return s.empty() ? "None" : s;
}
// A step of a mask that holds one of n names (0: none): the one before or after the lowest it holds
unsigned one_of(u32 mask, unsigned n, int by)
{
    unsigned at = 0;
    while (at < n && !(mask >> at & 1u)) at++;
    return static_cast<unsigned>(moved(at < n ? static_cast<int>(at) : 0, static_cast<int>(n), by));
}

Row check(const char *name, const char *key, std::function<bool()> get, std::function<void(bool)> set)
{
    Row r;
    r.name = name;
    r.value = [get] { return std::string(get() ? "On" : "Off"); };
    r.step = [=](int) { set(!get()), g_keep[key] = on_off(get()); };
    return r;
}
Row number(const char *name, const char *key, int lo, int hi, int by, const char *unit, std::function<int()> get, std::function<void(int)> set)
{
    Row r;
    r.name = name;
    r.value = [=] { return std::to_string(get()) + unit; };
    r.step = [=](int d) {
        int v = get(), to = d > 0 ? (v / by + 1) * by : d < 0 ? ((v + by - 1) / by - 1) * by : v;
        set(to < lo ? lo : to > hi ? hi : to), g_keep[key] = std::to_string(get());
    };
    return r;
}

// One of the menu's extra entries (host_menu_extra.cpp): an option of the base's, the console's or the game's
std::vector<bool> g_placed;
Row extra(unsigned i, const char *name, const char *values)
{
    unsigned n = 0;
    const PortMenuItem *e = host::menu_extras(&n) + i;
    std::vector<std::string> words;
    for (const char *v = values; v;) {
        const char *bar = std::strchr(v, '|');
        words.push_back(bar ? std::string(v, bar) : std::string(v));
        v = bar ? bar + 1 : nullptr;
    }
    bool later = std::strstr(e->label, "from the next start") != nullptr;
    g_placed[i] = true;
    Row r;
    r.name = name ? name : titled(shorter(e->label));
    r.value = [=] {
        int v = e->get(), run = later ? port_option(e->setting) : v;
        std::string s = e->kind == PORT_MENU_CHECK                                        ? (v ? "On" : "Off")
                        : v < 0 || static_cast<unsigned>(v) >= e->n_choices               ? "?"
                        : static_cast<size_t>(v) < words.size()                           ? words[static_cast<size_t>(v)]
                                                                                          : shorter(e->choices[v]);
        return run >= 0 && run != v ? s + " (On Restart)" : s;
    };
    r.step = [=](int by) {
        if (e->kind == PORT_MENU_CHECK) e->set(!e->get()), g_keep[e->setting] = on_off(e->get() != 0);
        else e->set(moved(e->get(), static_cast<int>(e->n_choices), by)), g_keep[e->setting] = e->values[e->get()];
    };
    if (e->available) r.offered = [e] { return e->available() != 0; };
    return r;
}
void option(std::vector<Row> &to, const char *id, const char *name, const char *values = nullptr) // the entry with that settings key, if there is one
{
    unsigned n = 0;
    const PortMenuItem *e = host::menu_extras(&n);
    for (unsigned i = 0; i < n; i++)
        if (e[i].setting && !std::strcmp(e[i].setting, id)) to.push_back(extra(i, name, values));
}

int page(const char *title, int parent)
{
    g_pages.push_back(Page{title, parent, {}});
    int at = static_cast<int>(g_pages.size()) - 1;
    if (parent >= 0) {
        Row r;
        r.name = title, r.page = at;
        r.offered = [at] { return port_settings_count(at) > 0; };
        g_pages[static_cast<size_t>(parent)].rows.push_back(r);
    }
    return at;
}
std::vector<Row> &rows(int page) { return g_pages[static_cast<size_t>(page)].rows; }

void display_rows(std::vector<Row> &to)
{
    Row r;
    r.name = "Display Mode";
    r.value = [] { return std::string(host::window_fullscreen() ? "Full Screen" : "Window"); };
    r.step = [](int) { if (host_window_hwnd()) host::window_set_fullscreen(!host::window_fullscreen()); };
    to.push_back(r);
    r.name = "Resolution";
    r.value = host::resolution_text;
    r.step = host::resolution_step; // shown now, applied when the player stops on it (port_settings_rest): a display changes its mode slowly
    to.push_back(r);
    static const char *const aspects[][2] = {{"fit", "Fit Window"}, {"4:3", "4:3"}, {"16:9", "16:9"}, {"21:9", "21:9"}, {"32:9", "32:9"}}; // host_menu.cpp's
    auto aspect = [] { int i = 4; while (i >= 0 && std::strcmp(gfx_aspect_text(), aspects[i][0])) i--; return i; };
    r.name = "Aspect Ratio";
    r.value = [aspect] { int i = aspect(); return std::string(i < 0 ? gfx_aspect_text() : aspects[i][1]); };
    r.step = [aspect](int by) { gfx_set_aspect(aspects[moved(aspect(), 5, by)][0]), g_keep["aspect"] = gfx_aspect_text(); };
    to.push_back(r);
    to.push_back(check("VSync", "vsync", [] { return gfx_vsync() != 0; }, [](bool on) { gfx_set_vsync(on); }));
    if (port_console.flags & PORT_CONSOLE_FPSCAP) {
        static const unsigned caps[] = {0, 60, 120, 144, 240}; // host_menu.cpp's
        auto cap = [] { int i = 4; while (i > 0 && extra_fps() != caps[i]) i--; return i; };
        r.name = "Frame Rate";
        r.value = [cap] { int i = cap(); return i ? std::to_string(caps[i]) : std::string("Unlimited"); };
        r.step = [cap](int by) { extra_set_fps(caps[moved(cap(), 5, by)]), g_keep["fps"] = std::to_string(extra_fps()); };
        to.push_back(r);
    }
    option(to, "frame-rate", "Frame Rate");
    option(to, "even-step", "Even Game Step");
    to.push_back(check("Frame Rate Counter", "fps-counter", [] { return host::prefs().fps_counter; }, [](bool on) { host::prefs().fps_counter = on; }));
    option(to, "field-of-view", "Field of View");
    option(to, "hud", "Show HUD");
    option(to, "hud-layout", "HUD Position", "Centered 16:9|Screen Edges");
}

void graphics_rows(std::vector<Row> &to)
{
    option(to, "msaa", "MSAA");
    option(to, "dlss", "NVIDIA DLSS", "Off|DLAA|Quality|Balanced|Performance|Ultra Performance");
    option(to, "fxaa", "FXAA");
    option(to, "shadow-quality", "Shadow Quality", "Original|High|Very High");
    option(to, "shadow-softness", "Shadow Softness", "Original|Softer|Soft|Very Soft");
    option(to, "depth-of-field", "Depth of Field");
    option(to, "bloom", "Bloom");
    option(to, "bloom-strength", "Bloom Strength");
    option(to, "precompile-shaders", "Pre-Compile Shaders");
}

void hdr_rows(std::vector<Row> &to)
{
    auto nits = [](const char *arg, int v) { gfx_hdr_option(arg, std::to_string(v).c_str()); };
    option(to, "hdr", "HDR Output");
    to.push_back(number("Peak Brightness", "hdr-peak-nits", 100, 10000, 10, " nits", [] { return static_cast<int>(gfx_hdr_nits(0) + 0.5f); },
                        [nits](int v) { nits("--hdr-peak-nits", v); }));
    to.push_back(number("Paper White", "hdr-paper-white", 80, 500, 1, " nits", [] { return static_cast<int>(gfx_hdr_nits(1) + 0.5f); },
                        [nits](int v) { nits("--hdr-paper-white", v); }));
}

void stereo_rows(std::vector<Row> &to)
{
    option(to, "stereo", "3D Output", "Off|Side by Side|Over and Under|Leia SR Display");
    option(to, "stereo-strength", "3D Strength");
    option(to, "stereo-depth", "3D Depth");
    option(to, "stereo-auto-convergence", "Auto Convergence");
    option(to, "stereo-convergence", "Convergence");
    option(to, "stereo-hud-depth", "HUD Distance");
    option(to, "stereo-act", "Anti-Ghosting", "Automatic|Off|Static|Dynamic");
    option(to, "stereo-contrast", "Contrast");
}

void bind_page(int at) // each of the console's buttons takes a host button (Input > Controls)
{
    unsigned n = 0;
    const PortAction *actions = console_actions(&n);
    auto add = [at](unsigned i, const std::string &name, const std::string &key) {
        Row r;
        r.name = name;
        r.value = [i] { return names_of(input_bind_get(i), input_source_count(), input_source_name); };
        r.step = [i, key](int by) {
            char text[128];
            unsigned s = one_of(input_bind_get(i), input_source_count(), by);
            input_bind_toggle(i, 0);
            if (s) input_bind_toggle(i, s);
            g_keep["bind-" + key] = lower(input_bind_text(i, text, sizeof text));
        };
        if (i == INPUT_BIND_SPEED) r.offered = [] { return port_speed_offered() != 0; };
        rows(at).push_back(r);
    };
    for (unsigned i = 0; actions && i < n && i < 32; i++) add(i, host::button_words(actions[i].name), lower(actions[i].name));
    add(INPUT_BIND_SPEED, "Fast Forward", "fast-forward");
}

void key_page(int at) // each key and mouse input takes a button of the pad (Input > Keyboard and mouse)
{
    auto keep = [] {
        for (unsigned i = 0; i < input_kbm_count(); i++) {
            char text[128];
            g_keep["kbm-" + lower(input_kbm_name(i))] = lower(input_kbm_text(i, text, sizeof text));
        }
    };
    Row r;
    r.name = "Reset to Default Keys";
    r.step = [keep](int by) { if (!by) input_kbm_reset(), keep(); };
    rows(at).push_back(r);
    for (unsigned i = 0; i < input_kbm_count() && i < 64; i++) {
        r.name = host::key_words(input_kbm_name(i));
        r.value = [i] { return names_of(input_kbm_get(i), input_kbm_target_count(), input_kbm_target_name); };
        r.step = [i, keep](int by) {
            unsigned t = one_of(input_kbm_get(i), input_kbm_target_count(), by);
            input_kbm_toggle(i, 0);
            if (t) input_kbm_toggle(i, t);
            keep();
        };
        rows(at).push_back(r);
    }
}

void mouse_page(int at)
{
    auto steer = [at](const char *name, int which) {
        rows(at).push_back(check(name, input_kbm_steer_key(which), [which] { return input_kbm_steer_get(which) != 0; },
                                 [which](bool on) { input_kbm_steer_set(which, on); }));
    };
    steer("Mouse Steering", KBM_STEER_ON);
    rows(at).push_back(number("Mouse Sensitivity", input_kbm_steer_key(KBM_STEER_SENSITIVITY), 1, 10, 1, "",
                              [] { return input_kbm_steer_get(KBM_STEER_SENSITIVITY); }, [](int v) { input_kbm_steer_set(KBM_STEER_SENSITIVITY, v); }));
    steer("Invert Mouse Y Axis", KBM_STEER_INVERT);
    rows(at).push_back(check("Keep Pointer in Picture", "keep-pointer", [] { return host::mouse_keep(); }, [](bool on) { host::mouse_keep_set(on); }));
}

void build()
{
    if (!g_pages.empty()) return;
    unsigned n = 0;
    const PortMenuItem *e = host::menu_extras(&n);
    g_placed.assign(n, false);
    g_pages.reserve(16); // rows() keeps its references
    int root = page("PC Settings", -1), display = page("Display", root), graphics = page("Graphics", root), hdr = page("HDR", root);
    int stereo = page("Stereoscopic 3D", root), audio = page("Audio", root), controls = page("Controls", root), game = page("Game", root);
    int cheats = page("Cheats", root); // a game's own (console.h PortOption)
    display_rows(rows(display)), graphics_rows(rows(graphics)), hdr_rows(rows(hdr)), stereo_rows(rows(stereo));
    rows(audio).push_back(number("Volume", "volume", 0, 100, 5, "%", [] { return audio_volume(); }, [](int v) { audio_set_volume(v, 0); }));
    rows(audio).push_back(check("Mute When Unfocused", "mute-unfocused", [] { return host::prefs().mute_unfocused; },
                                [](bool on) { host::prefs().mute_unfocused = on; }));
    rows(controls).push_back(check("Vibration", "rumble", [] { return input_rumble() != 0; }, [](bool on) { input_set_rumble(on); }));
    rows(controls).push_back(check("Pause When Unfocused", "pause-unfocused", [] { return host::prefs().pause_unfocused; },
                                   [](bool on) { host::prefs().pause_unfocused = on; }));
    rows(controls).push_back(check("Controller Pictures", "pad-art", [] { return pad_art_on() != 0; }, [](bool on) { pad_art_set(on); }));
    Row twin = check("Twin-Stick", "twin-stick", [] { return port_twin_get() != 0; }, [](bool on) { port_twin_set(on); });
    twin.offered = [] { return port_twin_available() != 0; };
    rows(controls).push_back(twin);
    bind_page(page("Controller Buttons", controls)), key_page(page("Keyboard and Mouse Keys", controls)), mouse_page(page("Mouse", controls));
    Row load = check("Auto-Load Save", "auto-load", [] { return autoload_get() != 0; }, [](bool on) { autoload_set(on); });
    load.offered = [] { return autoload_available() && !host::online_locked(); };
    rows(game).push_back(load);
    for (unsigned i = 0; i < n; i++) { // what has no place above
        if (g_placed[i] || e[i].tag || !e[i].setting || (e[i].kind != PORT_MENU_CHECK && e[i].kind != PORT_MENU_CHOICE)) continue;
        std::string m = e[i].menu;
        rows(m == "Display" ? graphics : m == "Audio" ? audio : m == "Input" ? controls : m == "Cheats" ? cheats : game).push_back(extra(i, nullptr, nullptr));
    }
}

Row *row_at(int page, int row) // the row-th one offered now
{
    build();
    if (page < 0 || page >= static_cast<int>(g_pages.size())) return nullptr;
    for (Row &r : rows(page))
        if ((!r.offered || r.offered()) && !row--) return &r;
    return nullptr;
}

} // namespace

extern "C" const char *port_settings_title(int page)
{
    build();
    return page >= 0 && page < static_cast<int>(g_pages.size()) ? g_pages[static_cast<size_t>(page)].title.c_str() : "";
}
extern "C" int port_settings_parent(int page) { return build(), page > 0 && page < static_cast<int>(g_pages.size()) ? g_pages[static_cast<size_t>(page)].parent : -1; }
extern "C" int port_settings_count(int page)
{
    int n = 0;
    while (row_at(page, n)) n++;
    return n;
}

extern "C" int port_settings_row(int page, int row, PortSettingsRow *out)
{
    const Row *r = row_at(page, row);
    if (!r) return 0;
    std::snprintf(out->name, sizeof out->name, "%s", r->name.c_str());
    std::snprintf(out->value, sizeof out->value, "%s", r->value ? r->value().c_str() : "");
    out->kind = r->page >= 0 ? PORT_ROW_PAGE : r->value ? PORT_ROW_VALUE : PORT_ROW_ACTION;
    out->page = r->page;
    return 1;
}

int host::settings_step_now(int page, int row, int by) // settings_ask.cpp: on the thread that makes the changes
{
    const Row *r = row_at(page, row);
    if (!r || !r->step) return 0;
    std::string was = r->value ? r->value() : std::string();
    r->step(by);
    return !r->value || r->value() != was;
}

bool host::settings_unwritten() { return host::resolution_waiting() || !g_keep.empty(); }
void host::settings_rest_now()
{
    host::resolution_apply();
    for (const auto &k : g_keep) {
        game_log_line("settings: %s = %s", k.first.c_str(), k.second.c_str());
        host::settings_set(k.first, k.second);
    }
    g_keep.clear();
}

extern "C" void port_settings_log(void)
{
    static bool done;
    PortSettingsRow r;
    if (done) return;
    done = true, build();
    for (int p = 0; p < static_cast<int>(g_pages.size()); p++) {
        std::string s;
        for (int i = 0; port_settings_row(p, i, &r); i++) s += std::string(i ? " | " : "") + r.name + (r.value[0] ? " = " : "") + r.value;
        port_log("settings page %d, %s (from %d): %s\n", p, port_settings_title(p), port_settings_parent(p), s.c_str());
    }
}

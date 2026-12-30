/* A controller for the launcher: the d-pad or the left stick moves, the lower face button chooses, the right one goes back, the left one saves,
 * the shoulders change the page and Start plays. Read through the SDL3.dll beside the game, loaded when the launcher starts, so every
 * controller the game knows works here too: Xbox, DualSense, Switch, Flydigi, and a joystick SDL has no layout for, with the buttons where
 * port/base/input.c has them. Without that file the launcher has the keyboard and the mouse.
 *
 * SDL's own header is not needed to build this: the few calls and numbers used are written out below (SDL 3's, which it keeps as they are).
 * Nearest existing: DecompPipeline port/base/input.c - the running game's controllers; it stands on the base's window and settings. */
#include "launcher.h"
#include "hid_silent.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

typedef struct SDL_Gamepad SDL_Gamepad;
typedef struct SDL_Joystick SDL_Joystick;
typedef struct VirtualDesc {   /* SDL_VirtualJoystickDesc, for the check */
    uint32_t version;
    uint16_t type, padding, vendor_id, product_id, naxes, nbuttons, nballs, nhats, ntouchpads, nsensors, padding2[2];
    uint32_t button_mask, axis_mask;
    const char *name;
    const void *touchpads, *sensors;
    void *userdata, *update, *set_index, *rumble, *rumble_triggers, *set_led, *send_effect, *set_sensors, *cleanup;
} VirtualDesc;
#define CALLS(X) \
    X(bool, SetHint, (const char *, const char *)) X(bool, InitSubSystem, (uint32_t)) X(void, Quit, (void)) X(void, UpdateJoysticks, (void)) X(void, UpdateGamepads, (void)) \
    X(uint32_t *, GetJoysticks, (int *)) X(void, free, (void *)) X(bool, IsGamepad, (uint32_t)) X(bool, IsJoystickVirtual, (uint32_t)) \
    X(SDL_Gamepad *, OpenGamepad, (uint32_t)) X(void, CloseGamepad, (SDL_Gamepad *)) X(bool, GamepadConnected, (SDL_Gamepad *)) \
    X(bool, GetGamepadButton, (SDL_Gamepad *, int)) X(int16_t, GetGamepadAxis, (SDL_Gamepad *, int)) X(int, GetGamepadType, (SDL_Gamepad *)) \
    X(const char *, GetGamepadName, (SDL_Gamepad *)) X(SDL_Joystick *, OpenJoystick, (uint32_t)) X(void, CloseJoystick, (SDL_Joystick *)) \
    X(bool, JoystickConnected, (SDL_Joystick *)) X(bool, GetJoystickButton, (SDL_Joystick *, int)) X(int16_t, GetJoystickAxis, (SDL_Joystick *, int)) \
    X(uint8_t, GetJoystickHat, (SDL_Joystick *, int)) X(int, GetNumJoystickButtons, (SDL_Joystick *)) X(int, GetNumJoystickAxes, (SDL_Joystick *)) \
    X(int, GetNumJoystickHats, (SDL_Joystick *)) X(const char *, GetJoystickName, (SDL_Joystick *)) X(void, FlushEvents, (uint32_t, uint32_t)) \
    X(uint32_t, AttachVirtualJoystick, (const VirtualDesc *)) X(bool, DetachVirtualJoystick, (uint32_t)) \
    X(bool, SetJoystickVirtualButton, (SDL_Joystick *, int, bool)) X(bool, SetJoystickVirtualAxis, (SDL_Joystick *, int, int16_t)) \
    X(bool, SetJoystickVirtualHat, (SDL_Joystick *, int, uint8_t))
#define X(result, name, args) result(*name) args;
static struct { CALLS(X) } sdl;
#undef X
enum { INIT_GAMEPAD = 0x2000 };
enum { SOUTH, EAST, WEST, NORTH, BACK, GUIDE, START, LSTICK, RSTICK, LSHOULDER, RSHOULDER, DPAD_UP, DPAD_DOWN, DPAD_LEFT, DPAD_RIGHT };

enum { MAX_PADS = 8, LOOK_EVERY = 60, HOLD_MS = 380, AGAIN_MS = 85, STICK_ON = 18000, STICK_OFF = 12000 };
typedef struct Pad {
    uint32_t id;
    SDL_Gamepad *pad;
    SDL_Joystick *joy;
    unsigned was, waiting;   /* the actions held at the last look, as bits; those to be let go before they count */
} Pad;
static HMODULE s_dll;
static Pad s_pad[MAX_PADS];
static int s_pads, s_used, s_virtual_only;
static unsigned s_looks;
static int s_held_act, s_repeats;
static uint64_t s_next;

int pad_open(int virtual_only)
{
    wchar_t path[MAX_PATH];
    game_file(L"SDL3.dll", path, MAX_PATH);
    if (!s_dll) s_dll = LoadLibraryExW(path, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!s_dll) return 0;
#define X(result, name, args) if (!(*(FARPROC *)&sdl.name = GetProcAddress(s_dll, "SDL_" #name))) return pad_close(), 0;
    CALLS(X)
#undef X
    s_virtual_only = virtual_only;
    sdl.SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");   /* there is no SDL window: the caller says when to listen */
    sdl.SetHint("SDL_JOYSTICK_THREAD", "1");                    /* one plugged in later is found without one */
    if (virtual_only) {   /* a check: nobody's real controller is opened */
        static const char *const off[] = {"SDL_JOYSTICK_HIDAPI", "SDL_XINPUT_ENABLED", "SDL_JOYSTICK_DIRECTINPUT", "SDL_JOYSTICK_RAWINPUT", "SDL_JOYSTICK_WGI", "SDL_JOYSTICK_GAMEINPUT"};
        for (size_t i = 0; i < sizeof off / sizeof off[0]; i++) sdl.SetHint(off[i], "0");
    }
    else if (!hid_silent_check()) sdl.SetHint("SDL_JOYSTICK_DIRECTINPUT", "0");   /* it would hold the window for a device that does not answer */
    if (!sdl.InitSubSystem(INIT_GAMEPAD)) return pad_close(), 0;
    return 1;
}

void pad_close(void)
{
    for (int i = 0; i < s_pads; i++) {
        if (s_pad[i].pad) sdl.CloseGamepad(s_pad[i].pad);
        else if (s_pad[i].joy) sdl.CloseJoystick(s_pad[i].joy);
    }
    s_pads = 0;
    if (s_dll && sdl.Quit) sdl.Quit();
    if (s_dll) FreeLibrary(s_dll);
    s_dll = NULL;
    memset(&sdl, 0, sizeof sdl);
}

static void look(void)   /* the ones gone dropped, the new ones opened */
{
    int n = 0;
    uint32_t *ids;
    for (int i = 0; i < s_pads;) {
        Pad *p = &s_pad[i];
        if (p->pad ? sdl.GamepadConnected(p->pad) : sdl.JoystickConnected(p->joy)) { i++; continue; }
        if (p->pad) sdl.CloseGamepad(p->pad);
        else sdl.CloseJoystick(p->joy);
        *p = s_pad[--s_pads];
        s_used = 0;
    }
    if (s_looks++ % LOOK_EVERY) return;
    ids = sdl.GetJoysticks(&n);
    for (int i = 0; ids && i < n && s_pads < MAX_PADS; i++) {
        Pad *p = &s_pad[s_pads];
        int known = 0;
        for (int k = 0; k < s_pads; k++) known |= s_pad[k].id == ids[i];
        if (known || (s_virtual_only && !sdl.IsJoystickVirtual(ids[i]))) continue;
        memset(p, 0, sizeof *p);
        p->id = ids[i], p->waiting = ~0u;   /* what is held as it is found is not a press */
        if (sdl.IsGamepad(ids[i])) p->pad = sdl.OpenGamepad(ids[i]);
        if (!p->pad) p->joy = sdl.OpenJoystick(ids[i]);
        if (p->pad || p->joy) s_pads++;
    }
    if (ids) sdl.free(ids);
}

static unsigned act(int a) { return 1u << a; }
static unsigned stick(int x, int y, unsigned was)   /* the direction it is pushed most, with a little to spare before it lets go */
{
    int across = abs(x) > abs(y), v = across ? x : y;
    unsigned a = across ? act(v > 0 ? ACT_RIGHT : ACT_LEFT) : act(v > 0 ? ACT_DOWN : ACT_UP);
    return abs(v) > (was & a ? STICK_OFF : STICK_ON) ? a : 0u;
}
static unsigned held_now(const Pad *p)
{
    unsigned h = 0;
    if (p->pad) {
        static const struct { int button, act; } k[] = {{SOUTH, ACT_OK}, {EAST, ACT_BACK}, {WEST, ACT_SAVE}, {START, ACT_PLAY}, {LSHOULDER, ACT_PREV_PAGE}, {RSHOULDER, ACT_NEXT_PAGE},
                                                        {DPAD_UP, ACT_UP}, {DPAD_DOWN, ACT_DOWN}, {DPAD_LEFT, ACT_LEFT}, {DPAD_RIGHT, ACT_RIGHT}};
        for (size_t i = 0; i < sizeof k / sizeof k[0]; i++)
            if (sdl.GetGamepadButton(p->pad, k[i].button)) h |= act(k[i].act);
        return h | stick(sdl.GetGamepadAxis(p->pad, 0), sdl.GetGamepadAxis(p->pad, 1), p->was);
    }
    {
        static const int face[] = {ACT_OK, ACT_BACK, ACT_SAVE, ACT_NONE, ACT_PREV_PAGE, ACT_NEXT_PAGE};
        int n = sdl.GetNumJoystickButtons(p->joy), start = n >= 10 ? 9 : 7;
        for (int i = 0; i < 6 && i < n; i++)
            if (face[i] && sdl.GetJoystickButton(p->joy, i)) h |= act(face[i]);
        if (start < n && sdl.GetJoystickButton(p->joy, start)) h |= act(ACT_PLAY);
        if (sdl.GetNumJoystickHats(p->joy) > 0) {
            uint8_t hat = sdl.GetJoystickHat(p->joy, 0);
            h |= (hat & 1 ? act(ACT_UP) : 0) | (hat & 2 ? act(ACT_RIGHT) : 0) | (hat & 4 ? act(ACT_DOWN) : 0) | (hat & 8 ? act(ACT_LEFT) : 0);
        }
        if (sdl.GetNumJoystickAxes(p->joy) >= 2) h |= stick(sdl.GetJoystickAxis(p->joy, 0), sdl.GetJoystickAxis(p->joy, 1), p->was);
        return h;
    }
}

int pad_poll(int listen, int *repeats)
{
    static const unsigned moves = 1u << ACT_UP | 1u << ACT_DOWN | 1u << ACT_LEFT | 1u << ACT_RIGHT;
    uint64_t now = GetTickCount64();
    unsigned all = 0;
    int got = ACT_NONE;
    *repeats = 0;
    if (!s_dll) return ACT_NONE;
    sdl.UpdateJoysticks(), sdl.UpdateGamepads();
    sdl.FlushEvents(0, 0xffffu);   /* the queue nobody reads */
    look();
    for (int i = 0; i < s_pads; i++) {
        Pad *p = &s_pad[i];
        unsigned h = held_now(p), fresh;
        if (!listen) p->waiting = ~0u;   /* what is held when the window comes back is not a press */
        p->waiting &= h;
        fresh = h & ~p->was & ~p->waiting;
        p->was = h;
        h &= ~p->waiting;
        if (listen) all |= h;
        for (int a = 1; a < ACT_COUNT && listen && !got; a++)
            if (fresh >> a & 1u) got = a, s_used = i;
        if (got && fresh & ~act(got)) p->was &= ~(fresh & ~act(got));   /* two at once: the other at the next look */
    }
    if (got) {
        s_held_act = moves >> got & 1u ? got : ACT_NONE, s_repeats = 0, s_next = now + HOLD_MS;
        return got;
    }
    if (s_held_act && !(all >> s_held_act & 1u)) s_held_act = ACT_NONE;
    if (!s_held_act || now < s_next) return ACT_NONE;
    s_next = now + (s_repeats > 15 ? AGAIN_MS / 3 : AGAIN_MS);
    *repeats = ++s_repeats;
    return s_held_act;
}

const char *pad_name(void)
{
    const char *n = NULL;
    if (s_dll && s_used < s_pads) n = s_pad[s_used].pad ? sdl.GetGamepadName(s_pad[s_used].pad) : sdl.GetJoystickName(s_pad[s_used].joy);
    return n ? n : "";
}

int pad_signs(void)
{
    int t = s_dll && s_used < s_pads && s_pad[s_used].pad ? sdl.GetGamepadType(s_pad[s_used].pad) : 0;
    return t >= 4 && t <= 6 ? PAD_PLAYSTATION : PAD_XBOX;   /* SDL_GAMEPAD_TYPE_PS3, PS4, PS5 */
}

/* A virtual controller with a layout and a joystick without one, pressed: the actions that come of it */
static int next_act(int listen)
{
    int r;
    return pad_poll(listen, &r);
}
int pad_selftest(FILE *o)
{
    VirtualDesc d;
    uint32_t id[2];
    SDL_Joystick *j[2];
    int bad = 0, r, n = 0;
    uint64_t t0;
    if (!pad_open(1)) return fprintf(o, "FAULT: SDL3.dll beside the game does not load\n"), 1;
    memset(&d, 0, sizeof d);
    d.version = sizeof d, d.name = "Launcher check gamepad", d.type = 1, d.naxes = 6, d.nbuttons = 15;   /* SDL_JOYSTICK_TYPE_GAMEPAD */
    id[0] = sdl.AttachVirtualJoystick(&d);
    d.name = "Launcher check joystick", d.type = 0, d.naxes = 2, d.nbuttons = 10, d.nhats = 1;
    id[1] = sdl.AttachVirtualJoystick(&d);
    j[0] = sdl.OpenJoystick(id[0]), j[1] = sdl.OpenJoystick(id[1]);
    if (!id[0] || !id[1] || !j[0] || !j[1]) return fprintf(o, "FAULT: no virtual controllers\n"), pad_close(), 1;
    next_act(1);
    if (s_pads != 2) bad++, fprintf(o, "FAULT: %d controllers found, not 2\n", s_pads);
    if (s_pads == 2 && (!s_pad[0].pad || s_pad[1].pad)) bad++, fprintf(o, "FAULT: the gamepad and the joystick are not told apart\n");
#define WANT(what, a) do { int g_ = (what); n++; if (g_ != (a)) bad++, fprintf(o, "FAULT: line %d: %s, not %s\n", __LINE__, k_act_name[g_], k_act_name[a]); } while (0)
#define PRESS(which, button, a) do { sdl.SetJoystickVirtualButton(j[which], button, true); WANT(next_act(1), a); \
                                     sdl.SetJoystickVirtualButton(j[which], button, false); WANT(next_act(1), ACT_NONE); } while (0)
    PRESS(0, SOUTH, ACT_OK); PRESS(0, EAST, ACT_BACK); PRESS(0, WEST, ACT_SAVE); PRESS(0, START, ACT_PLAY);
    PRESS(0, LSHOULDER, ACT_PREV_PAGE); PRESS(0, RSHOULDER, ACT_NEXT_PAGE); PRESS(0, NORTH, ACT_NONE);
    PRESS(0, DPAD_UP, ACT_UP); PRESS(0, DPAD_DOWN, ACT_DOWN); PRESS(0, DPAD_LEFT, ACT_LEFT); PRESS(0, DPAD_RIGHT, ACT_RIGHT);
    PRESS(1, 0, ACT_OK); PRESS(1, 1, ACT_BACK); PRESS(1, 9, ACT_PLAY); PRESS(1, 4, ACT_PREV_PAGE);
    sdl.SetJoystickVirtualHat(j[1], 0, 4); WANT(next_act(1), ACT_DOWN);
    sdl.SetJoystickVirtualHat(j[1], 0, 0); WANT(next_act(1), ACT_NONE);
    sdl.SetJoystickVirtualAxis(j[0], 1, -30000); WANT(next_act(1), ACT_UP);
    sdl.SetJoystickVirtualAxis(j[0], 1, -15000); WANT(next_act(1), ACT_NONE);   /* wavering is not a second press */
    sdl.SetJoystickVirtualAxis(j[0], 1, -30000); WANT(next_act(1), ACT_NONE);
    sdl.SetJoystickVirtualAxis(j[0], 1, 0); WANT(next_act(1), ACT_NONE);
    sdl.SetJoystickVirtualButton(j[0], SOUTH, true); WANT(next_act(0), ACT_NONE);   /* pressed while another window is in front: nothing, */
    WANT(next_act(1), ACT_NONE);                                                     /* nor when it comes back still held */
    sdl.SetJoystickVirtualButton(j[0], SOUTH, false); WANT(next_act(1), ACT_NONE);
    PRESS(0, SOUTH, ACT_OK);
    sdl.SetJoystickVirtualButton(j[0], DPAD_DOWN, true); WANT(next_act(1), ACT_DOWN);   /* held: again after 0.4 s, then 12 a second */
    for (t0 = GetTickCount64(), n = 0; GetTickCount64() - t0 < 1000; Sleep(5)) n += pad_poll(1, &r) == ACT_DOWN;
    if (n < 5 || n > 9) bad++, fprintf(o, "FAULT: held for a second it came again %d times\n", n);
    sdl.CloseJoystick(j[0]), sdl.CloseJoystick(j[1]);
    sdl.DetachVirtualJoystick(id[0]), sdl.DetachVirtualJoystick(id[1]);
    WANT(next_act(1), ACT_NONE);
    if (s_pads) bad++, fprintf(o, "FAULT: %d still there after they were unplugged\n", s_pads);
    fprintf(o, "controller: a virtual gamepad and a joystick with no layout, each button, the stick, holding (%d a second), another window in front, unplugging\n", n);
    pad_close();
    return bad;
}

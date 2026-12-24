/* haptics.c's way to the controllers with more than two motors: RenHDrum's bridge (third_party/renhdrum, its README says what and whose), compiled in
 * here, and the three functions it asks of its host. It looks for renhdrum.dll beside the exe when the first controller is used; without it, or for a
 * controller it does not know, hd_attach says no and haptics.c uses SDL's motors.
 *
 * Nearest existing: input_device.c - SDL's own rumble: two strengths, no triggers and no haptics. */
#include <stdarg.h>
#include <stdio.h>
#include <SDL3/SDL.h>
#include "haptics.h"
#if defined(_WIN32)
#pragma warning(push, 0)
#include "third_party/renhdrum/renhdrum_recomp_bridge.c"
#pragma warning(pop)

void hos_log(const char *fmt, ...)
{
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    port_log("%s\n", line);
}
int64_t hos_now_ns(void) { return (int64_t)SDL_GetTicksNS(); }
int hos_sdl_init(uint32_t subsystems) { return SDL_InitSubSystem(subsystems) ? 0 : -1; }

static int s_on;

int hd_attach(void *pad)
{
    if (!rh_load()) {
        static int said;
        if (!said) said = 1, port_log("haptics: SDL's motors for every controller (%s)\n", rh_status_line());
        return 0;
    }
    s_on = 1;
    rh_fx_enable(1);
    rh_attach(pad);
    if (!rh_pad_is_claimed(pad)) return 0;
    port_log("haptics: RenHDrum drives \"%s\" (%s)\n", SDL_GetGamepadName(pad), rh_status_line());
    return 1;
}

void hd_detach(void *pad) { if (s_on) rh_detach(pad); }
int hd_drives(void *pad) { return s_on && rh_pad_is_claimed(pad); }

/* The heavy motor is a low note mostly in the left hand, the light one a high note mostly in the right: what an Xbox pad's two motors feel like */
void hd_motors(void *pad, float low, float high)
{
    if (!s_on) return;
    rh_vibration_for(pad, 0, low, 60.0f, high * 0.35f, 180.0f);
    rh_vibration_for(pad, 1, low * 0.35f, 60.0f, high, 180.0f);
}

void hd_event(int kind, float strength, float pan) { if (s_on) rh_fx_play((uint32_t)kind, strength, pan); }

void hd_trigger(int side, int effect, float level)
{
    static const uint8_t preset[] = {RENHDRUM_TRIG_OFF, RENHDRUM_TRIG_CRISP_SHOT, RENHDRUM_TRIG_AUTO_FIRE, RENHDRUM_TRIG_TENSION, RENHDRUM_TRIG_ENGINE_ROUGH};
    if (s_on) rh_trigger_preset(side, preset[effect], level);
}

void hd_trigger_strength(int step) { if (s_on) rh_option_set("dualsense_trigger_strength", step); }

void hd_quiet(int on) { if (s_on) rh_fx_state(on ? RENHDRUM_FX_STATE_HARD_MUTE | RENHDRUM_FX_STATE_SUSPEND : 0u); }

void hd_close(void)
{
    if (s_on) s_on = 0, rh_shutdown();
}
#else
int hd_attach(void *pad) { (void)pad; return 0; }
void hd_detach(void *pad) { (void)pad; }
int hd_drives(void *pad) { (void)pad; return 0; }
void hd_motors(void *pad, float low, float high) { (void)pad, (void)low, (void)high; }
void hd_event(int kind, float strength, float pan) { (void)kind, (void)strength, (void)pan; }
void hd_trigger(int side, int effect, float level) { (void)side, (void)effect, (void)level; }
void hd_trigger_strength(int step) { (void)step; }
void hd_quiet(int on) { (void)on; }
void hd_close(void) {}
#endif

/* PAC-MAN and the Ghostly Adventures 2: shooting with the triggers in the flying levels (Spiral Chopper, Cyli Skies, Lemon Rocket), where the game has
 * only X: a press shoots, held it charges, let go it shoots the big one. The user, 2026-12-23: "allow shooting with triggers. ... Make sure things
 * like the shooting levels allow using the triggers to shoot and have some trigger resistance and pulsating vibrations". The game reads neither
 * trigger there (each tried alone, 2026-12-23), so:
 * - RT shoots for as long as it is held: X pressed and let go 7.5 times a second of the game's time.
 * - LT is X held: it charges, and let go it shoots the big one.
 * Both also have a feel (base/haptics.c): RT breaks like a gun's trigger and kicks while it shoots, LT gets harder the further it is pulled and shakes
 * harder as the shot charges. X and the rest work as always. The option "trigger-shoot" (Input menu, PC Settings > Controls), on in a play run.
 * What is pressed comes only from the recorded pads and the game's own clock, so a session's replay presses the same.
 * Flying is known from the script of the vehicle the player steers: it sets the reach beside its path on every update (xb_native_pm.c flight_reach).
 * Nearest existing: base/input_bind.c - one button for another, always; this holds only in the air and repeats. */
#include <string.h>
#include "xb.h"
#include "base.h"
#include "console.h"
#include "haptics.h"

enum { STEP = 0x824d330cu,   /* the frame's step of the game's time, 600 a second */
       X_BUTTON = 0x4000u, PULLED = 100, LET_GO = 70, SHOT = 80, CHARGES = 240, CHARGED = 900, KICK_REST = 2900 };

static u32 s_flying;   /* the last frame the vehicle's script ran, and 1 */

void pm_flying(u32 entity);
void pm_flying(u32 entity)   /* xb_native_pm.c: the entity whose reach was set */
{
    static const char who[] = "CHAR_CF_";
    unsigned i;
    for (i = 0; who[i]; i++)
        if (rd8(entity + 8u + i) != (u8)who[i]) return;
    s_flying = xb_frame_number() + 1u;
}

int pm_vibration(void);   /* xb_cheats_pm.c */
u32 xb_game_pad(u32 user, u32 lt, u32 rt);
u32 xb_game_pad(u32 user, u32 lt, u32 rt)   /* once a frame for each pad: the buttons to press beside what is held */
{
    static int at = -1, fire, charge;
    static u32 fire_t, charge_t;   /* the game's time since each was pulled */
    u32 step = rd32(STEP);
    if (user) return 0;
    if (at < 0) at = port_option_find("trigger-shoot");
    if (!s_flying || xb_frame_number() + 1u - s_flying > 12u || port_option_at(at) <= 0) {
        fire = charge = 0;
        return 0;
    }
    fire_t = fire ? fire_t + step : 0u, charge_t = charge ? charge_t + step : 0u;
    fire = rt >= (fire ? LET_GO : PULLED), charge = lt >= (charge ? LET_GO : PULLED);
    if (!pm_vibration()) return charge || (fire && fire_t % SHOT < SHOT / 2u) ? X_BUTTON : 0u;
    /* a trigger's kick stops after 5 seconds by itself (RenHDrum's own limit), so it rests a moment before that and goes on */
    if (fire) port_haptic_trigger(1, fire_t % 3000u < KICK_REST ? TRIGGER_FIRING : TRIGGER_FREE, 0.9f);
    else port_haptic_trigger(1, TRIGGER_SHOT, 0.9f);
    if (charge && charge_t > CHARGES) {
        f32 l = (f32)(charge_t - CHARGES) / (f32)(CHARGED - CHARGES);
        port_haptic_trigger(0, TRIGGER_CHARGE, 0.3f + 0.7f * (l > 1.0f ? 1.0f : l));
    } else port_haptic_trigger(0, TRIGGER_DRAW, 0.8f);
    return charge || (fire && fire_t % SHOT < SHOT / 2u) ? X_BUTTON : 0u;
}

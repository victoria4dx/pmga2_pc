/* haptics.c: what a game makes the player's hands feel, on whatever the controller has. */
#ifndef HAPTICS_H
#define HAPTICS_H
#include "base.h"
#ifdef __cplusplus
extern "C" {
#endif

/* ---- for a game or a kit; any thread ---- */
/* Things felt once. The numbers are RenHDrum's (RENHDRUM_FX_*). */
enum { HAPTIC_THUD, HAPTIC_TAP, HAPTIC_DOUBLE_TAP, HAPTIC_HIT_TAKEN, HAPTIC_HIT_DEALT, HAPTIC_SWEEP, HAPTIC_SLAM, HAPTIC_LAND, HAPTIC_STEP_LIGHT,
       HAPTIC_STEP_HEAVY, HAPTIC_GRIT, HAPTIC_CHAIN_PULL, HAPTIC_SNAP, HAPTIC_DRY, HAPTIC_PICKUP, HAPTIC_FANFARE, HAPTIC_HEAL, HAPTIC_HEARTBEAT,
       HAPTIC_SPLASH, HAPTIC_RUMBLE_DEEP, HAPTIC_SHIMMER, HAPTIC_CRACK, HAPTIC_COLLAPSE, HAPTIC_BUZZ, HAPTIC_LAND_SOFT, HAPTIC_KINDS };
void port_haptic(int kind, float strength, float pan);  /* strength 0..1; pan -1 the left hand .. 1 the right */
/* What a trigger of player 1's does while this is said at least every quarter second; it is let go by itself after that */
enum { TRIGGER_FREE, TRIGGER_SHOT,  /* a pull with a break in it, as a gun's */
       TRIGGER_FIRING,              /* it kicks as an automatic's */
       TRIGGER_DRAW,                /* harder the further it is pulled */
       TRIGGER_CHARGE };            /* it shakes, harder with the level */
void port_haptic_trigger(int side, int effect, float level);  /* side 0 left, 1 right; level 0..1 */
/* A player's two motors as a console drives them: low the heavy one (left), high the light one (right), 0..65535 for ms; 0 stops */
void host_pad_motors(u32 player, u32 low, u32 high, u32 ms);

/* ---- for the base ---- */
void haptics_tick(int quiet);      /* once a frame, on the thread that reads the pads; quiet: a menu has the controller, or the window is not in front */
void haptics_used(u32 device);     /* player 1 pressed something on this SDL device */
void haptics_closing(void *pad);   /* this SDL_Gamepad is about to be closed */
void haptics_close(void);          /* the run ends (a kit's port_exit): every motor and trigger is let go; an Apex 5 keeps its last effect else */

/* ---- haptics_renhdrum.c: the controllers RenHDrum drives itself (nothing, without its DLL) ---- */
int hd_attach(void *pad);          /* 1: it drives this one */
void hd_detach(void *pad);
int hd_drives(void *pad);
void hd_motors(void *pad, float low, float high);  /* 0..1, every frame while not both 0, and once with both 0 */
void hd_event(int kind, float strength, float pan);
void hd_trigger(int side, int effect, float level);
void hd_trigger_strength(int step);  /* 0..3: 25, 50, 75, 100 % */
void hd_quiet(int on);
void hd_close(void);

#ifdef __cplusplus
}
#endif
#endif

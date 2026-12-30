/* hid_silent.c: is a USB device connected that does not answer? No other header needed: a launcher outside the kit uses it too. */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
/* Starts looking at the first call and never waits: -1 still looking, 1 every device answered, 0 one has not within a second. The answer stays. */
int hid_silent_check(void);
const char *hid_silent_who(void); /* the one that did not, "VID_2DC8&PID_520A"; "" none */
#ifdef __cplusplus
}
#endif

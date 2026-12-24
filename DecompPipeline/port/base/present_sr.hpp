// present_sr_find.cpp: the SR platform's libraries and the exports present_sr.cpp calls. The members of the weaver's class take the object first.
// Nearest existing: present.h - C, and shared by every file of the presenting; these are the SR platform's own types.
#pragma once
#include <windows.h>
#include <d3d11.h>

struct SrPlatform {
    void *(*new_context)();
    void (*init_context)(void *);
    void (*delete_context)(void *);
    void *(*new_hint)(void *);
    void (*lens_on)(void *);
    void (*lens_off)(void *);
    void *(*weaver_make)(void *self, void *context, ID3D11Device *, ID3D11DeviceContext *, unsigned, unsigned, HWND);
    void (*weaver_free)(void *self);
    void (*weaver_input)(void *self, ID3D11ShaderResourceView *);
    void (*weaver_weave)(void *self, unsigned, unsigned);
    // these may be missing from another version: null
    void (*set_srgb)(void *self, bool read, bool write);
    void (*set_late)(void *self, bool);
    bool (*get_late)(const void *self);
    void (*set_act)(void *self, int);   // 0 off, 1 static, 2 dynamic
    int (*get_act)(const void *self);
    void (*set_contrast)(void *self, float);
    float (*get_contrast)(const void *self);
    float (*get_static)(const void *self);
    float (*get_dynamic)(const void *self);
    unsigned long long (*get_latency)(void *self);
};

// the platform, found and loaded the first time; null (logged once) without one
SrPlatform *sr_platform();

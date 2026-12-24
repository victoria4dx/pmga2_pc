// Finds and loads the SR platform for present_sr.cpp: the display's own software, never part of a port.
//
// Leia's own folder comes first: it is kept up to date, while a maker's folder may hold an older copy of the same platform. Program Files before PATH, for
// the same reason (a maker's installer puts its own folder there). The version found is logged: they differ by maker (Acer 1.34.10, Samsung 1.36.4).
//
// Nearest existing: present_sr.cpp, which calls what is found here - a file of its own for the 400-line cap.
#include <windows.h>
#include <stdio.h>
#include <wchar.h>
#include "present.h"
#include "present_sr.hpp"
#include "host.h"
#pragma comment(lib, "version.lib")

#if defined(_M_X64)
namespace {

bool has_core(const wchar_t *dir)
{
    wchar_t p[MAX_PATH];
    if (!dir || !*dir || swprintf(p, MAX_PATH, L"%ls\\SimulatedRealityCore.dll", dir) < 0) return false;
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

// the platform's bin folder: its usual places, else an entry of PATH that holds it
bool find_dir(wchar_t *out)
{
    static wchar_t path[32768];
    wchar_t pf[MAX_PATH];
    if (!GetEnvironmentVariableW(L"ProgramFiles", pf, MAX_PATH)) wcscpy_s(pf, MAX_PATH, L"C:\\Program Files");
    const wchar_t *known[] = {L"%ls\\LeiaSR\\Platform\\bin", L"%ls\\Acer\\SpatialLabs\\Platform\\bin", L"%ls\\Samsung\\Odyssey3D\\Platform\\bin",
                              L"%ls\\Leia\\LeiaSR Platform\\bin", L"%ls\\Simulated Reality\\Platform\\bin"};
    for (const wchar_t *k : known) {
        wchar_t d[MAX_PATH];
        if (swprintf(d, MAX_PATH, k, pf) >= 0 && has_core(d)) return wcscpy_s(out, MAX_PATH, d) == 0;
    }
    DWORD n = GetEnvironmentVariableW(L"PATH", path, 32768);
    for (wchar_t *ctx = nullptr, *e = n && n < 32768 ? wcstok_s(path, L";", &ctx) : nullptr; e; e = wcstok_s(nullptr, L";", &ctx)) {
        size_t len = wcslen(e);
        while (len && (e[len - 1] == L'\\' || e[len - 1] == L'/')) e[--len] = 0;
        if (len < MAX_PATH && has_core(e)) return wcscpy_s(out, MAX_PATH, e) == 0;
    }
    return false;
}

HMODULE load(const wchar_t *dir, const wchar_t *name)
{
    wchar_t p[MAX_PATH];
    if (swprintf(p, MAX_PATH, L"%ls\\%ls", dir, name) < 0) return nullptr;
    return LoadLibraryExW(p, nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
}

template <class F> bool sym(HMODULE m, const char *name, F &f, bool needed = true)
{
    f = m ? reinterpret_cast<F>(GetProcAddress(m, name)) : nullptr;
    if (!f && needed) port_log("gfx: Leia SR: %s not found in the SR platform\n", name);
    return f != nullptr;
}

void version_of(HMODULE m, char *out, size_t n)
{
    wchar_t p[MAX_PATH];
    static unsigned char buf[8192];
    VS_FIXEDFILEINFO *f = nullptr;
    UINT len = 0;
    DWORD size = GetModuleFileNameW(m, p, MAX_PATH) ? GetFileVersionInfoSizeW(p, nullptr) : 0;
    snprintf(out, n, "of an unknown version");
    if (size && size <= sizeof buf && GetFileVersionInfoW(p, 0, sizeof buf, buf) && VerQueryValueW(buf, L"\\", reinterpret_cast<void **>(&f), &len) && f)
        snprintf(out, n, "%u.%u.%u.%u", HIWORD(f->dwFileVersionMS), LOWORD(f->dwFileVersionMS), HIWORD(f->dwFileVersionLS), LOWORD(f->dwFileVersionLS));
}

bool load_all(SrPlatform &s)
{
    wchar_t dir[MAX_PATH];
    char version[64];
    if (!find_dir(dir)) {
        port_log("gfx: Leia SR: no SR platform found (SimulatedRealityCore.dll in Program Files or on PATH): 3D output stays side by side\n");
        return false;
    }
    HMODULE core = load(dir, L"SimulatedRealityCore.dll"), displays = load(dir, L"SimulatedRealityDisplays.dll"), dx = load(dir, L"SimulatedRealityDirectX.dll");
    if (!core || !displays || !dx) {
        port_log("gfx: Leia SR: the SR platform in %ls did not load (error %lu): 3D output stays side by side\n", dir, GetLastError());
        return false;
    }
    bool ok = sym(core, "newSRContext", s.new_context) & sym(core, "initializeSRContext", s.init_context) & sym(core, "deleteSRContext", s.delete_context) &
              sym(displays, "createSwitchableLensHint", s.new_hint) & sym(displays, "lensEnableHint", s.lens_on) & sym(displays, "lensDisableHint", s.lens_off) &
              sym(dx, "??0PredictingDX11Weaver@SR@@QEAA@AEAVSRContext@1@PEAUID3D11Device@@PEAUID3D11DeviceContext@@IIPEAUHWND__@@@Z", s.weaver_make) &
              sym(dx, "??1PredictingDX11Weaver@SR@@QEAA@XZ", s.weaver_free) &
              sym(dx, "?setInputFrameBuffer@DX11WeaverBase@SR@@QEAAXPEAUID3D11ShaderResourceView@@@Z", s.weaver_input) &
              sym(dx, "?weave@DX11WeaverBase@SR@@QEAAXII@Z", s.weaver_weave);
    sym(dx, "?setShaderSRGBConversion@DX11WeaverBase@SR@@QEAAX_N0@Z", s.set_srgb, false);
    sym(dx, "?enableLateLatching@DX11WeaverBase@SR@@QEAAX_N@Z", s.set_late, false);
    sym(dx, "?isLateLatchingEnabled@DX11WeaverBase@SR@@QEBA_NXZ", s.get_late, false);
    sym(dx, "?setACTMode@DX11WeaverBase@SR@@QEAAXW4WeaverACTMode@@@Z", s.set_act, false);
    sym(dx, "?getACTMode@DX11WeaverBase@SR@@QEBA?AW4WeaverACTMode@@XZ", s.get_act, false);
    sym(dx, "?setContrast@DX11WeaverBase@SR@@QEAAXM@Z", s.set_contrast, false);
    sym(dx, "?getContrast@DX11WeaverBase@SR@@QEBAMXZ", s.get_contrast, false);
    sym(dx, "?getCrosstalkStaticFactor@DX11WeaverBase@SR@@QEBAMXZ", s.get_static, false);
    sym(dx, "?getCrosstalkDynamicFactor@DX11WeaverBase@SR@@QEBAMXZ", s.get_dynamic, false);
    sym(dx, "?getLatency@PredictingDX11Weaver@SR@@QEAA_KXZ", s.get_latency, false);
    if (!ok) return false;
    version_of(core, version, sizeof version);
    port_log("gfx: Leia SR: the SR platform %s loaded from %ls\n", version, dir);
    return true;
}

} // namespace

SrPlatform *sr_platform()
{
    static SrPlatform s;
    static int state;   // 0 not tried, 1 loaded, 2 not there
    if (!state) state = load_all(s) ? 1 : 2;
    return state == 1 ? &s : nullptr;
}
#endif

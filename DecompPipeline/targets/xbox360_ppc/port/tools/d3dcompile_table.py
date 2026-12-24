"""d3dcompile_table.py: the bytecode of every HLSL text the kit compiles while the game runs, for the Linux build, where no compiler for it runs.

A small Windows program is made of the texts themselves, cut from the kit's sources, and of the game's edited shaders (xb_game.h's *_BLEND, XB_HDR_EDITS
over the texts in gen/shaders.c), put together as xb_gpu_draw.h make_edited and xb_gpu_hb.h make_hdr do. It asks Windows' own d3dcompiler_47.dll for
each and writes OUT/hlsl/<key>.bin; build_linux.py puts them in the program, base/linux/d3dcompile_lx.c finds them by the same key. A text missing here
is named in the Linux run's log ("hlsl: ... is not in this build's table").
Nearest existing: gen_xbox.py's xb_shader_dxbc step - the game's own shaders, whole texts in one table; these are the kit's and are cut from C.
"""
import re
import subprocess

ENTRIES = {   # file: (variable, [(entry, profile)...]); the DLSS texts are left out, as NVIDIA's library is Windows'
    "port/base/present_hdr.c": ("k_hlsl", ["vs_main vs_5_0", "ps_main ps_5_0"]),
    "port/base/present_edges.c": ("k_hlsl", ["vs_main vs_5_0", "ps_main ps_5_0"]),
    "port/base/present_cpu.c": ("k_hlsl", ["vs_main vs_5_0", "ps_main ps_5_0", "ps_panel ps_5_0"]),
    "port/base/present_overlay.c": ("k_hlsl", ["ps_over ps_5_0"]),
    "targets/xbox360_ppc/port/runtime/xb_gpu.c": ("blit_src", ["vs vs_5_0", "ps ps_5_0", "ramp ps_5_0", "rampx ps_5_0", "blitx ps_5_0", "scale ps_5_0", "zcopy ps_5_0", "zq vs_5_0", "flat ps_5_0"]),
    "targets/xbox360_ppc/port/runtime/xb_gpu_hb.h": ("hb_src", ["split ps_5_0", "one ps_5_0"]),
    "targets/xbox360_ppc/port/runtime/xb_gpu_msaa.h": ("ms_src", ["up ps_5_0", "zup ps_5_0", "zdown ps_5_0"]),
    "targets/xbox360_ppc/port/runtime/xb_gpu_autoconv.h": ("ac_src", ["main ps_5_0"]),
}

PROGRAM = r'''
#include <windows.h>
#include <d3dcompiler.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xb.h"
#include "xb_game.h"
typedef HRESULT (WINAPI *Compile)(LPCVOID, SIZE_T, LPCSTR, const D3D_SHADER_MACRO *, ID3DInclude *, LPCSTR, LPCSTR, UINT, UINT, ID3DBlob **, ID3DBlob **);
static Compile s_fn;
static int s_n, s_bad;
static unsigned long long fnv(unsigned long long h, const void *p, size_t n) { for (size_t i = 0; i < n; i++) h = (h ^ ((const unsigned char *)p)[i]) * 0x100000001b3ull; return h; }
static void one(const char *text, const char *entry, const char *target)
{
    ID3DBlob *code = 0, *err = 0;
    unsigned long long key = fnv(fnv(fnv(0xcbf29ce484222325ull, text, strlen(text)), entry, strlen(entry) + 1), target, strlen(target) + 1);
    char name[64];
    FILE *f;
    if (FAILED(s_fn(text, strlen(text), entry, 0, 0, entry, target, 0, 0, &code, &err))) { s_bad++, printf("%s: %s\n", entry, err ? (char *)err->lpVtbl->GetBufferPointer(err) : "failed"); return; }
    sprintf(name, "hlsl/%016llx.bin", key);
    if (!(f = fopen(name, "wb"))) { s_bad++; return; }
    fwrite(code->lpVtbl->GetBufferPointer(code), 1, code->lpVtbl->GetBufferSize(code), f), fclose(f), s_n++;
}
static char *put(const char *in, const char *from, const char *to)
{
    const char *at = in ? strstr(in, from) : 0;
    char *t = at ? (char *)malloc(strlen(in) + strlen(to) + 1) : 0;
    if (t) memcpy(t, in, at - in), strcpy(t + (at - in), to), strcat(t, at + strlen(from));
    else s_bad++, printf("an edit's text was not found: %.60s\n", from);
    return t;
}
static const char *hlsl(u32 addr) { for (unsigned i = 0; i < xb_shader_count; i++) if (xb_shader_table[i].addr == addr) return xb_shader_table[i].hlsl; return 0; }
static void edited(u32 addr, const char *from, const char *to) { char *t = put(hlsl(addr), from, to); if (t) one(t, "main", "ps_5_0"); }
@TEXTS@
int main(void)
{
    s_fn = (Compile)(void *)GetProcAddress(LoadLibraryA("d3dcompiler_47.dll"), "D3DCompile");
    if (!s_fn) return 1;
@CALLS@
    for (unsigned i = 0; i < xb_shader_count; i++) {   /* a game's text that had no bytecode at build time */
        const XbShader *s = &xb_shader_table[i];
        if (!s->code_len && s->hlsl) one(s->hlsl, "main", s->is_ps ? "ps_5_0" : "vs_5_0");
        if (s->gs_rect && !s->gs_len) one(s->gs_rect, "main", "gs_5_0");
    }
#ifdef XB_DOF_PS
    edited(XB_DOF_PS, XB_DOF_BLEND, XB_DOF_SHARP);
#endif
#ifdef XB_FXAA_PS
    edited(XB_FXAA_PS, XB_FXAA_BLEND, XB_FXAA_SHARP);
#endif
#ifdef XB_BLOOM_PS
    edited(XB_BLOOM_PS, XB_BLOOM_BLEND, XB_BLOOM_SHARP);
#ifdef XB_BLOOM_PART
    for (int i = 0; i < 3; i++) {
        static const char *const k[3] = {"0.25", "0.5", "0.75"};
        char with[160];
        snprintf(with, sizeof with, XB_BLOOM_PART, k[i]);
        edited(XB_BLOOM_PS, XB_BLOOM_BLEND, with);
    }
#endif
#endif
#ifdef XB_HDR_EDITS
    {
        static const struct { u32 addr; const char *from, *to; } e[] = {XB_HDR_EDITS};
        for (unsigned i = 0; i < sizeof e / sizeof *e; i++) {
            unsigned k = 0;
            const char *t;
            while (e[k].addr != e[i].addr) k++;
            if (k != i) continue;   /* a shader's edits all go into one text */
            for (t = hlsl(e[i].addr); k < sizeof e / sizeof *e; k++) if (t && e[k].addr == e[i].addr) t = put(t, e[k].from, e[k].to);
            if (t) one(t, "main", "ps_5_0");
        }
    }
#endif
    printf("%d shaders of the kit's own compiled, %d failed\n", s_n, s_bad);
    return s_bad != 0;
}
'''


def make(b, repo, kit):
    """b: build_linux.py's Build. The .bin files made again when a text or the game's edits changed"""
    texts, calls = [], []
    for i, (f, (var, entries)) in enumerate(ENTRIES.items()):
        t = (repo / f).read_text(encoding="utf-8")
        m = re.search(r'static const char (?:\*const )?' + var + r'(?:\[\])? =((?:\s|"(?:\\.|[^"\\])*"|/\*.*?\*/|//[^\n]*)+);', t, re.S)
        if not m:
            raise SystemExit(f"d3dcompile_table: {var} not found in {f}")
        texts.append(f"static const char t{i}[] ={m.group(1)};")
        calls += [f'    one(t{i}, "{e.split()[0]}", "{e.split()[1]}");' for e in entries]
    src = PROGRAM.replace("@TEXTS@", "\n".join(texts)).replace("@CALLS@", "\n".join(calls))
    gen, c, out = b.win / "gen/shaders.c", b.out / "hlsl_table_gen.c", b.out / "hlsl"
    stamp = b.out / "hlsl_table.stamp"
    game_h = kit / "games" / b.game / "xb_game.h"
    now = f"{hash_of(src)} {hash_of(game_h.read_text(encoding='utf-8'))} {gen.stat().st_mtime_ns}"
    if stamp.exists() and stamp.read_text() == now and any(out.glob("*.bin")):
        return
    out.mkdir(exist_ok=True)
    for p in out.glob("*.bin"):
        p.unlink()
    c.write_text(src, encoding="utf-8", newline="\n")
    exe = b.out / "hlsl_table_gen.exe"
    stub = b.out / "hlsl_stub"   # xb.h down to what shaders.c needs: the real one is written for Visual Studio
    stub.mkdir(exist_ok=True)
    row = re.search(r"typedef struct \{[^}]*\} XbShader;", (kit / "runtime/xb.h").read_text(encoding="utf-8")).group(0)
    (stub / "xb.h").write_text("#pragma once\ntypedef unsigned char u8;\ntypedef unsigned short u16;\ntypedef unsigned u32;\ntypedef unsigned long long u64;\ntypedef float f32;\n" + row +
                               "\nextern const XbShader xb_shader_table[];\nextern const unsigned xb_shader_count;\n", newline="\n")
    inc = [stub, game_h.parent]
    b.zig_run(["cc", "-target", "x86_64-windows-gnu", "-O0", "-w", "-fms-extensions", *(f"-I{i}" for i in inc), c, gen, "-o", exe], check=True)
    r = subprocess.run([str(exe)], cwd=b.out, creationflags=0x4000 | 0x08000000, capture_output=True, text=True)
    print(r.stdout.strip())
    if r.returncode:
        raise SystemExit("d3dcompile_table: not every shader compiled")
    stamp.write_text(now)


def hash_of(s):
    import hashlib
    return hashlib.sha256(s.encode()).hexdigest()

/* D3DCompile for the Linux build. The kit writes a few small shaders of its own in HLSL and compiles them when the game starts; no compiler for it runs
 * on Linux, so the Windows build's results are kept (tools/d3dcompile_table.py records them) and found here by what was asked: the text, its entry
 * point and its profile. A text that is not in the table is logged with its key and fails, as a text with an error would.
 * Nearest existing: gen_xbox.py's xb_shader_dxbc - the game's converted shaders, which are known when the game is built; these texts are made at run time. */
#define COBJMACROS
#include <windows.h>
#include <d3dcompiler.h>
#include <unistd.h>
#include "base.h"

extern const uint8_t wl_hlsl_table[];
typedef struct { uint64_t key; uint32_t at, len; } Row;
typedef struct { ID3D10Blob b; volatile LONG refs; const void *p; SIZE_T n; } Blob; /* ID3D10Blob over the table's own bytes */

static HRESULT b_query(ID3D10Blob *b, REFIID id, void **out) { return (void)b, (void)id, *out = NULL, E_NOINTERFACE; }
static ULONG b_add(ID3D10Blob *b) { return (ULONG)InterlockedIncrement(&((Blob *)b)->refs); }
static ULONG b_release(ID3D10Blob *b)
{
    ULONG n = (ULONG)InterlockedDecrement(&((Blob *)b)->refs);
    if (!n) free(b);
    return n;
}
static void *b_pointer(ID3D10Blob *b) { return (void *)(uintptr_t)((Blob *)b)->p; }
static SIZE_T b_size(ID3D10Blob *b) { return ((Blob *)b)->n; }
static ID3D10BlobVtbl k_vt = {b_query, b_add, b_release, b_pointer, b_size};

static uint64_t fnv(uint64_t h, const void *p, size_t n)
{
    for (size_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)p)[i]) * 0x100000001b3ull;
    return h;
}

HRESULT WINAPI D3DCompile(const void *text, SIZE_T n, const char *name, const D3D_SHADER_MACRO *defs, ID3DInclude *inc, const char *entry, const char *target, UINT f1, UINT f2, ID3DBlob **code, ID3DBlob **err)
{
    const Row *r = (const Row *)(wl_hlsl_table + 16);
    uint64_t lo = 0, hi = *(const uint64_t *)wl_hlsl_table, key = fnv(0xcbf29ce484222325ull, text, n);
    Blob *b;
    (void)inc, (void)f1, (void)f2;
    key = fnv(fnv(key, entry, strlen(entry) + 1), target, strlen(target) + 1);
    if (err) *err = NULL;
    *code = NULL;
    while (lo < hi) {
        uint64_t mid = (lo + hi) / 2;
        if (r[mid].key < key) lo = mid + 1;
        else hi = mid;
    }
    if (defs || lo >= *(const uint64_t *)wl_hlsl_table || r[lo].key != key || !(b = (Blob *)calloc(1, sizeof *b))) {
        port_log("hlsl: %016llx (%s, %s, %s) is not in this build's table\n", (unsigned long long)key, name ? name : "", entry, target);
        return E_FAIL;
    }
    b->b.lpVtbl = &k_vt, b->refs = 1, b->p = wl_hlsl_table + r[lo].at, b->n = r[lo].len;
    *code = &b->b;
    return S_OK;
}

FARPROC wl_d3d_compiler(const char *name) { return strcmp(name, "D3DCompile") ? NULL : (FARPROC)(uintptr_t)D3DCompile; }

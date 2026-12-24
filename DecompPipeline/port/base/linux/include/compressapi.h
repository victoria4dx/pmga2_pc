#pragma once
/* Windows' compression library is not here: a save state is then written whole (save_state_slots.c does so when none can be made) */
#include <windows.h>
typedef void *COMPRESSOR_HANDLE, *DECOMPRESSOR_HANDLE;
#define COMPRESS_ALGORITHM_XPRESS_HUFF 4u
#define CreateCompressor(a, r, h) (*(h) = NULL, FALSE)
#define CreateDecompressor(a, r, h) (*(h) = NULL, FALSE)
#define Compress(h, in, n, out, cap, got) ((void)(h), FALSE)
#define Decompress(h, in, n, out, cap, got) ((void)(h), FALSE)
#define CloseCompressor(h) ((void)(h))
#define CloseDecompressor(h) ((void)(h))

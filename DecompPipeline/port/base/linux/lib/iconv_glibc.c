/* libiconv.so.2 over the C library's own iconv: conda-forge's SDL3, which the Linux build carries, was linked to GNU libiconv, and glibc has the same
 * three calls under their plain names. Built by build_linux.py; not part of the game.
 * Nearest existing: none - GNU libiconv itself is 1 MB more under the LGPL, for a conversion the system already does. */
#include <stddef.h>
void *iconv_open(const char *to, const char *from);
size_t iconv(void *cd, char **in, size_t *n_in, char **out, size_t *n_out);
int iconv_close(void *cd);
#define EXPORT __attribute__((visibility("default")))
EXPORT void *libiconv_open(const char *to, const char *from) { return iconv_open(to, from); }
EXPORT size_t libiconv(void *cd, char **in, size_t *n_in, char **out, size_t *n_out) { return iconv(cd, in, n_in, out, n_out); }
EXPORT int libiconv_close(void *cd) { return iconv_close(cd); }

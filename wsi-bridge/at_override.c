#include <stdlib.h>
/*
 * Overrides only adrenotools_open_libvulkan in Mesa's wrapper ICD (via LD_PRELOAD).
 * Avoids AdrenoTools' ELF copying/patching (which targets Turnip) and simply dlopens
 * our adapter library. Real libadrenotools.so remains loaded for namespace links.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <unistd.h>

void *adrenotools_open_libvulkan(int mode, int flags, const char *tmpDir,
                                 const char *hooksDir, const char *driverDir,
                                 const char *driverName, const char *redirectDir,
                                 void *unused) {
    (void)mode; (void)flags; (void)tmpDir; (void)hooksDir; (void)driverDir; (void)driverName; (void)redirectDir; (void)unused;
    const char *target = getenv("M13_WSI_UNDERLYING_SO");
    if (!target) return NULL;
    return dlopen(target, RTLD_NOW | RTLD_LOCAL);
}

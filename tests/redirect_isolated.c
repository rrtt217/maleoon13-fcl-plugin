#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <dlfcn.h>
#include <link.h>
#include <android/dlext.h>

typedef struct android_namespace_t android_namespace_t;
typedef android_namespace_t* (*CreateNsFn)(const char*, const char*, const char*, uint64_t, const char*, android_namespace_t*, const void*);
typedef android_namespace_t* (*GetExportedNsFn)(const char*);

static uintptr_t g_linker_base = 0;
static int phdr_cb(struct dl_phdr_info *info, size_t size, void *data) {
    if (info->dlpi_name && strstr(info->dlpi_name, "linker64")) {
        g_linker_base = info->dlpi_addr;
        return 1;
    }
    return 0;
}

static void* find_in_linker(const char* symname) {
    dl_iterate_phdr(phdr_cb, NULL);
    const char *path = "/apex/com.android.runtime/bin/linker64";
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    unsigned char *buf = malloc(sz); fread(buf, 1, sz, f); fclose(f);
    Elf64_Ehdr *eh = (Elf64_Ehdr*)buf;
    Elf64_Shdr *sh = (Elf64_Shdr*)(buf + eh->e_shoff);
    void *res = NULL;
    for (int i = 0; i < eh->e_shnum; i++) {
        if (sh[i].sh_type == SHT_DYNSYM) {
            Elf64_Sym *syms = (Elf64_Sym*)(buf + sh[i].sh_offset);
            size_t n = sh[i].sh_size / sizeof(Elf64_Sym);
            const char *strs = (const char*)(buf + sh[sh[i].sh_link].sh_offset);
            for (size_t j = 0; j < n; j++) {
                if (!strcmp(strs + syms[j].st_name, symname)) {
                    res = (void*)(g_linker_base + syms[j].st_value);
                    break;
                }
            }
        }
        if (res) break;
    }
    free(buf);
    return res;
}

__attribute__((visibility("default")))
void* android_dlopen_ext(const char* filename, int flags, const android_dlextinfo* extinfo) {
    static void* (*real_fn)(const char*, int, const android_dlextinfo*) = NULL;
    if (!real_fn) real_fn = (void*(*)(const char*,int,const android_dlextinfo*))dlsym(RTLD_NEXT, "android_dlopen_ext");
    static void *driverHandle = NULL;
    if (filename && strstr(filename, "vulkan.")) {
        if (!driverHandle) {
            const char *dp = getenv("SIM_DRIVER_PATH") ? getenv("SIM_DRIVER_PATH") : "./driver_path";
            CreateNsFn createNs = (CreateNsFn)find_in_linker("__loader_android_create_namespace");
            GetExportedNsFn getExp = (GetExportedNsFn)find_in_linker("__loader_android_get_exported_namespace");
            android_namespace_t *parentNs = getExp ? getExp("default") : NULL;
            // exact FCL hook.c parameters: ld_lib_path=NULL, default_lib_path=DRIVER_PATH, type=SHARED_ISOLATED(3), permitted=NULL
            android_namespace_t *driverNs = createNs("custom-driver-NS", NULL, dp, 3 /*SHARED_ISOLATED*/, NULL, parentNs, __builtin_return_address(0));
            char b[200]; int n = snprintf(b, sizeof(b), "[ISO-TEST] driverNs=%p createNsFn=%p\n", (void*)driverNs, (void*)createNs); write(2, b, n);
            if (driverNs) {
                android_dlextinfo info;
                memset(&info, 0, sizeof(info));
                info.flags = ANDROID_DLEXT_USE_NAMESPACE;
                info.library_namespace = (struct android_namespace_t*)driverNs;
                char wpath[1200]; snprintf(wpath, sizeof(wpath), "%s/libmaleoon_wrap.so", dp);
                driverHandle = real_fn(wpath, RTLD_NOW | RTLD_LOCAL, &info);
                n = snprintf(b, sizeof(b), "[ISO-TEST] loaded wrapper in driverNs -> handle=%p err=%s\n", driverHandle, driverHandle?"ok":dlerror()); write(2, b, n);
            }
        }
        return driverHandle;
    }
    return real_fn(filename, flags, extinfo);
}

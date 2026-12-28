#define _GNU_SOURCE
#include "vendor_loader.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <dlfcn.h>
#include <link.h>
#include <elf.h>
#include <sys/mman.h>
#include <sys/system_properties.h>
#include <android/dlext.h>

static void vl_log(const char *s) {
    (void)write(2, s, strlen(s));
}

typedef struct android_namespace_t android_namespace_t;
typedef android_namespace_t *(*GetExportedNsFn)(const char *);

/* ---- Cross-namespace PT_DYNAMIC symbol lookup (in-memory only, no disk I/O) ---- */

static uint32_t gnu_hash_str(const char *s) {
    uint32_t h = 5381u;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        h = (h << 5) + h + *p;
    }
    return h;
}

static uint32_t sysv_hash_str(const char *s) {
    uint32_t h = 0, g;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        h = (h << 4) + *p;
        g = h & 0xf0000000u;
        if (g) h ^= g >> 24;
        h &= ~g;
    }
    return h;
}

static void *lookup_sym_in_dynamic(uintptr_t base, const Elf64_Dyn *dyn, const char *target) {
    const Elf64_Sym *symtab = NULL;
    const char *strtab = NULL;
    const uint32_t *gnu_hash = NULL;
    const uint32_t *sysv_hash = NULL;

    for (const Elf64_Dyn *d = dyn; d && d->d_tag != DT_NULL; d++) {
        switch (d->d_tag) {
            case DT_SYMTAB:   symtab    = (const Elf64_Sym *)(uintptr_t)d->d_un.d_ptr; break;
            case DT_STRTAB:   strtab    = (const char *)(uintptr_t)d->d_un.d_ptr; break;
            case DT_GNU_HASH: gnu_hash  = (const uint32_t *)(uintptr_t)d->d_un.d_ptr; break;
            case DT_HASH:     sysv_hash = (const uint32_t *)(uintptr_t)d->d_un.d_ptr; break;
            default: break;
        }
    }
    if (!symtab || !strtab) return NULL;

    if (gnu_hash) {
        uint32_t nbuckets   = gnu_hash[0];
        uint32_t symoffset  = gnu_hash[1];
        uint32_t bloom_size = gnu_hash[2];
        uint32_t bloom_shift = gnu_hash[3];
        const uint64_t *bloom = (const uint64_t *)(gnu_hash + 4);
        const uint32_t *buckets = (const uint32_t *)(bloom + bloom_size);
        const uint32_t *chains = buckets + nbuckets;

        if (nbuckets == 0 || bloom_size == 0) return NULL;
        uint32_t h = gnu_hash_str(target);
        uint64_t word = bloom[(h / 64u) % bloom_size];
        uint64_t mask = (1ULL << (h % 64u)) | (1ULL << ((h >> bloom_shift) % 64u));
        if ((word & mask) != mask) return NULL;

        uint32_t idx = buckets[h % nbuckets];
        if (idx < symoffset) return NULL;
        for (;; idx++) {
            uint32_t ch = chains[idx - symoffset];
            if (((ch ^ h) & ~1u) == 0) {
                const Elf64_Sym *s = &symtab[idx];
                if (s->st_shndx != SHN_UNDEF && strcmp(strtab + s->st_name, target) == 0) {
                    return (void *)(base + s->st_value);
                }
            }
            if (ch & 1u) break;
        }
        return NULL;
    }

    if (sysv_hash) {
        uint32_t nbuckets = sysv_hash[0];
        const uint32_t *buckets = sysv_hash + 2;
        const uint32_t *chains = buckets + nbuckets;
        if (nbuckets == 0) return NULL;
        uint32_t h = sysv_hash_str(target);
        for (uint32_t idx = buckets[h % nbuckets]; idx != 0; idx = chains[idx]) {
            const Elf64_Sym *s = &symtab[idx];
            if (s->st_shndx != SHN_UNDEF && strcmp(strtab + s->st_name, target) == 0) {
                return (void *)(base + s->st_value);
            }
        }
    }
    return NULL;
}

typedef struct {
    const char *lib_substr;
    const char *sym_name;
    void *found;
} PhdrSymQuery;

static int phdr_find_sym_cb(struct dl_phdr_info *info, size_t size, void *data) {
    (void)size;
    PhdrSymQuery *q = (PhdrSymQuery *)data;
    if (!info->dlpi_name || !strstr(info->dlpi_name, q->lib_substr)) return 0;
    const Elf64_Dyn *dyn = NULL;
    for (Elf64_Half i = 0; i < info->dlpi_phnum; i++) {
        if (info->dlpi_phdr[i].p_type == PT_DYNAMIC) {
            dyn = (const Elf64_Dyn *)(info->dlpi_addr + info->dlpi_phdr[i].p_vaddr);
            break;
        }
    }
    if (!dyn) return 0;
    void *p = lookup_sym_in_dynamic(info->dlpi_addr, dyn, q->sym_name);
    if (p) {
        q->found = p;
        return 1;
    }
    return 0;
}

static void *find_loaded_sym(const char *lib_substr, const char *sym_name) {
    PhdrSymQuery q = { lib_substr, sym_name, NULL };
    dl_iterate_phdr(phdr_find_sym_cb, &q);
    return q.found;
}

static GetExportedNsFn resolve_get_exported_namespace(void) {
    GetExportedNsFn fn = (GetExportedNsFn)dlsym(RTLD_DEFAULT, "android_get_exported_namespace");
    if (fn) return fn;

    void *h = dlopen("libdl_android.so", RTLD_NOW | RTLD_NOLOAD);
    if (!h) h = dlopen("libdl_android.so", RTLD_NOW);
    if (h) {
        fn = (GetExportedNsFn)dlsym(h, "android_get_exported_namespace");
        if (fn) return fn;
    }

    /* Fallback for strict app classloader-namespace where libdl_android.so is loaded
     * in another namespace (e.g. default/runtime) and not directly dlopen-able. */
    fn = (GetExportedNsFn)find_loaded_sym("libdl_android.so", "android_get_exported_namespace");
    if (fn) return fn;

    fn = (GetExportedNsFn)find_loaded_sym("linker64", "__loader_android_get_exported_namespace");
    return fn;
}

/* ---- Vendor ICD loading ---- */

static bool is_valid_vendor_handle(void *h, const void *self_gipa) {
    if (!h) return false;
    void *gipa = dlsym(h, "vkGetInstanceProcAddr");
    if (!gipa) return false;
    if (self_gipa && gipa == self_gipa) {
        vl_log("[m13] ERROR: self-recursion detected when loading vendor ICD, rejecting handle\n");
        return false;
    }
    return true;
}

static void *load_via_sphal_fd(const char *path, android_namespace_t *sphal, const void *self_gipa) {
    if (!path || !path[0] || !sphal) return NULL;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;

    android_dlextinfo ext;
    memset(&ext, 0, sizeof(ext));
    ext.flags = ANDROID_DLEXT_USE_NAMESPACE | ANDROID_DLEXT_USE_LIBRARY_FD;
    ext.library_namespace = sphal;
    ext.library_fd = fd;

    /* Use a virtual soname without "vulkan." so launcher hooks matching strstr(name, "vulkan.")
     * pass through untouched while bionic loads the real ELF from library_fd inside sphal. */
    void *h = android_dlopen_ext("libhvgr_vendor_sys.so", RTLD_NOW | RTLD_LOCAL, &ext);
    close(fd);

    if (!h) {
        char b[512];
        snprintf(b, sizeof(b), "[m13] sphal+fd load failed for %s: %s\n", path, dlerror());
        vl_log(b);
        return NULL;
    }
    if (!is_valid_vendor_handle(h, self_gipa)) {
        dlclose(h);
        return NULL;
    }
    return h;
}

static void *load_bundled_local(const char *dir, const void *self_gipa) {
    if (!dir || !dir[0]) return NULL;
    char vpath[1280];
    snprintf(vpath, sizeof(vpath), "%s/libhvgr_vendor_orig.so", dir);
    if (access(vpath, R_OK) != 0) return NULL;

    char path[1280];
    const char *pre[] = {
        "libc_secshared.so", "libz.so", "liblog.so", "libion.so",
        "libcutils.so", "libnativewindow.so", "libutilscallstack.so",
        "libsync.so", "libbishenggpucompiler_v200.so", NULL
    };
    for (int i = 0; pre[i]; i++) {
        snprintf(path, sizeof(path), "%s/%s", dir, pre[i]);
        if (access(path, R_OK) == 0) {
            dlopen(path, RTLD_NOW | RTLD_GLOBAL);
        }
    }
    void *h = dlopen(vpath, RTLD_NOW | RTLD_LOCAL);
    if (!is_valid_vendor_handle(h, self_gipa)) {
        if (h) dlclose(h);
        return NULL;
    }
    return h;
}

static bool env_truthy(const char *name) {
    const char *v = getenv(name);
    if (!v || !v[0]) return false;
    return (strcmp(v, "1") == 0 || strcmp(v, "true") == 0 || strcmp(v, "on") == 0);
}

void *m13_load_vendor_icd(const void *self_gipa, char *out_desc, size_t out_desc_sz) {
    if (out_desc && out_desc_sz) out_desc[0] = '\0';

    GetExportedNsFn get_ns = resolve_get_exported_namespace();
    android_namespace_t *sphal = get_ns ? get_ns("sphal") : NULL;

    /* 1) Explicit override via M13_VENDOR_LIB */
    const char *env_lib = getenv("M13_VENDOR_LIB");
    if (env_lib && env_lib[0]) {
        void *h = NULL;
        if (sphal && (strncmp(env_lib, "/vendor/", 8) == 0 || strncmp(env_lib, "/odm/", 5) == 0)) {
            h = load_via_sphal_fd(env_lib, sphal, self_gipa);
        }
        if (!h) {
            h = dlopen(env_lib, RTLD_NOW | RTLD_LOCAL);
            if (!is_valid_vendor_handle(h, self_gipa)) {
                if (h) dlclose(h);
                h = NULL;
            }
        }
        if (h) {
            if (out_desc && out_desc_sz) snprintf(out_desc, out_desc_sz, "env:%s", env_lib);
            char b[512];
            snprintf(b, sizeof(b), "[m13] loaded vendor ICD via M13_VENDOR_LIB: %s\n", env_lib);
            vl_log(b);
            return h;
        }
    }

    /* Locate our own directory (plugin nativeLibraryDir) */
    char dir[1024] = {0};
    Dl_info di;
    if (self_gipa && dladdr(self_gipa, &di) && di.dli_fname) {
        strncpy(dir, di.dli_fname, sizeof(dir) - 1);
        char *slash = strrchr(dir, '/');
        if (slash) *slash = '\0';
    }

    /* 2) Legacy bundled libhvgr_vendor_orig.so (unless system vendor is explicitly preferred) */
    if (!env_truthy("M13_PREFER_SYSTEM_VENDOR") && dir[0]) {
        void *h = load_bundled_local(dir, self_gipa);
        if (h) {
            if (out_desc && out_desc_sz) snprintf(out_desc, out_desc_sz, "bundled:%s/libhvgr_vendor_orig.so", dir);
            char b[512];
            snprintf(b, sizeof(b), "[m13] loaded bundled vendor ICD: %s/libhvgr_vendor_orig.so\n", dir);
            vl_log(b);
            return h;
        }
    }

    /* 3) Zero-blob system SP-HAL loading via sphal namespace + LIBRARY_FD */
    if (sphal) {
        char candidates[8][256];
        int nc = 0;

        char hw_vk[PROP_VALUE_MAX] = {0};
        if (__system_property_get("ro.hardware.vulkan", hw_vk) > 0 && hw_vk[0]) {
            snprintf(candidates[nc++], sizeof(candidates[0]), "/vendor/lib64/hw/vulkan.%s.so", hw_vk);
            snprintf(candidates[nc++], sizeof(candidates[0]), "/odm/lib64/hw/vulkan.%s.so", hw_vk);
        }
        const char *fallbacks[] = {
            "/vendor/lib64/hw/vulkan.hvgr_v200.so",
            "/vendor/lib64/hw/vulkan.hvgr_v300.so",
            "/vendor/lib64/hw/vulkan.hvgr_v350.so",
            "/odm/lib64/hw/vulkan.hvgr_v200.so",
            NULL
        };
        for (int i = 0; fallbacks[i] && nc < 8; i++) {
            bool dup = false;
            for (int k = 0; k < nc; k++) {
                if (strcmp(candidates[k], fallbacks[i]) == 0) { dup = true; break; }
            }
            if (!dup) snprintf(candidates[nc++], sizeof(candidates[0]), "%s", fallbacks[i]);
        }

        for (int i = 0; i < nc; i++) {
            void *h = load_via_sphal_fd(candidates[i], sphal, self_gipa);
            if (h) {
                if (out_desc && out_desc_sz) snprintf(out_desc, out_desc_sz, "sphal+fd:%s", candidates[i]);
                char b[512];
                snprintf(b, sizeof(b), "[m13] loaded system vendor ICD via sphal+fd: %s\n", candidates[i]);
                vl_log(b);
                return h;
            }
        }
    } else {
        vl_log("[m13] WARNING: sphal namespace unavailable (android_get_exported_namespace failed)\n");
    }

    /* 4) Final fallback: bare dlopen of legacy renamed local copy */
    void *h = dlopen("libhvgr_vendor_orig.so", RTLD_NOW | RTLD_LOCAL);
    if (is_valid_vendor_handle(h, self_gipa)) {
        if (out_desc && out_desc_sz) snprintf(out_desc, out_desc_sz, "dlopen:libhvgr_vendor_orig.so");
        vl_log("[m13] loaded vendor ICD via bare dlopen(libhvgr_vendor_orig.so)\n");
        return h;
    }
    if (h) dlclose(h);

    char b[512];
    snprintf(b, sizeof(b), "[m13] ERROR: failed to load vendor ICD (sphal=%p): %s\n",
             (void *)sphal, dlerror() ? dlerror() : "not found");
    vl_log(b);
    return NULL;
}

/* ---- Semantic ARM64 opcode scanner for vkCreateDevice feature validator ---- */

#define AARCH64_NOP 0xd503201fu

static bool decode_bl_target(uint32_t insn, uintptr_t pc, uintptr_t *out_target) {
    if ((insn & 0xfc000000u) != 0x94000000u) return false;
    int32_t imm26 = (int32_t)(insn & 0x03ffffffu);
    if (imm26 & 0x02000000) imm26 -= 0x04000000;
    *out_target = (uintptr_t)((intptr_t)pc + ((intptr_t)imm26 << 2));
    return true;
}

static bool decode_cbnz_w0_target(uint32_t insn, uintptr_t pc, uintptr_t *out_target) {
    if ((insn & 0xff00001fu) != 0x35000000u) return false;
    int32_t imm19 = (int32_t)((insn >> 5) & 0x7ffffu);
    if (imm19 & 0x40000) imm19 -= 0x80000;
    *out_target = (uintptr_t)((intptr_t)pc + ((intptr_t)imm19 << 2));
    return true;
}

/* ldr x1, [Xn, #0x40]  -> VkDeviceCreateInfo::pEnabledFeatures */
static bool is_ldr_x1_off_0x40(uint32_t insn) {
    return (insn & 0xfffffc1fu) == 0xf9402001u;
}

/* mov x2, xzr          -> pNext == NULL */
static bool is_mov_x2_xzr(uint32_t insn) {
    return insn == 0xaa1f03e2u;
}

/* add x1, Xk, #0x10    -> &VkPhysicalDeviceFeatures2::features (returns base reg Xk) */
static bool is_add_x1_off_0x10(uint32_t insn, uint32_t *out_rn) {
    if ((insn & 0xfffffc1fu) != 0x91004001u) return false;
    *out_rn = (insn >> 5) & 0x1fu;
    return true;
}

/* ldr x2, [Xk, #0x8]   -> VkPhysicalDeviceFeatures2::pNext (returns base reg Xk) */
static bool is_ldr_x2_off_0x8(uint32_t insn, uint32_t *out_rn) {
    if ((insn & 0xfffffc1fu) != 0xf9400402u) return false;
    *out_rn = (insn >> 5) & 0x1fu;
    return true;
}

/* mov x0, Xm           -> first argument (physical device handle) */
static bool is_mov_x0_reg(uint32_t insn) {
    return (insn & 0xffe0ffffu) == 0xaa0003e0u;
}

static bool match_site1_window(const uint32_t *words, size_t bl_idx) {
    bool has_ldr40 = false, has_xzr = false, has_mov0 = false;
    for (size_t k = bl_idx - 4; k < bl_idx; k++) {
        uint32_t w = words[k];
        if (is_ldr_x1_off_0x40(w)) has_ldr40 = true;
        if (is_mov_x2_xzr(w))      has_xzr = true;
        if (is_mov_x0_reg(w))      has_mov0 = true;
    }
    return has_ldr40 && has_xzr && has_mov0;
}

static bool match_site2_window(const uint32_t *words, size_t bl_idx) {
    bool has_add10 = false, has_ldr8 = false, has_mov0 = false;
    uint32_t rn_add = 0xffu, rn_ldr = 0xfeu;
    for (size_t k = bl_idx - 4; k < bl_idx; k++) {
        uint32_t w = words[k];
        uint32_t rn = 0;
        if (is_add_x1_off_0x10(w, &rn)) { has_add10 = true; rn_add = rn; }
        if (is_ldr_x2_off_0x8(w, &rn))  { has_ldr8  = true; rn_ldr = rn; }
        if (is_mov_x0_reg(w))           { has_mov0  = true; }
    }
    return has_add10 && has_ldr8 && has_mov0 && (rn_add == rn_ldr);
}

static bool patch_two_nops(uint32_t *b1, uint32_t *b2) {
    long ps = sysconf(_SC_PAGESIZE);
    if (ps <= 0) return false;
    uintptr_t mask = ~((uintptr_t)ps - 1u);
    void *pg1 = (void *)((uintptr_t)b1 & mask);
    void *pg2 = (void *)((uintptr_t)b2 & mask);

    if (mprotect(pg1, (size_t)ps, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) return false;
    if (pg2 != pg1 && mprotect(pg2, (size_t)ps, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        mprotect(pg1, (size_t)ps, PROT_READ | PROT_EXEC);
        return false;
    }

    *b1 = AARCH64_NOP;
    *b2 = AARCH64_NOP;
    __builtin___clear_cache((char *)b1, (char *)b1 + 4);
    __builtin___clear_cache((char *)b2, (char *)b2 + 4);

    mprotect(pg1, (size_t)ps, PROT_READ | PROT_EXEC);
    if (pg2 != pg1) mprotect(pg2, (size_t)ps, PROT_READ | PROT_EXEC);
    return true;
}

void m13_unlock_vendor_validator(void *vendor_base) {
    if (!vendor_base) return;
    if (env_truthy("M13_SKIP_VALIDATOR_PATCH")) {
        vl_log("[m13] validator patch skipped via M13_SKIP_VALIDATOR_PATCH=1\n");
        return;
    }

    const Elf64_Ehdr *eh = (const Elf64_Ehdr *)vendor_base;
    if (memcmp(eh->e_ident, ELFMAG, SELFMAG) != 0 ||
        eh->e_ident[EI_CLASS] != ELFCLASS64 ||
        eh->e_machine != EM_AARCH64 ||
        eh->e_phoff == 0 || eh->e_phnum == 0) {
        vl_log("[m13] WARNING: vendor ELF header check failed, validator patch skipped\n");
        return;
    }

    const Elf64_Phdr *ph = (const Elf64_Phdr *)((const uint8_t *)vendor_base + eh->e_phoff);
    uintptr_t min_vaddr = (uintptr_t)-1;
    for (Elf64_Half i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type == PT_LOAD && ph[i].p_vaddr < min_vaddr) {
            min_vaddr = (uintptr_t)ph[i].p_vaddr;
        }
    }
    if (min_vaddr == (uintptr_t)-1) return;
    uintptr_t load_bias = (uintptr_t)vendor_base - min_vaddr;

    uint32_t *found_b1 = NULL;
    uint32_t *found_b2 = NULL;
    uintptr_t found_validator = 0;
    bool found_already_patched = false;
    int match_count = 0;

    for (Elf64_Half seg = 0; seg < eh->e_phnum; seg++) {
        if (ph[seg].p_type != PT_LOAD || !(ph[seg].p_flags & PF_X)) continue;
        size_t seg_sz = (size_t)(ph[seg].p_filesz < ph[seg].p_memsz ? ph[seg].p_filesz : ph[seg].p_memsz);
        if (seg_sz < 64) continue;

        uint32_t *words = (uint32_t *)(load_bias + (uintptr_t)ph[seg].p_vaddr);
        size_t n_insns = seg_sz / sizeof(uint32_t);

        for (size_t i = 4; i + 1 < n_insns; i++) {
            uintptr_t pc_bl1 = (uintptr_t)&words[i];
            uintptr_t tgt1 = 0;
            if (!decode_bl_target(words[i], pc_bl1, &tgt1)) continue;

            uintptr_t err1 = 0;
            bool site1_nop = (words[i + 1] == AARCH64_NOP);
            bool site1_cbnz = !site1_nop && decode_cbnz_w0_target(words[i + 1], pc_bl1 + 4, &err1);
            if (!site1_cbnz && !site1_nop) continue;
            if (!match_site1_window(words, i)) continue;

            size_t lo = (i > 512) ? (i - 512) : 4;
            size_t hi = (i + 512 < n_insns - 1) ? (i + 512) : (n_insns - 1);
            for (size_t j = lo; j < hi; j++) {
                if (j == i) continue;
                uintptr_t pc_bl2 = (uintptr_t)&words[j];
                uintptr_t tgt2 = 0;
                if (!decode_bl_target(words[j], pc_bl2, &tgt2) || tgt2 != tgt1) continue;

                bool pair_ok = false;
                bool pair_nop = false;
                if (site1_cbnz) {
                    uintptr_t err2 = 0;
                    if (decode_cbnz_w0_target(words[j + 1], pc_bl2 + 4, &err2) && err2 == err1) {
                        pair_ok = true;
                    }
                } else if (site1_nop && words[j + 1] == AARCH64_NOP) {
                    pair_ok = true;
                    pair_nop = true;
                }
                if (!pair_ok) continue;
                if (!match_site2_window(words, j)) continue;

                match_count++;
                found_b1 = &words[i + 1];
                found_b2 = &words[j + 1];
                found_validator = tgt1;
                found_already_patched = pair_nop;
            }
        }
    }

    if (match_count != 1 || !found_b1 || !found_b2) {
        char wb[192];
        snprintf(wb, sizeof(wb),
                 "[m13] WARNING: validator semantic scan found %d matches (expected 1), patch skipped safely\n",
                 match_count);
        vl_log(wb);
        return;
    }

    uintptr_t off1 = (uintptr_t)found_b1 - (uintptr_t)vendor_base;
    uintptr_t off2 = (uintptr_t)found_b2 - (uintptr_t)vendor_base;
    uintptr_t offv = found_validator - (uintptr_t)vendor_base;

    if (found_already_patched) {
        char mb[224];
        snprintf(mb, sizeof(mb),
                 "[m13] vertexPipelineStoresAndAtomics validator already unlocked (idempotent: b1=+0x%lx b2=+0x%lx fn=+0x%lx)\n",
                 (unsigned long)off1, (unsigned long)off2, (unsigned long)offv);
        vl_log(mb);
        return;
    }

    if (patch_two_nops(found_b1, found_b2)) {
        char mb[224];
        snprintf(mb, sizeof(mb),
                 "[m13] vertexPipelineStoresAndAtomics validator unlocked via opcode scan (b1=+0x%lx b2=+0x%lx fn=+0x%lx)\n",
                 (unsigned long)off1, (unsigned long)off2, (unsigned long)offv);
        vl_log(mb);
    } else {
        vl_log("[m13] WARNING: mprotect failed when patching vertexPipelineStoresAndAtomics validator\n");
    }
}

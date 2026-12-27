#define _GNU_SOURCE
#include "async_present.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <errno.h>
#include <poll.h>
#include <time.h>
#include <dlfcn.h>
#include <link.h>
#include <elf.h>

// Android ANativeWindow / ANativeWindowBuffer stable NDK/AOSP ABI (verified against /system/lib64/libvulkan.so)
#define M13_NATIVE_WINDOW_MAGIC 0x5f77696e /* '_win' */
#define M13_NATIVE_BUFFER_MAGIC 0x5f626672 /* '_bfr' */
#define M13_NW_MIN_UNDEQUEUED_BUFFERS 3

typedef struct M13NativeBase {
    int magic;
    int version;
    intptr_t reserved[4];
    void (*incRef)(struct M13NativeBase *base);
    void (*decRef)(struct M13NativeBase *base);
} M13NativeBase;

typedef struct M13NativeWindowBuffer {
    M13NativeBase common;
} M13NativeWindowBuffer;

typedef struct M13NativeWindow {
    M13NativeBase common;
    uint32_t flags;
    int minSwapInterval;
    int maxSwapInterval;
    float xdpi;
    float ydpi;
    intptr_t oem[4];
    int (*setSwapInterval)(struct M13NativeWindow *window, int interval);
    int (*dequeueBuffer_DEPRECATED)(struct M13NativeWindow *window, M13NativeWindowBuffer **buffer);
    int (*lockBuffer_DEPRECATED)(struct M13NativeWindow *window, M13NativeWindowBuffer *buffer);
    int (*queueBuffer_DEPRECATED)(struct M13NativeWindow *window, M13NativeWindowBuffer *buffer);
    int (*query)(const struct M13NativeWindow *window, int what, int *value);
    int (*perform)(struct M13NativeWindow *window, int operation, ...);
    int (*cancelBuffer_DEPRECATED)(struct M13NativeWindow *window, M13NativeWindowBuffer *buffer);
    int (*dequeueBuffer)(struct M13NativeWindow *window, M13NativeWindowBuffer **buffer, int *fenceFd);
    int (*queueBuffer)(struct M13NativeWindow *window, M13NativeWindowBuffer *buffer, int fenceFd);
    int (*cancelBuffer)(struct M13NativeWindow *window, M13NativeWindowBuffer *buffer, int fenceFd);
} M13NativeWindow;

#if defined(__aarch64__)
_Static_assert(offsetof(M13NativeWindow, query) == 0x90, "ANativeWindow::query offset mismatch");
_Static_assert(offsetof(M13NativeWindow, perform) == 0x98, "ANativeWindow::perform offset mismatch");
_Static_assert(offsetof(M13NativeWindow, dequeueBuffer) == 0xa8, "ANativeWindow::dequeueBuffer offset mismatch");
_Static_assert(offsetof(M13NativeWindow, queueBuffer) == 0xb0, "ANativeWindow::queueBuffer offset mismatch");
_Static_assert(offsetof(M13NativeWindow, cancelBuffer) == 0xb8, "ANativeWindow::cancelBuffer offset mismatch");
#endif

static uint64_t now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
}

static bool sync_present_override_on(void) {
    const char *v = getenv("M13_SYNC_PRESENT");
    if (!v || !v[0]) return false;
    return (strcmp(v, "1") == 0 || strcmp(v, "on") == 0 || strcmp(v, "true") == 0);
}

bool m13_async_present_enabled(void) {
    if (sync_present_override_on()) return false;
    const char *v = getenv("M13_ASYNC_PRESENT");
    if (!v || !v[0]) return true;
    return !(strcmp(v, "0") == 0 || strcmp(v, "off") == 0 || strcmp(v, "false") == 0);
}

// --- Cross-namespace ELF symbol lookup (works across Android classloader-namespace <-> driverNs) ---
static uintptr_t elf_dyn_ptr(uintptr_t base, Elf64_Addr val) {
    return (val >= base) ? (uintptr_t)val : (base + (uintptr_t)val);
}

typedef struct PhdrFindCtx {
    const char *libSubstr;
    const char *symName;
    void *foundAddr;
} PhdrFindCtx;

static void *lookup_sym_in_phdr(const struct dl_phdr_info *info, const char *symName) {
    const Elf64_Dyn *dyn = NULL;
    for (int i = 0; i < info->dlpi_phnum; i++) {
        if (info->dlpi_phdr[i].p_type == PT_DYNAMIC) {
            dyn = (const Elf64_Dyn *)(info->dlpi_addr + info->dlpi_phdr[i].p_vaddr);
            break;
        }
    }
    if (!dyn) return NULL;

    const Elf64_Sym *symtab = NULL;
    const char *strtab = NULL;
    const uint32_t *hashTab = NULL;
    const uint32_t *gnuHash = NULL;

    for (; dyn->d_tag != DT_NULL; dyn++) {
        if (dyn->d_tag == DT_SYMTAB) symtab = (const Elf64_Sym *)elf_dyn_ptr(info->dlpi_addr, dyn->d_un.d_ptr);
        else if (dyn->d_tag == DT_STRTAB) strtab = (const char *)elf_dyn_ptr(info->dlpi_addr, dyn->d_un.d_ptr);
        else if (dyn->d_tag == DT_HASH) hashTab = (const uint32_t *)elf_dyn_ptr(info->dlpi_addr, dyn->d_un.d_ptr);
        else if (dyn->d_tag == DT_GNU_HASH) gnuHash = (const uint32_t *)elf_dyn_ptr(info->dlpi_addr, dyn->d_un.d_ptr);
    }
    if (!symtab || !strtab) return NULL;

    uint32_t symCount = 0;
    if (hashTab) {
        symCount = hashTab[1];
    } else if (gnuHash) {
        uint32_t nbuckets = gnuHash[0];
        uint32_t symoffset = gnuHash[1];
        uint32_t bloomSize = gnuHash[2];
        const uint64_t *bloom = (const uint64_t *)(gnuHash + 4);
        const uint32_t *buckets = (const uint32_t *)(bloom + bloomSize);
        const uint32_t *chains = buckets + nbuckets;
        uint32_t maxSym = 0;
        for (uint32_t b = 0; b < nbuckets; b++) {
            if (buckets[b] > maxSym) maxSym = buckets[b];
        }
        if (maxSym >= symoffset) {
            while ((chains[maxSym - symoffset] & 1u) == 0) maxSym++;
            symCount = maxSym + 1u;
        } else {
            symCount = symoffset;
        }
    }
    if (symCount == 0 || symCount > 131072u) return NULL;

    for (uint32_t i = 1; i < symCount; i++) {
        if (symtab[i].st_shndx == SHN_UNDEF) continue;
        const char *nm = strtab + symtab[i].st_name;
        if (strcmp(nm, symName) == 0) {
            return (void *)(info->dlpi_addr + symtab[i].st_value);
        }
    }
    return NULL;
}

static int find_sym_phdr_cb(struct dl_phdr_info *info, size_t size, void *data) {
    (void)size;
    PhdrFindCtx *ctx = (PhdrFindCtx *)data;
    if (!info->dlpi_name) return 0;
    bool candidate = (ctx->libSubstr && strstr(info->dlpi_name, ctx->libSubstr) != NULL) ||
                     (info->dlpi_name[0] == '\0') ||
                     (strstr(info->dlpi_name, "test_async_present") != NULL);
    if (!candidate) return 0;
    void *addr = lookup_sym_in_phdr(info, ctx->symName);
    if (addr) {
        ctx->foundAddr = addr;
        return 1;
    }
    return 0;
}

static void *find_sym_cross_ns(const char *libSoName, const char *libSubstr, const char *symName) {
    void *sym = dlsym(RTLD_DEFAULT, symName);
    if (sym) return sym;
    if (libSoName) {
        void *h = dlopen(libSoName, RTLD_NOLOAD);
        if (h) {
            sym = dlsym(h, symName);
            if (sym) return sym;
        }
    }
    PhdrFindCtx ctx = { libSubstr, symName, NULL };
    dl_iterate_phdr(find_sym_phdr_cb, &ctx);
    return ctx.foundAddr;
}

// --- Window discovery: SDL3 (MC 26.3/26.4+) + pojav_environ (GLFW / legacy MC / Pojav / Zalith) ---
typedef void *(*PFN_sdlHookGetPrimaryWindow)(void);
typedef void **(*PFN_SDL_GetWindows)(int *count);
typedef uint32_t (*PFN_SDL_GetWindowProperties)(void *window);
typedef void *(*PFN_SDL_GetPointerProperty)(uint32_t props, const char *name, void *defaultValue);
typedef void (*PFN_SDL_free)(void *mem);

static M13NativeWindow *discover_native_window(const char **outSource) {
    static void ***s_pojavEnvSym = NULL;
    static PFN_sdlHookGetPrimaryWindow s_sdlPrimary = NULL;
    static PFN_SDL_GetWindows s_sdlGetWins = NULL;
    static PFN_SDL_GetWindowProperties s_sdlGetProps = NULL;
    static PFN_SDL_GetPointerProperty s_sdlGetPtr = NULL;
    static PFN_SDL_free s_sdlFree = NULL;
    static uint64_t s_lastMissLogUs = 0;

    // 1) Try SDL3 path (Minecraft 26.3/26.4+ on FCL uses libSDL3.so!)
    if (!s_sdlGetProps) s_sdlGetProps = (PFN_SDL_GetWindowProperties)find_sym_cross_ns("libSDL3.so", "libSDL3", "SDL_GetWindowProperties");
    if (!s_sdlGetPtr) s_sdlGetPtr = (PFN_SDL_GetPointerProperty)find_sym_cross_ns("libSDL3.so", "libSDL3", "SDL_GetPointerProperty");
    if (!s_sdlGetWins) s_sdlGetWins = (PFN_SDL_GetWindows)find_sym_cross_ns("libSDL3.so", "libSDL3", "SDL_GetWindows");
    if (!s_sdlFree) s_sdlFree = (PFN_SDL_free)find_sym_cross_ns("libSDL3.so", "libSDL3", "SDL_free");
    if (!s_sdlPrimary) s_sdlPrimary = (PFN_sdlHookGetPrimaryWindow)find_sym_cross_ns("libpojavexec.so", "libpojavexec", "sdlHookGetPrimaryWindow");

    void *sdlWin = NULL;
    M13NativeWindow *sdlNative = NULL;
    if (s_sdlGetProps && s_sdlGetPtr) {
        if (s_sdlPrimary) sdlWin = s_sdlPrimary();
        if (!sdlWin && s_sdlGetWins) {
            int cnt = 0;
            void **wins = s_sdlGetWins(&cnt);
            if (wins && cnt > 0) sdlWin = wins[0];
            if (wins && s_sdlFree) s_sdlFree(wins);
        }
        if (sdlWin) {
            uint32_t props = s_sdlGetProps(sdlWin);
            if (props != 0) {
                sdlNative = (M13NativeWindow *)s_sdlGetPtr(props, "SDL.window.android.window", NULL);
                if (sdlNative && sdlNative->common.magic == M13_NATIVE_WINDOW_MAGIC && sdlNative->queueBuffer) {
                    if (outSource) *outSource = "SDL3";
                    return sdlNative;
                }
            }
        }
    }

    // 2) Try GLFW / pojav_environ->pojavWindow (offset 0x00)
    if (!s_pojavEnvSym) s_pojavEnvSym = (void ***)find_sym_cross_ns("libpojavexec.so", "libpojavexec", "pojav_environ");
    void **pojavEnv = s_pojavEnvSym ? *s_pojavEnvSym : NULL;
    M13NativeWindow *pojavWin = pojavEnv ? (M13NativeWindow *)pojavEnv[0] : NULL;
    if (pojavWin && pojavWin->common.magic == M13_NATIVE_WINDOW_MAGIC && pojavWin->queueBuffer) {
        if (outSource) *outSource = "pojav_environ";
        return pojavWin;
    }

    // Diagnostic log (rate-limited to once per 5s) so misses are never silent
    uint64_t tNow = now_us();
    if (s_lastMissLogUs == 0 || (tNow - s_lastMissLogUs) >= 5000000ULL) {
        s_lastMissLogUs = tNow;
        unsigned sdlMagic = sdlNative ? (unsigned)sdlNative->common.magic : 0u;
        unsigned pMagic = pojavWin ? (unsigned)pojavWin->common.magic : 0u;
        char msg[320];
        int n = snprintf(msg, sizeof(msg),
            "[m13-async] window probe miss: sdlApi=%d sdlWin=%p sdlNative=%p(magic=0x%x) pojavSym=%p pojavEnv=%p pojavWin=%p(magic=0x%x)\n",
            (s_sdlGetProps && s_sdlGetPtr) ? 1 : 0, sdlWin, (void *)sdlNative, sdlMagic,
            (void *)s_pojavEnvSym, (void *)pojavEnv, (void *)pojavWin, pMagic);
        (void)!write(2, msg, (size_t)n);
    }
    return NULL;
}

// --- Async Present Worker Engine ---
#define MAX_PENDING_PRESENTS 16

typedef struct PendingPresent {
    M13NativeWindow *win;
    M13NativeWindowBuffer *buf;
    int fenceFd;
} PendingPresent;

typedef struct WinHook {
    M13NativeWindow *win;
    int (*real_queueBuffer)(M13NativeWindow*, M13NativeWindowBuffer*, int);
    int (*real_cancelBuffer)(M13NativeWindow*, M13NativeWindowBuffer*, int);
    bool hooked;

    pthread_mutex_t mu;
    pthread_cond_t cv_nonempty;
    pthread_cond_t cv_empty;
    PendingPresent ring[MAX_PENDING_PRESENTS];
    uint32_t head, tail, count;
    uint32_t maxQDepth;
    bool workerRunning;
    bool stopWorker;
    bool busy;
    pthread_t worker;

    uint64_t asyncCount;
    uint64_t immCount;
    uint64_t timeoutCount;
    uint64_t waitUsSum;
    uint64_t statLastUs;
    uint32_t statAsync;
    uint32_t statImm;
    uint32_t statMaxQ;
    uint64_t statWaitUs;

    struct WinHook *next;
} WinHook;

static pthread_mutex_t g_hookLock = PTHREAD_MUTEX_INITIALIZER;
static WinHook *g_winHooks = NULL;
static M13NativeWindow *g_activeWin = NULL;

static WinHook *find_winhook_locked(M13NativeWindow *win) {
    for (WinHook *w = g_winHooks; w; w = w->next) if (w->win == win) return w;
    return NULL;
}

static void winhook_drain(WinHook *wh) {
    if (!wh) return;
    pthread_mutex_lock(&wh->mu);
    while (wh->count > 0 || wh->busy) {
        pthread_cond_wait(&wh->cv_empty, &wh->mu);
    }
    pthread_mutex_unlock(&wh->mu);
}

static void *winhook_worker_fn(void *arg) {
    WinHook *wh = (WinHook *)arg;
    for (;;) {
        pthread_mutex_lock(&wh->mu);
        while (wh->count == 0 && !wh->stopWorker) {
            pthread_cond_wait(&wh->cv_nonempty, &wh->mu);
        }
        if (wh->count == 0 && wh->stopWorker) {
            pthread_mutex_unlock(&wh->mu);
            break;
        }
        PendingPresent item = wh->ring[wh->head];
        wh->head = (wh->head + 1u) % MAX_PENDING_PRESENTS;
        wh->count--;
        wh->busy = true;
        pthread_mutex_unlock(&wh->mu);

        int fd = item.fenceFd;
        uint64_t waitUs = 0;
        bool timedOut = false;
        if (fd >= 0) {
            uint64_t t0 = now_us();
            struct pollfd pfd;
            pfd.fd = fd;
            pfd.events = POLLIN;
            pfd.revents = 0;
            int pr;
            do {
                pr = poll(&pfd, 1, 2000);
            } while (pr < 0 && errno == EINTR);
            waitUs = now_us() - t0;
            if (pr > 0 && (pfd.revents & POLLIN)) {
                close(fd);
                fd = -1;
            } else if (pr == 0) {
                timedOut = true;
            }
        }

        // Hand finished buffer to SurfaceTexture / HWUI with NO_FENCE (-1)
        int qrc = wh->real_queueBuffer(item.win, item.buf, fd);
        if (qrc != 0 && fd >= 0) {
            close(fd);
        }
        if (item.buf && item.buf->common.magic == M13_NATIVE_BUFFER_MAGIC && item.buf->common.decRef) {
            item.buf->common.decRef(&item.buf->common);
        }

        uint64_t tNow = now_us();
        pthread_mutex_lock(&wh->mu);
        wh->asyncCount++;
        wh->waitUsSum += waitUs;
        if (timedOut) wh->timeoutCount++;
        wh->statAsync++;
        wh->statWaitUs += waitUs;
        if (wh->statLastUs == 0) wh->statLastUs = tNow;
        bool emitStat = ((tNow - wh->statLastUs) >= 3000000ULL);
        uint32_t sA = 0, sI = 0, sMQ = 0;
        uint64_t sW = 0, sTo = 0;
        if (emitStat) {
            sA = wh->statAsync; sI = wh->statImm; sMQ = wh->statMaxQ;
            sW = wh->statWaitUs; sTo = wh->timeoutCount;
            wh->statAsync = 0; wh->statImm = 0; wh->statMaxQ = 0;
            wh->statWaitUs = 0; wh->statLastUs = tNow;
        }
        wh->busy = false;
        if (wh->count == 0) {
            pthread_cond_broadcast(&wh->cv_empty);
        }
        pthread_mutex_unlock(&wh->mu);

        if (emitStat && (sA + sI) > 0) {
            char msg[256];
            double avgMs = sA ? ((double)sW / (double)sA / 1000.0) : 0.0;
            int n = snprintf(msg, sizeof(msg),
                "[m13-async] +3s asyncPres=%u immPres=%u avgGpuWait=%.2fms maxQ=%u timeouts=%llu\n",
                sA, sI, avgMs, sMQ, (unsigned long long)sTo);
            (void)!write(2, msg, (size_t)n);
        }
    }
    return NULL;
}

static int hook_queueBuffer(M13NativeWindow *win, M13NativeWindowBuffer *buf, int fenceFd) {
    pthread_mutex_lock(&g_hookLock);
    WinHook *wh = find_winhook_locked(win);
    int (*realQb)(M13NativeWindow*, M13NativeWindowBuffer*, int) = wh ? wh->real_queueBuffer : NULL;
    pthread_mutex_unlock(&g_hookLock);

    if (!wh || !realQb) return -EINVAL;

    if (fenceFd < 0) {
        pthread_mutex_lock(&wh->mu);
        if (wh->count == 0 && !wh->busy) {
            wh->immCount++;
            wh->statImm++;
            pthread_mutex_unlock(&wh->mu);
            return realQb(win, buf, -1);
        }
        if (buf && buf->common.magic == M13_NATIVE_BUFFER_MAGIC && buf->common.incRef) {
            buf->common.incRef(&buf->common);
        }
        while (wh->count >= MAX_PENDING_PRESENTS) {
            pthread_cond_wait(&wh->cv_empty, &wh->mu);
        }
        wh->ring[wh->tail].win = win;
        wh->ring[wh->tail].buf = buf;
        wh->ring[wh->tail].fenceFd = -1;
        wh->tail = (wh->tail + 1u) % MAX_PENDING_PRESENTS;
        wh->count++;
        uint32_t depth = wh->count + (wh->busy ? 1u : 0u);
        if (depth > wh->maxQDepth) wh->maxQDepth = depth;
        if (depth > wh->statMaxQ) wh->statMaxQ = depth;
        pthread_cond_signal(&wh->cv_nonempty);
        pthread_mutex_unlock(&wh->mu);
        return 0;
    }

    struct pollfd pfd = { fenceFd, POLLIN, 0 };
    if (poll(&pfd, 1, 0) > 0 && (pfd.revents & POLLIN)) {
        pthread_mutex_lock(&wh->mu);
        bool idle = (wh->count == 0 && !wh->busy);
        if (idle) {
            wh->immCount++;
            wh->statImm++;
            pthread_mutex_unlock(&wh->mu);
            close(fenceFd);
            return realQb(win, buf, -1);
        }
        pthread_mutex_unlock(&wh->mu);
        close(fenceFd);
        fenceFd = -1;
    }

    if (buf && buf->common.magic == M13_NATIVE_BUFFER_MAGIC && buf->common.incRef) {
        buf->common.incRef(&buf->common);
    }
    pthread_mutex_lock(&wh->mu);
    while (wh->count >= MAX_PENDING_PRESENTS) {
        pthread_cond_wait(&wh->cv_empty, &wh->mu);
    }
    wh->ring[wh->tail].win = win;
    wh->ring[wh->tail].buf = buf;
    wh->ring[wh->tail].fenceFd = fenceFd;
    wh->tail = (wh->tail + 1u) % MAX_PENDING_PRESENTS;
    wh->count++;
    uint32_t depth = wh->count + (wh->busy ? 1u : 0u);
    if (depth > wh->maxQDepth) wh->maxQDepth = depth;
    if (depth > wh->statMaxQ) wh->statMaxQ = depth;
    pthread_cond_signal(&wh->cv_nonempty);
    pthread_mutex_unlock(&wh->mu);
    return 0;
}

static int hook_cancelBuffer(M13NativeWindow *win, M13NativeWindowBuffer *buf, int fenceFd) {
    pthread_mutex_lock(&g_hookLock);
    WinHook *wh = find_winhook_locked(win);
    int (*realCb)(M13NativeWindow*, M13NativeWindowBuffer*, int) = wh ? wh->real_cancelBuffer : NULL;
    pthread_mutex_unlock(&g_hookLock);

    if (wh) winhook_drain(wh);
    return realCb ? realCb(win, buf, fenceFd) : 0;
}

static bool winhook_attach(M13NativeWindow *win, const char *source) {
    if (!win || win->common.magic != M13_NATIVE_WINDOW_MAGIC || !win->queueBuffer) return false;
    pthread_mutex_lock(&g_hookLock);
    WinHook *wh = find_winhook_locked(win);
    if (!wh) {
        wh = (WinHook *)calloc(1, sizeof(WinHook));
        wh->win = win;
        pthread_mutex_init(&wh->mu, NULL);
        pthread_cond_init(&wh->cv_nonempty, NULL);
        pthread_cond_init(&wh->cv_empty, NULL);
        wh->next = g_winHooks;
        g_winHooks = wh;
    }
    if (!wh->hooked) {
        if (win->queueBuffer == hook_queueBuffer) {
            pthread_mutex_unlock(&g_hookLock);
            return true;
        }
        wh->real_queueBuffer = win->queueBuffer;
        wh->real_cancelBuffer = win->cancelBuffer;
        wh->stopWorker = false;
        if (win->common.incRef) win->common.incRef(&win->common);
        if (pthread_create(&wh->worker, NULL, winhook_worker_fn, wh) == 0) {
            wh->workerRunning = true;
            win->queueBuffer = hook_queueBuffer;
            if (win->cancelBuffer) win->cancelBuffer = hook_cancelBuffer;
            wh->hooked = true;
            int minUndeq = -1;
            if (win->query) win->query(win, M13_NW_MIN_UNDEQUEUED_BUFFERS, &minUndeq);
            char msg[224];
            int n = snprintf(msg, sizeof(msg),
                "[m13-async] attached ANativeWindow=%p via %s (minUndequeued=%d, zero-config async Present active)\n",
                (void *)win, source ? source : "?", minUndeq);
            (void)!write(2, msg, (size_t)n);
        } else {
            if (win->common.decRef) win->common.decRef(&win->common);
            pthread_mutex_unlock(&g_hookLock);
            return false;
        }
    }
    pthread_mutex_unlock(&g_hookLock);
    return true;
}

static void winhook_detach(M13NativeWindow *win) {
    if (!win) return;
    pthread_mutex_lock(&g_hookLock);
    WinHook *wh = find_winhook_locked(win);
    if (!wh || !wh->hooked) {
        pthread_mutex_unlock(&g_hookLock);
        return;
    }
    if (win->queueBuffer == hook_queueBuffer) win->queueBuffer = wh->real_queueBuffer;
    if (win->cancelBuffer == hook_cancelBuffer) win->cancelBuffer = wh->real_cancelBuffer;
    wh->hooked = false;
    pthread_mutex_unlock(&g_hookLock);

    winhook_drain(wh);
    pthread_mutex_lock(&wh->mu);
    wh->stopWorker = true;
    pthread_cond_broadcast(&wh->cv_nonempty);
    pthread_mutex_unlock(&wh->mu);
    if (wh->workerRunning) {
        pthread_join(wh->worker, NULL);
        wh->workerRunning = false;
    }
    char msg[256];
    double avgMs = wh->asyncCount ? ((double)wh->waitUsSum / (double)wh->asyncCount / 1000.0) : 0.0;
    int n = snprintf(msg, sizeof(msg),
        "[m13-async] detached ANativeWindow=%p (async=%llu imm=%llu avgGpuWait=%.2fms maxQ=%u timeouts=%llu)\n",
        (void *)win, (unsigned long long)wh->asyncCount, (unsigned long long)wh->immCount,
        avgMs, wh->maxQDepth, (unsigned long long)wh->timeoutCount);
    (void)!write(2, msg, (size_t)n);
    if (win->common.decRef) win->common.decRef(&win->common);
}

void m13_async_present_ensure_window(void) {
    if (!m13_async_present_enabled()) return;
    const char *src = NULL;
    M13NativeWindow *win = discover_native_window(&src);
    if (!win) return;
    M13NativeWindow *prev = __atomic_load_n(&g_activeWin, __ATOMIC_ACQUIRE);
    if (win == prev) return;

    if (prev && prev != win) {
        winhook_detach(prev);
    }
    if (winhook_attach(win, src)) {
        __atomic_store_n(&g_activeWin, win, __ATOMIC_RELEASE);
    }
}

void m13_async_present_detach_all(void) {
    M13NativeWindow *cur = __atomic_exchange_n(&g_activeWin, NULL, __ATOMIC_ACQ_REL);
    if (cur) winhook_detach(cur);
}

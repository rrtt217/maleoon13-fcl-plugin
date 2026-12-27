#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <pthread.h>
#include <unistd.h>
#include <errno.h>
#include <poll.h>
#include <time.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>

// Android ANativeWindow / ANativeWindowBuffer stable NDK/AOSP ABI (verified against /system/lib64/libvulkan.so)
#define M13_NATIVE_WINDOW_MAGIC 0x5f77696e /* '_win' */
#define M13_NATIVE_BUFFER_MAGIC 0x5f626672 /* '_bfr' */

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
_Static_assert(offsetof(M13NativeWindow, perform) == 0x98, "ANativeWindow::perform offset mismatch");
_Static_assert(offsetof(M13NativeWindow, dequeueBuffer) == 0xa8, "ANativeWindow::dequeueBuffer offset mismatch");
_Static_assert(offsetof(M13NativeWindow, queueBuffer) == 0xb0, "ANativeWindow::queueBuffer offset mismatch");
_Static_assert(offsetof(M13NativeWindow, cancelBuffer) == 0xb8, "ANativeWindow::cancelBuffer offset mismatch");
#endif

typedef struct M13AndroidSurfaceCreateInfoKHR {
    VkStructureType sType;
    const void *pNext;
    VkFlags flags;
    void *window;
} M13AndroidSurfaceCreateInfoKHR;

typedef VkResult (VKAPI_PTR *PFN_m13CreateAndroidSurfaceKHR)(
    VkInstance instance, const M13AndroidSurfaceCreateInfoKHR *pCreateInfo,
    const VkAllocationCallbacks *pAllocator, VkSurfaceKHR *pSurface);

static void llog(const char *s) { (void)!write(2, s, strlen(s)); }

static uint64_t now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
}

static bool async_present_enabled(void) {
    const char *v = getenv("M13_ASYNC_PRESENT");
    if (!v || !v[0]) return true;
    return !(strcmp(v, "0") == 0 || strcmp(v, "off") == 0 || strcmp(v, "false") == 0);
}

// --- Real system libvulkan.so loader ---
static pthread_mutex_t g_initLock = PTHREAD_MUTEX_INITIALIZER;
static void *g_realVk = NULL;
static PFN_vkGetInstanceProcAddr g_realGipa = NULL;
static PFN_vkGetDeviceProcAddr g_realGdpa = NULL;

static void ensure_loader(void) {
    if (__atomic_load_n(&g_realGipa, __ATOMIC_ACQUIRE)) return;
    pthread_mutex_lock(&g_initLock);
    if (!g_realGipa) {
        // Ensure ICD-side synchronous present wait is disabled when async loader shim is active
        if (async_present_enabled()) {
            setenv("M13_SYNC_PRESENT", "0", 1);
        }
        const char *path = getenv("M13_REAL_VULKAN");
        if (!path || !path[0]) {
            // Inside FCL (VULKAN_DRIVER_SYSTEM=1 + VKSHIM_ENABLE=1 + VKSHIM_LOADER_PATH=.../libm13_vkloader.so),
            // invoke FCL's exported loadCustomVulkan() so libvulkan.so still loads our custom driverNs ICD (libmaleoon_wrap.so).
            if (getenv("DRIVER_PATH") && getenv("DRIVER_LIB")) {
                void *(*fnLoadCustom)(void) = (void*(*)(void))dlsym(RTLD_DEFAULT, "loadCustomVulkan");
                if (fnLoadCustom) {
                    g_realVk = fnLoadCustom();
                    if (g_realVk) llog("[m13-loader] acquired custom-driver libvulkan handle via loadCustomVulkan()\n");
                }
            }
            path = "/system/lib64/libvulkan.so";
        }
        if (!g_realVk) g_realVk = dlopen(path, RTLD_NOW | RTLD_LOCAL);
        if (!g_realVk) g_realVk = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
        if (g_realVk) {
            g_realGdpa = (PFN_vkGetDeviceProcAddr)dlsym(g_realVk, "vkGetDeviceProcAddr");
            PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(g_realVk, "vkGetInstanceProcAddr");
            __atomic_store_n(&g_realGipa, gipa, __ATOMIC_RELEASE);
            llog("[m13-loader] async present Vulkan loader shim active\n");
        } else {
            char b[256];
            int n = snprintf(b, sizeof(b), "[m13-loader] ERROR: failed to dlopen system libvulkan.so: %s\n", dlerror());
            (void)!write(2, b, (size_t)n);
        }
    }
    pthread_mutex_unlock(&g_initLock);
}

__attribute__((constructor))
static void m13_loader_ctor(void) {
    ensure_loader();
}

// --- Tracking tables (protected by g_mapLock) ---
static pthread_mutex_t g_mapLock = PTHREAD_MUTEX_INITIALIZER;

typedef struct SurfRec {
    VkInstance inst;
    VkSurfaceKHR surf;
    M13NativeWindow *win;
    struct SurfRec *next;
} SurfRec;

typedef struct DevRec {
    VkDevice dev;
    VkPhysicalDevice pd;
    VkInstance inst;
    PFN_vkCreateSwapchainKHR realCreateSwap;
    PFN_vkDestroySwapchainKHR realDestroySwap;
    PFN_vkDestroyDevice realDestroyDev;
    struct DevRec *next;
} DevRec;

typedef struct SwapRec {
    VkDevice dev;
    VkSwapchainKHR swap;
    M13NativeWindow *win;
    struct SwapRec *next;
} SwapRec;

typedef struct PdInstRec {
    VkPhysicalDevice pd;
    VkInstance inst;
    struct PdInstRec *next;
} PdInstRec;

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
    int swapchainRefs;
    bool hooked;

    pthread_mutex_t mu;
    pthread_cond_t cv_nonempty;
    pthread_cond_t cv_empty;
    PendingPresent ring[MAX_PENDING_PRESENTS];
    uint32_t head, tail, count;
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
    uint64_t statWaitUs;

    struct WinHook *next;
} WinHook;

static SurfRec *g_surfs = NULL;
static DevRec *g_devs = NULL;
static SwapRec *g_swaps = NULL;
static PdInstRec *g_pdInsts = NULL;
static WinHook *g_winHooks = NULL;
static VkInstance g_lastInst = VK_NULL_HANDLE;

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
    WinHook *wh = (WinHook*)arg;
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

        // Queue completed buffer to SurfaceTexture / HWUI with NO_FENCE (-1)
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
        bool emitStat = (wh->statLastUs > 0 && (tNow - wh->statLastUs) >= 3000000ULL);
        uint32_t sA = 0, sI = 0;
        uint64_t sW = 0, sTo = 0;
        if (wh->statLastUs == 0) wh->statLastUs = tNow;
        if (emitStat) {
            sA = wh->statAsync; sI = wh->statImm; sW = wh->statWaitUs; sTo = wh->timeoutCount;
            wh->statAsync = 0; wh->statImm = 0; wh->statWaitUs = 0; wh->statLastUs = tNow;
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
                "[m13-loader] +3s asyncPres=%u immPres=%u avgGpuWait=%.2fms timeouts=%llu\n",
                sA, sI, avgMs, (unsigned long long)sTo);
            (void)!write(2, msg, (size_t)n);
        }
    }
    return NULL;
}

static int hook_queueBuffer(M13NativeWindow *win, M13NativeWindowBuffer *buf, int fenceFd) {
    pthread_mutex_lock(&g_mapLock);
    WinHook *wh = find_winhook_locked(win);
    int (*realQb)(M13NativeWindow*, M13NativeWindowBuffer*, int) = wh ? wh->real_queueBuffer : NULL;
    pthread_mutex_unlock(&g_mapLock);

    if (!wh || !realQb) return -EINVAL;

    // Fast path: if FIFO is completely empty and fence is already signaled (or -1), queue immediately
    if (fenceFd < 0) {
        pthread_mutex_lock(&wh->mu);
        bool idle = (wh->count == 0 && !wh->busy);
        if (idle) {
            wh->immCount++;
            wh->statImm++;
            pthread_mutex_unlock(&wh->mu);
            return realQb(win, buf, -1);
        }
        // Keep strict FIFO order if an earlier frame is still in flight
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

    // Async handoff: keep buffer alive via incRef and return immediately to unblock render thread!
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
    pthread_cond_signal(&wh->cv_nonempty);
    pthread_mutex_unlock(&wh->mu);
    return 0;
}

static int hook_cancelBuffer(M13NativeWindow *win, M13NativeWindowBuffer *buf, int fenceFd) {
    pthread_mutex_lock(&g_mapLock);
    WinHook *wh = find_winhook_locked(win);
    int (*realCb)(M13NativeWindow*, M13NativeWindowBuffer*, int) = wh ? wh->real_cancelBuffer : NULL;
    pthread_mutex_unlock(&g_mapLock);

    if (wh) winhook_drain(wh);
    return realCb ? realCb(win, buf, fenceFd) : 0;
}

static WinHook *winhook_attach(M13NativeWindow *win) {
    if (!win || win->common.magic != M13_NATIVE_WINDOW_MAGIC || !win->queueBuffer) return NULL;
    pthread_mutex_lock(&g_mapLock);
    WinHook *wh = find_winhook_locked(win);
    if (!wh) {
        wh = (WinHook*)calloc(1, sizeof(WinHook));
        wh->win = win;
        pthread_mutex_init(&wh->mu, NULL);
        pthread_cond_init(&wh->cv_nonempty, NULL);
        pthread_cond_init(&wh->cv_empty, NULL);
        wh->next = g_winHooks;
        g_winHooks = wh;
    }
    if (!wh->hooked) {
        wh->real_queueBuffer = win->queueBuffer;
        wh->real_cancelBuffer = win->cancelBuffer;
        wh->stopWorker = false;
        if (win->common.incRef) win->common.incRef(&win->common);
        if (pthread_create(&wh->worker, NULL, winhook_worker_fn, wh) == 0) {
            wh->workerRunning = true;
            win->queueBuffer = hook_queueBuffer;
            if (win->cancelBuffer) win->cancelBuffer = hook_cancelBuffer;
            wh->hooked = true;
            llog("[m13-loader] hooked ANativeWindow::queueBuffer -> async Present worker ready\n");
        } else {
            if (win->common.decRef) win->common.decRef(&win->common);
            pthread_mutex_unlock(&g_mapLock);
            return NULL;
        }
    }
    wh->swapchainRefs++;
    pthread_mutex_unlock(&g_mapLock);
    return wh;
}

static void winhook_detach(M13NativeWindow *win, bool forceAll) {
    if (!win) return;
    pthread_mutex_lock(&g_mapLock);
    WinHook *wh = find_winhook_locked(win);
    if (!wh) { pthread_mutex_unlock(&g_mapLock); return; }
    if (forceAll) wh->swapchainRefs = 0;
    else if (wh->swapchainRefs > 0) wh->swapchainRefs--;
    bool teardown = (wh->swapchainRefs == 0 && wh->hooked);
    if (teardown) {
        // Restore function pointers while still holding mapLock, then drain/stop worker outside mapLock
        if (win->queueBuffer == hook_queueBuffer) win->queueBuffer = wh->real_queueBuffer;
        if (win->cancelBuffer == hook_cancelBuffer) win->cancelBuffer = wh->real_cancelBuffer;
        wh->hooked = false;
    }
    pthread_mutex_unlock(&g_mapLock);

    if (teardown) {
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
            "[m13-loader] detached ANativeWindow (async=%llu imm=%llu avgGpuWait=%.2fms timeouts=%llu)\n",
            (unsigned long long)wh->asyncCount, (unsigned long long)wh->immCount, avgMs, (unsigned long long)wh->timeoutCount);
        (void)!write(2, msg, (size_t)n);
        if (win->common.decRef) win->common.decRef(&win->common);
    }
}

// --- Vulkan interceptors ---
static VKAPI_ATTR VkResult VKAPI_CALL shim_CreateInstance(
    const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *a, VkInstance *out) {
    ensure_loader();
    PFN_vkCreateInstance fn = (PFN_vkCreateInstance)g_realGipa(NULL, "vkCreateInstance");
    if (!fn) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = fn(ci, a, out);
    if (r == VK_SUCCESS && out && *out) {
        pthread_mutex_lock(&g_mapLock);
        g_lastInst = *out;
        pthread_mutex_unlock(&g_mapLock);
    }
    return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL shim_EnumeratePhysicalDevices(
    VkInstance inst, uint32_t *pCount, VkPhysicalDevice *pPds) {
    ensure_loader();
    PFN_vkEnumeratePhysicalDevices fn = (PFN_vkEnumeratePhysicalDevices)g_realGipa(inst, "vkEnumeratePhysicalDevices");
    if (!fn) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = fn(inst, pCount, pPds);
    if ((r == VK_SUCCESS || r == VK_INCOMPLETE) && pPds && pCount && *pCount > 0) {
        pthread_mutex_lock(&g_mapLock);
        for (uint32_t i = 0; i < *pCount; i++) {
            bool found = false;
            for (PdInstRec *p = g_pdInsts; p; p = p->next) {
                if (p->pd == pPds[i]) { p->inst = inst; found = true; break; }
            }
            if (!found) {
                PdInstRec *nr = (PdInstRec*)calloc(1, sizeof(PdInstRec));
                nr->pd = pPds[i]; nr->inst = inst;
                nr->next = g_pdInsts; g_pdInsts = nr;
            }
        }
        pthread_mutex_unlock(&g_mapLock);
    }
    return r;
}

static VKAPI_ATTR VkResult VKAPI_CALL shim_CreateAndroidSurfaceKHR(
    VkInstance inst, const M13AndroidSurfaceCreateInfoKHR *ci,
    const VkAllocationCallbacks *a, VkSurfaceKHR *out) {
    ensure_loader();
    PFN_m13CreateAndroidSurfaceKHR fn = (PFN_m13CreateAndroidSurfaceKHR)g_realGipa(inst, "vkCreateAndroidSurfaceKHR");
    if (!fn) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = fn(inst, ci, a, out);
    if (r == VK_SUCCESS && out && *out && ci && ci->window) {
        M13NativeWindow *win = (M13NativeWindow*)ci->window;
        pthread_mutex_lock(&g_mapLock);
        SurfRec *sr = (SurfRec*)calloc(1, sizeof(SurfRec));
        sr->inst = inst; sr->surf = *out; sr->win = win;
        sr->next = g_surfs; g_surfs = sr;
        pthread_mutex_unlock(&g_mapLock);
        char msg[192];
        int n = snprintf(msg, sizeof(msg), "[m13-loader] CreateAndroidSurfaceKHR surf=%p win=%p magic=0x%x\n",
                         (void*)(uintptr_t)*out, (void*)win, (unsigned)win->common.magic);
        (void)!write(2, msg, (size_t)n);
    }
    return r;
}

static VKAPI_ATTR void VKAPI_CALL shim_DestroySurfaceKHR(
    VkInstance inst, VkSurfaceKHR surf, const VkAllocationCallbacks *a) {
    ensure_loader();
    M13NativeWindow *win = NULL;
    pthread_mutex_lock(&g_mapLock);
    SurfRec **pp = &g_surfs;
    while (*pp) {
        if ((*pp)->surf == surf) {
            SurfRec *t = *pp; *pp = t->next;
            win = t->win;
            free(t);
            break;
        }
        pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&g_mapLock);
    if (win) winhook_detach(win, true);

    PFN_vkDestroySurfaceKHR fn = (PFN_vkDestroySurfaceKHR)g_realGipa(inst, "vkDestroySurfaceKHR");
    if (fn) fn(inst, surf, a);
}

static VKAPI_ATTR VkResult VKAPI_CALL shim_CreateDevice(
    VkPhysicalDevice pd, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *a, VkDevice *out) {
    ensure_loader();
    VkInstance inst = VK_NULL_HANDLE;
    pthread_mutex_lock(&g_mapLock);
    for (PdInstRec *p = g_pdInsts; p; p = p->next) if (p->pd == pd) { inst = p->inst; break; }
    if (!inst) inst = g_lastInst;
    pthread_mutex_unlock(&g_mapLock);

    PFN_vkCreateDevice fn = (PFN_vkCreateDevice)g_realGipa(inst, "vkCreateDevice");
    if (!fn) return VK_ERROR_INITIALIZATION_FAILED;
    VkResult r = fn(pd, ci, a, out);
    if (r == VK_SUCCESS && out && *out) {
        DevRec *dr = (DevRec*)calloc(1, sizeof(DevRec));
        dr->dev = *out; dr->pd = pd; dr->inst = inst;
        dr->realCreateSwap = (PFN_vkCreateSwapchainKHR)g_realGdpa(*out, "vkCreateSwapchainKHR");
        dr->realDestroySwap = (PFN_vkDestroySwapchainKHR)g_realGdpa(*out, "vkDestroySwapchainKHR");
        dr->realDestroyDev = (PFN_vkDestroyDevice)g_realGdpa(*out, "vkDestroyDevice");
        pthread_mutex_lock(&g_mapLock);
        dr->next = g_devs; g_devs = dr;
        pthread_mutex_unlock(&g_mapLock);
    }
    return r;
}

static VKAPI_ATTR void VKAPI_CALL shim_DestroyDevice(VkDevice dev, const VkAllocationCallbacks *a) {
    ensure_loader();
    PFN_vkDestroyDevice realDD = NULL;
    pthread_mutex_lock(&g_mapLock);
    DevRec **pp = &g_devs;
    while (*pp) {
        if ((*pp)->dev == dev) {
            DevRec *t = *pp; *pp = t->next;
            realDD = t->realDestroyDev;
            free(t);
            break;
        }
        pp = &(*pp)->next;
    }
    pthread_mutex_unlock(&g_mapLock);
    if (!realDD && g_realGdpa) realDD = (PFN_vkDestroyDevice)g_realGdpa(dev, "vkDestroyDevice");
    if (realDD) realDD(dev, a);
}

static VKAPI_ATTR VkResult VKAPI_CALL shim_CreateSwapchainKHR(
    VkDevice dev, const VkSwapchainCreateInfoKHR *ci, const VkAllocationCallbacks *a, VkSwapchainKHR *out) {
    ensure_loader();
    M13NativeWindow *win = NULL;
    VkPhysicalDevice pd = VK_NULL_HANDLE;
    VkInstance inst = VK_NULL_HANDLE;
    PFN_vkCreateSwapchainKHR realCS = NULL;
    WinHook *existingWh = NULL;

    pthread_mutex_lock(&g_mapLock);
    for (SurfRec *s = g_surfs; s; s = s->next) if (s->surf == ci->surface) { win = s->win; inst = s->inst; break; }
    for (DevRec *d = g_devs; d; d = d->next) if (d->dev == dev) { pd = d->pd; if (!inst) inst = d->inst; realCS = d->realCreateSwap; break; }
    if (win) existingWh = find_winhook_locked(win);
    pthread_mutex_unlock(&g_mapLock);

    if (!realCS && g_realGdpa) realCS = (PFN_vkCreateSwapchainKHR)g_realGdpa(dev, "vkCreateSwapchainKHR");
    if (!realCS) return VK_ERROR_INITIALIZATION_FAILED;

    if (existingWh) {
        // Drain any pending async frames from an old swapchain before reconfiguring the BufferQueue
        winhook_drain(existingWh);
    }

    VkSwapchainCreateInfoKHR local = *ci;
    bool useAsync = async_present_enabled() && win && win->common.magic == M13_NATIVE_WINDOW_MAGIC;
    if (useAsync) {
        int extra = 1;
        const char *ev = getenv("M13_EXTRA_SWAP_IMAGES");
        if (ev && ev[0]) extra = atoi(ev);
        if (extra > 0) {
            VkSurfaceCapabilitiesKHR caps;
            memset(&caps, 0, sizeof(caps));
            PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR getCaps =
                inst ? (PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR)g_realGipa(inst, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR") : NULL;
            if (pd && getCaps && getCaps(pd, ci->surface, &caps) == VK_SUCCESS) {
                uint32_t want = ci->minImageCount + (uint32_t)extra;
                if (want < 4u) want = 4u;
                if (caps.maxImageCount > 0 && want > caps.maxImageCount) want = caps.maxImageCount;
                if (want > local.minImageCount) {
                    char msg[192];
                    int n = snprintf(msg, sizeof(msg),
                        "[m13-loader] CreateSwapchainKHR minImageCount %u -> %u (caps min=%u max=%u)\n",
                        local.minImageCount, want, caps.minImageCount, caps.maxImageCount);
                    (void)!write(2, msg, (size_t)n);
                    local.minImageCount = want;
                }
            }
        }
    }

    VkResult r = realCS(dev, &local, a, out);
    if (r != VK_SUCCESS && local.minImageCount != ci->minImageCount) {
        r = realCS(dev, ci, a, out);
    }
    if (r == VK_SUCCESS && out && *out && useAsync) {
        if (winhook_attach(win)) {
            SwapRec *sr = (SwapRec*)calloc(1, sizeof(SwapRec));
            sr->dev = dev; sr->swap = *out; sr->win = win;
            pthread_mutex_lock(&g_mapLock);
            sr->next = g_swaps; g_swaps = sr;
            pthread_mutex_unlock(&g_mapLock);
        }
    }
    return r;
}

static VKAPI_ATTR void VKAPI_CALL shim_DestroySwapchainKHR(
    VkDevice dev, VkSwapchainKHR swap, const VkAllocationCallbacks *a) {
    ensure_loader();
    M13NativeWindow *win = NULL;
    PFN_vkDestroySwapchainKHR realDS = NULL;
    WinHook *wh = NULL;

    pthread_mutex_lock(&g_mapLock);
    SwapRec **pp = &g_swaps;
    while (*pp) {
        if ((*pp)->swap == swap) {
            SwapRec *t = *pp; *pp = t->next;
            win = t->win;
            free(t);
            break;
        }
        pp = &(*pp)->next;
    }
    for (DevRec *d = g_devs; d; d = d->next) if (d->dev == dev) { realDS = d->realDestroySwap; break; }
    if (win) wh = find_winhook_locked(win);
    pthread_mutex_unlock(&g_mapLock);

    if (wh) winhook_drain(wh);
    if (!realDS && g_realGdpa) realDS = (PFN_vkDestroySwapchainKHR)g_realGdpa(dev, "vkDestroySwapchainKHR");
    if (realDS) realDS(dev, swap, a);
    if (win) winhook_detach(win, false);
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL shim_GetDeviceProcAddr(VkDevice dev, const char *name) {
    ensure_loader();
    if (!name || !g_realGdpa) return NULL;
    if (!strcmp(name, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)shim_GetDeviceProcAddr;
    if (!strcmp(name, "vkDestroyDevice")) return (PFN_vkVoidFunction)shim_DestroyDevice;
    if (!strcmp(name, "vkCreateSwapchainKHR")) {
        return g_realGdpa(dev, name) ? (PFN_vkVoidFunction)shim_CreateSwapchainKHR : NULL;
    }
    if (!strcmp(name, "vkDestroySwapchainKHR")) {
        return g_realGdpa(dev, name) ? (PFN_vkVoidFunction)shim_DestroySwapchainKHR : NULL;
    }
    return g_realGdpa(dev, name);
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL shim_GetInstanceProcAddr(VkInstance inst, const char *name) {
    ensure_loader();
    if (!name || !g_realGipa) return NULL;
    if (!strcmp(name, "vkGetInstanceProcAddr")) return (PFN_vkVoidFunction)shim_GetInstanceProcAddr;
    if (!strcmp(name, "vkGetDeviceProcAddr")) return (PFN_vkVoidFunction)shim_GetDeviceProcAddr;
    if (!strcmp(name, "vkCreateInstance")) return (PFN_vkVoidFunction)shim_CreateInstance;
    if (!strcmp(name, "vkEnumeratePhysicalDevices")) return (PFN_vkVoidFunction)shim_EnumeratePhysicalDevices;
    if (!strcmp(name, "vkCreateAndroidSurfaceKHR")) {
        return g_realGipa(inst, name) ? (PFN_vkVoidFunction)shim_CreateAndroidSurfaceKHR : NULL;
    }
    if (!strcmp(name, "vkDestroySurfaceKHR")) {
        return g_realGipa(inst, name) ? (PFN_vkVoidFunction)shim_DestroySurfaceKHR : NULL;
    }
    if (!strcmp(name, "vkCreateDevice")) return (PFN_vkVoidFunction)shim_CreateDevice;
    if (!strcmp(name, "vkDestroyDevice")) return (PFN_vkVoidFunction)shim_DestroyDevice;
    if (!strcmp(name, "vkCreateSwapchainKHR")) {
        return g_realGipa(inst, name) ? (PFN_vkVoidFunction)shim_CreateSwapchainKHR : NULL;
    }
    if (!strcmp(name, "vkDestroySwapchainKHR")) {
        return g_realGipa(inst, name) ? (PFN_vkVoidFunction)shim_DestroySwapchainKHR : NULL;
    }
    return g_realGipa(inst, name);
}

// --- Direct exported symbols for LWJGL / libvkshim.so compatibility ---
__attribute__((visibility("default"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetInstanceProcAddr(VkInstance inst, const char *name) {
    return shim_GetInstanceProcAddr(inst, name);
}
__attribute__((visibility("default"))) VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vkGetDeviceProcAddr(VkDevice dev, const char *name) {
    return shim_GetDeviceProcAddr(dev, name);
}
__attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL vkCreateInstance(
    const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *a, VkInstance *out) {
    return shim_CreateInstance(ci, a, out);
}
__attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceExtensionProperties(
    const char *layer, uint32_t *c, VkExtensionProperties *p) {
    ensure_loader();
    PFN_vkEnumerateInstanceExtensionProperties fn = (PFN_vkEnumerateInstanceExtensionProperties)g_realGipa(NULL, "vkEnumerateInstanceExtensionProperties");
    return fn ? fn(layer, c, p) : VK_ERROR_INITIALIZATION_FAILED;
}
__attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceLayerProperties(
    uint32_t *c, VkLayerProperties *p) {
    ensure_loader();
    PFN_vkEnumerateInstanceLayerProperties fn = (PFN_vkEnumerateInstanceLayerProperties)g_realGipa(NULL, "vkEnumerateInstanceLayerProperties");
    return fn ? fn(c, p) : VK_ERROR_INITIALIZATION_FAILED;
}
__attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL vkEnumerateInstanceVersion(uint32_t *v) {
    ensure_loader();
    PFN_vkEnumerateInstanceVersion fn = (PFN_vkEnumerateInstanceVersion)g_realGipa(NULL, "vkEnumerateInstanceVersion");
    return fn ? fn(v) : VK_ERROR_INITIALIZATION_FAILED;
}
__attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL vkEnumeratePhysicalDevices(
    VkInstance inst, uint32_t *c, VkPhysicalDevice *p) {
    return shim_EnumeratePhysicalDevices(inst, c, p);
}
__attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL vkCreateDevice(
    VkPhysicalDevice pd, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *a, VkDevice *out) {
    return shim_CreateDevice(pd, ci, a, out);
}
__attribute__((visibility("default"))) VKAPI_ATTR void VKAPI_CALL vkDestroyDevice(
    VkDevice dev, const VkAllocationCallbacks *a) {
    shim_DestroyDevice(dev, a);
}
__attribute__((visibility("default"))) VKAPI_ATTR void VKAPI_CALL vkDestroyInstance(
    VkInstance inst, const VkAllocationCallbacks *a) {
    ensure_loader();
    PFN_vkDestroyInstance fn = (PFN_vkDestroyInstance)g_realGipa(inst, "vkDestroyInstance");
    if (fn) fn(inst, a);
}

// Exported test helper for deterministic unit verification without requiring a live Android SurfaceFlinger window
__attribute__((visibility("default"))) int m13_loader_test_attach_window(void *win) {
    return winhook_attach((M13NativeWindow*)win) ? 0 : -1;
}
__attribute__((visibility("default"))) void m13_loader_test_detach_window(void *win) {
    winhook_detach((M13NativeWindow*)win, true);
}

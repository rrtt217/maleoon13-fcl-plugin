#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <unistd.h>
#include <poll.h>
#include <pthread.h>
#include <time.h>
#include <dlfcn.h>
#include <vulkan/vulkan.h>

#define M13_NATIVE_WINDOW_MAGIC 0x5f776e64
#define M13_NATIVE_BUFFER_MAGIC 0x5f626672

typedef struct M13NativeBase {
    int magic;
    int version;
    intptr_t reserved[4];
    void (*incRef)(struct M13NativeBase *base);
    void (*decRef)(struct M13NativeBase *base);
} M13NativeBase;

typedef struct MockBuffer {
    M13NativeBase common;
    int id;
    volatile int refs;
} MockBuffer;

typedef struct MockWindow {
    M13NativeBase common;
    uint32_t flags;
    int minSwapInterval, maxSwapInterval;
    float xdpi, ydpi;
    intptr_t oem[4];
    void *setSwapInterval;
    void *dequeueBuffer_DEPRECATED;
    void *lockBuffer_DEPRECATED;
    void *queueBuffer_DEPRECATED;
    int (*query)(const struct MockWindow *window, int what, int *value);
    void *perform;
    void *cancelBuffer_DEPRECATED;
    void *dequeueBuffer;
    int (*queueBuffer)(struct MockWindow *window, MockBuffer *buffer, int fenceFd);
    int (*cancelBuffer)(struct MockWindow *window, MockBuffer *buffer, int fenceFd);
    volatile int refs;
} MockWindow;

typedef struct MockPojavEnv {
    MockWindow *pojavWindow;
} MockPojavEnv;

// Exported globals matching both SDL3 (MC 26.3/26.4+) and libpojavexec.so (legacy GLFW) ABIs
__attribute__((visibility("default"))) MockPojavEnv *pojav_environ = NULL;
static MockWindow *g_sdlMockNativeWin = NULL;
static int g_sdlDummyWin = 0x53444c33;

__attribute__((visibility("default"))) void *sdlHookGetPrimaryWindow(void) {
    return g_sdlMockNativeWin ? (void *)&g_sdlDummyWin : NULL;
}
__attribute__((visibility("default"))) uint32_t SDL_GetWindowProperties(void *w) {
    return (w == (void *)&g_sdlDummyWin) ? 42u : 0u;
}
__attribute__((visibility("default"))) void *SDL_GetPointerProperty(uint32_t props, const char *name, void *defVal) {
    if (props == 42u && name && strcmp(name, "SDL.window.android.window") == 0) return g_sdlMockNativeWin;
    return defVal;
}

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void win_inc(M13NativeBase *b) { __sync_add_and_fetch(&((MockWindow *)b)->refs, 1); }
static void win_dec(M13NativeBase *b) { __sync_sub_and_fetch(&((MockWindow *)b)->refs, 1); }
static void buf_inc(M13NativeBase *b) { __sync_add_and_fetch(&((MockBuffer *)b)->refs, 1); }
static void buf_dec(M13NativeBase *b) { __sync_sub_and_fetch(&((MockBuffer *)b)->refs, 1); }

static int mock_query(const MockWindow *w, int what, int *val) {
    (void)w;
    if (what == 3 && val) { *val = 1; return 0; }
    return -1;
}

static pthread_mutex_t g_qmu = PTHREAD_MUTEX_INITIALIZER;
static int g_qOrder[16];
static int g_qFences[16];
static double g_qTimes[16];
static int g_qCount = 0;

static int mock_real_queueBuffer(MockWindow *w, MockBuffer *b, int fenceFd) {
    (void)w;
    pthread_mutex_lock(&g_qmu);
    if (g_qCount < 16) {
        g_qOrder[g_qCount] = b->id;
        g_qFences[g_qCount] = fenceFd;
        g_qTimes[g_qCount] = now_ms();
        g_qCount++;
    }
    pthread_mutex_unlock(&g_qmu);
    if (fenceFd >= 0) close(fenceFd);
    return 0;
}

static int mock_real_cancelBuffer(MockWindow *w, MockBuffer *b, int fenceFd) {
    (void)w; (void)b;
    if (fenceFd >= 0) close(fenceFd);
    return 0;
}

typedef struct DelayedPipeArg {
    int writeFd;
    int delayMs;
} DelayedPipeArg;

static void *delayed_signal_thread(void *arg) {
    DelayedPipeArg *a = (DelayedPipeArg *)arg;
    usleep((useconds_t)a->delayMs * 1000u);
    char c = 1;
    (void)!write(a->writeFd, &c, 1);
    close(a->writeFd);
    free(a);
    return NULL;
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);

    MockWindow win;
    memset(&win, 0, sizeof(win));
    win.common.magic = M13_NATIVE_WINDOW_MAGIC;
    win.common.incRef = win_inc;
    win.common.decRef = win_dec;
    win.query = mock_query;
    win.queueBuffer = mock_real_queueBuffer;
    win.cancelBuffer = mock_real_cancelBuffer;
    win.refs = 1;

    // Test SDL3 window discovery first (pojav_environ stays NULL, matching MC 26.3/26.4+ SDL3 path!)
    g_sdlMockNativeWin = &win;
    pojav_environ = NULL;

    // Load system libvulkan.so (which loads libmaleoon_wrap.so in isolated driverNs via redirect_isolated.c)
    void *lh = dlopen("/system/lib64/libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!lh) { printf("ASYNC_PRES_DLOPEN_FAILED\n"); return 1; }
    PFN_vkCreateInstance vkCI = (PFN_vkCreateInstance)dlsym(lh, "vkCreateInstance");
    PFN_vkEnumeratePhysicalDevices vkEPD = (PFN_vkEnumeratePhysicalDevices)dlsym(lh, "vkEnumeratePhysicalDevices");
    PFN_vkCreateDevice vkCD = (PFN_vkCreateDevice)dlsym(lh, "vkCreateDevice");
    PFN_vkGetDeviceProcAddr gdpa = (PFN_vkGetDeviceProcAddr)dlsym(lh, "vkGetDeviceProcAddr");

    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "asyncpres", 1, "t", 1, VK_API_VERSION_1_3 };
    VkInstance inst = NULL;
    if (vkCI(&(VkInstanceCreateInfo){VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &app, 0, NULL, 0, NULL}, NULL, &inst) != VK_SUCCESS) {
        printf("ASYNC_PRES_INST_FAILED\n"); return 2;
    }
    uint32_t n = 1; VkPhysicalDevice pd = NULL; vkEPD(inst, &n, &pd);
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, 0, 1, &prio };
    VkDevice dev = NULL;
    if (vkCD(pd, &(VkDeviceCreateInfo){VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, NULL, 0, 1, &qci, 0, NULL, 0, NULL, NULL}, NULL, &dev) != VK_SUCCESS || !dev) {
        printf("ASYNC_PRES_DEV_FAILED\n"); return 3;
    }

    // 1. Verify libmaleoon_wrap.so inside isolated driverNs automatically discovered pojav_environ->pojavWindow!
    if (win.queueBuffer == mock_real_queueBuffer || win.refs != 2) {
        printf("ASYNC_PRES_AUTO_HOOK_FAILED hooked=%d winRefs=%d\n", win.queueBuffer != mock_real_queueBuffer, win.refs);
        return 4;
    }

    // 2. Push 3 frames with out-of-order completion (80ms, 20ms, 40ms); render thread must NOT block!
    MockBuffer bufs[3];
    memset(bufs, 0, sizeof(bufs));
    int pipes[3][2];
    pthread_t sigThreads[3];
    double tStart = now_ms();
    int delays[3] = { 80, 20, 40 };
    for (int i = 0; i < 3; i++) {
        bufs[i].common.magic = M13_NATIVE_BUFFER_MAGIC;
        bufs[i].common.incRef = buf_inc;
        bufs[i].common.decRef = buf_dec;
        bufs[i].id = i + 1;
        bufs[i].refs = 1;
        if (pipe(pipes[i]) != 0) { printf("ASYNC_PRES_PIPE_FAILED\n"); return 5; }
        DelayedPipeArg *a = (DelayedPipeArg *)malloc(sizeof(DelayedPipeArg));
        a->writeFd = pipes[i][1];
        a->delayMs = delays[i];
        pthread_create(&sigThreads[i], NULL, delayed_signal_thread, a);

        double qt0 = now_ms();
        int rc = win.queueBuffer(&win, &bufs[i], pipes[i][0]);
        double qdt = now_ms() - qt0;
        printf("render-thread queueBuffer(frame %d): rc=%d dt=%.2fms\n", i + 1, rc, qdt);
        if (rc != 0 || qdt > 15.0) {
            printf("ASYNC_PRES_BLOCKED_RENDER_FAILED dt=%.2fms\n", qdt);
            return 6;
        }
    }

    // 3. vkDestroyDevice must drain worker, restore original ANativeWindow pointers, and release win ref!
    PFN_vkDestroyDevice vkDD = (PFN_vkDestroyDevice)gdpa(dev, "vkDestroyDevice");
    vkDD(dev, NULL);
    for (int i = 0; i < 3; i++) pthread_join(sigThreads[i], NULL);

    if (win.queueBuffer != mock_real_queueBuffer || win.cancelBuffer != mock_real_cancelBuffer || win.refs != 1) {
        printf("ASYNC_PRES_RESTORE_FAILED winRefs=%d\n", win.refs);
        return 7;
    }
    if (g_qCount != 3 || g_qOrder[0] != 1 || g_qOrder[1] != 2 || g_qOrder[2] != 3) {
        printf("ASYNC_PRES_ORDER_FAILED count=%d order=%d,%d,%d\n", g_qCount, g_qOrder[0], g_qOrder[1], g_qOrder[2]);
        return 8;
    }
    if (g_qFences[0] != -1 || g_qFences[1] != -1 || g_qFences[2] != -1) {
        printf("ASYNC_PRES_FENCE_FAILED fences=%d,%d,%d\n", g_qFences[0], g_qFences[1], g_qFences[2]);
        return 9;
    }
    double frame1Elapsed = g_qTimes[0] - tStart;
    printf("worker delivered order=[%d,%d,%d] fences=[%d,%d,%d] frame1Elapsed=%.1fms refs=[%d,%d,%d] winRef=%d\n",
           g_qOrder[0], g_qOrder[1], g_qOrder[2], g_qFences[0], g_qFences[1], g_qFences[2],
           frame1Elapsed, bufs[0].refs, bufs[1].refs, bufs[2].refs, win.refs);
    if (frame1Elapsed < 60.0 || bufs[0].refs != 1 || bufs[1].refs != 1 || bufs[2].refs != 1) {
        printf("ASYNC_PRES_TIMING_OR_REF_FAILED\n");
        return 10;
    }

    // 4. Test legacy GLFW / pojav_environ->pojavWindow discovery + cancelBuffer + M13_ASYNC_PRESENT=0
    g_sdlMockNativeWin = NULL;
    MockPojavEnv env;
    memset(&win, 0, sizeof(win));
    win.common.magic = M13_NATIVE_WINDOW_MAGIC;
    win.common.incRef = win_inc;
    win.common.decRef = win_dec;
    win.query = mock_query;
    win.queueBuffer = mock_real_queueBuffer;
    win.cancelBuffer = mock_real_cancelBuffer;
    win.refs = 1;
    env.pojavWindow = &win;
    pojav_environ = &env;

    VkDevice dev2 = NULL;
    if (vkCD(pd, &(VkDeviceCreateInfo){VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, NULL, 0, 1, &qci, 0, NULL, 0, NULL, NULL}, NULL, &dev2) != VK_SUCCESS || !dev2) {
        printf("ASYNC_PRES_POJAV_DEV_FAILED\n"); return 11;
    }
    if (win.queueBuffer == mock_real_queueBuffer || win.cancelBuffer == mock_real_cancelBuffer || win.refs != 2) {
        printf("ASYNC_PRES_POJAV_HOOK_FAILED qhook=%d chook=%d winRefs=%d\n",
               win.queueBuffer != mock_real_queueBuffer, win.cancelBuffer != mock_real_cancelBuffer, win.refs);
        return 12;
    }
    int cp[2];
    if (pipe(cp) != 0) return 13;
    char one = 1; (void)!write(cp[1], &one, 1); close(cp[1]);
    MockBuffer cbuf; memset(&cbuf, 0, sizeof(cbuf));
    cbuf.common.magic = M13_NATIVE_BUFFER_MAGIC; cbuf.common.incRef = buf_inc; cbuf.common.decRef = buf_dec;
    cbuf.id = 99; cbuf.refs = 1;
    int crc = win.cancelBuffer(&win, &cbuf, cp[0]);
    vkDD(dev2, NULL);
    if (crc != 0 || win.queueBuffer != mock_real_queueBuffer || win.refs != 1 || cbuf.refs != 1) {
        printf("ASYNC_PRES_CANCEL_OR_POJAV_RESTORE_FAILED crc=%d winRefs=%d bufRefs=%d\n", crc, win.refs, cbuf.refs);
        return 14;
    }

    // 5. M13_ASYNC_PRESENT=0 must leave ANativeWindow untouched
    setenv("M13_ASYNC_PRESENT", "0", 1);
    VkDevice dev3 = NULL;
    if (vkCD(pd, &(VkDeviceCreateInfo){VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, NULL, 0, 1, &qci, 0, NULL, 0, NULL, NULL}, NULL, &dev3) != VK_SUCCESS || !dev3) {
        printf("ASYNC_PRES_OFF_DEV_FAILED\n"); return 15;
    }
    int unhooked = (win.queueBuffer == mock_real_queueBuffer && win.refs == 1);
    vkDD(dev3, NULL);
    unsetenv("M13_ASYNC_PRESENT");
    if (!unhooked) {
        printf("ASYNC_PRES_DISABLE_SWITCH_FAILED\n");
        return 16;
    }
    printf("pojav_environ + cancelBuffer + M13_ASYNC_PRESENT=0 OK\n");

    printf("ASYNC_PRES_GPU_TEST_PASSED\n");
    return 0;
}

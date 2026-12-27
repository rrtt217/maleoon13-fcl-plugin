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

#define M13_NATIVE_WINDOW_MAGIC 0x5f77696e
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
    void *query;
    void *perform;
    void *cancelBuffer_DEPRECATED;
    void *dequeueBuffer;
    int (*queueBuffer)(struct MockWindow *window, MockBuffer *buffer, int fenceFd);
    int (*cancelBuffer)(struct MockWindow *window, MockBuffer *buffer, int fenceFd);
} MockWindow;

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

static void buf_inc(M13NativeBase *b) { __sync_add_and_fetch(&((MockBuffer*)b)->refs, 1); }
static void buf_dec(M13NativeBase *b) { __sync_sub_and_fetch(&((MockBuffer*)b)->refs, 1); }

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
    DelayedPipeArg *a = (DelayedPipeArg*)arg;
    usleep((useconds_t)a->delayMs * 1000u);
    char c = 1;
    (void)!write(a->writeFd, &c, 1);
    close(a->writeFd);
    free(a);
    return NULL;
}

int main(void) {
    setvbuf(stdout, NULL, _IONBF, 0);

    const char *dp = getenv("SIM_DRIVER_PATH");
    char lpath[1024];
    snprintf(lpath, sizeof(lpath), "%s/libm13_vkloader.so", dp ? dp : ".");
    void *lh = dlopen(lpath, RTLD_NOW | RTLD_LOCAL);
    if (!lh) { printf("ASYNC_LOADER_DLOPEN_FAILED: %s\n", dlerror()); return 1; }

    // 1. Verify Vulkan API forwarding through libm13_vkloader.so -> /system/lib64/libvulkan.so -> libmaleoon_wrap.so
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)dlsym(lh, "vkGetInstanceProcAddr");
    PFN_vkCreateInstance vkCI = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
    if (!gipa || !vkCI) { printf("ASYNC_LOADER_SYM_FAILED\n"); return 2; }

    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "asyncldr", 1, "t", 1, VK_API_VERSION_1_3 };
    VkInstance inst = NULL;
    if (vkCI(&(VkInstanceCreateInfo){VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &app, 0, NULL, 0, NULL}, NULL, &inst) != VK_SUCCESS || !inst) {
        printf("ASYNC_LOADER_INST_FAILED\n"); return 3;
    }
    PFN_vkEnumeratePhysicalDevices vkEPD = (PFN_vkEnumeratePhysicalDevices)gipa(inst, "vkEnumeratePhysicalDevices");
    PFN_vkGetPhysicalDeviceProperties vkGPP = (PFN_vkGetPhysicalDeviceProperties)gipa(inst, "vkGetPhysicalDeviceProperties");
    uint32_t n = 1; VkPhysicalDevice pd = NULL;
    vkEPD(inst, &n, &pd);
    VkPhysicalDeviceProperties props; vkGPP(pd, &props);
    printf("Loader forwarded GPU: %s apiVersion=%u.%u.%u\n",
           props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion),
           VK_API_VERSION_MINOR(props.apiVersion), VK_API_VERSION_PATCH(props.apiVersion));
    if (props.apiVersion < VK_MAKE_API_VERSION(0, 1, 3, 0)) {
        printf("ASYNC_LOADER_APIVER_FAILED\n"); return 4;
    }

    // Verify M13_SYNC_PRESENT was automatically set to 0 by loader shim
    const char *sp = getenv("M13_SYNC_PRESENT");
    if (!sp || strcmp(sp, "0") != 0) {
        printf("ASYNC_LOADER_SYNC_ENV_FAILED (%s)\n", sp ? sp : "null"); return 5;
    }

    // 2. Test async queueBuffer non-blocking handoff + strict FIFO order + NO_FENCE (-1) delivery + drain on detach
    int (*attachWin)(void*) = (int(*)(void*))dlsym(lh, "m13_loader_test_attach_window");
    void (*detachWin)(void*) = (void(*)(void*))dlsym(lh, "m13_loader_test_detach_window");
    if (!attachWin || !detachWin) { printf("ASYNC_LOADER_TESTAPI_FAILED\n"); return 6; }

    MockWindow win;
    memset(&win, 0, sizeof(win));
    win.common.magic = M13_NATIVE_WINDOW_MAGIC;
    win.queueBuffer = mock_real_queueBuffer;
    win.cancelBuffer = mock_real_cancelBuffer;

    if (attachWin(&win) != 0 || win.queueBuffer == mock_real_queueBuffer) {
        printf("ASYNC_LOADER_ATTACH_FAILED\n"); return 7;
    }

    MockBuffer bufs[3];
    memset(bufs, 0, sizeof(bufs));
    int pipes[3][2];
    pthread_t sigThreads[3];
    double tStart = now_ms();

    // Frame 0 takes 80ms, Frame 1 takes 20ms (finishes earlier than Frame 0, must still present AFTER Frame 0!),
    // Frame 2 takes 40ms. All 3 queueBuffer calls on render thread must return immediately (< 10ms total)!
    int delays[3] = { 80, 20, 40 };
    for (int i = 0; i < 3; i++) {
        bufs[i].common.magic = M13_NATIVE_BUFFER_MAGIC;
        bufs[i].common.incRef = buf_inc;
        bufs[i].common.decRef = buf_dec;
        bufs[i].id = i + 1;
        bufs[i].refs = 1;
        if (pipe(pipes[i]) != 0) { printf("ASYNC_LOADER_PIPE_FAILED\n"); return 8; }
        DelayedPipeArg *a = (DelayedPipeArg*)malloc(sizeof(DelayedPipeArg));
        a->writeFd = pipes[i][1];
        a->delayMs = delays[i];
        pthread_create(&sigThreads[i], NULL, delayed_signal_thread, a);

        double qt0 = now_ms();
        int rc = win.queueBuffer(&win, &bufs[i], pipes[i][0]);
        double qdt = now_ms() - qt0;
        printf("render-thread queueBuffer(frame %d): rc=%d dt=%.2fms\n", i + 1, rc, qdt);
        if (rc != 0 || qdt > 15.0) {
            printf("ASYNC_LOADER_BLOCKED_RENDER_FAILED dt=%.2fms\n", qdt);
            return 9;
        }
    }

    // detachWin must drain all 3 pending frames in FIFO order and restore original queueBuffer pointer
    detachWin(&win);
    for (int i = 0; i < 3; i++) pthread_join(sigThreads[i], NULL);

    if (win.queueBuffer != mock_real_queueBuffer || win.cancelBuffer != mock_real_cancelBuffer) {
        printf("ASYNC_LOADER_RESTORE_FAILED\n"); return 10;
    }
    if (g_qCount != 3 || g_qOrder[0] != 1 || g_qOrder[1] != 2 || g_qOrder[2] != 3) {
        printf("ASYNC_LOADER_ORDER_FAILED count=%d order=%d,%d,%d\n", g_qCount, g_qOrder[0], g_qOrder[1], g_qOrder[2]);
        return 11;
    }
    if (g_qFences[0] != -1 || g_qFences[1] != -1 || g_qFences[2] != -1) {
        printf("ASYNC_LOADER_FENCE_FAILED fences=%d,%d,%d\n", g_qFences[0], g_qFences[1], g_qFences[2]);
        return 12;
    }
    double frame1Elapsed = g_qTimes[0] - tStart;
    printf("worker delivered order=[%d,%d,%d] fences=[%d,%d,%d] frame1Elapsed=%.1fms refs=[%d,%d,%d]\n",
           g_qOrder[0], g_qOrder[1], g_qOrder[2], g_qFences[0], g_qFences[1], g_qFences[2],
           frame1Elapsed, bufs[0].refs, bufs[1].refs, bufs[2].refs);
    if (frame1Elapsed < 60.0 || bufs[0].refs != 1 || bufs[1].refs != 1 || bufs[2].refs != 1) {
        printf("ASYNC_LOADER_TIMING_OR_REF_FAILED\n"); return 13;
    }

    PFN_vkDestroyInstance vkDI = (PFN_vkDestroyInstance)gipa(inst, "vkDestroyInstance");
    if (vkDI) vkDI(inst, NULL);
    printf("ASYNC_LOADER_GPU_TEST_PASSED\n");
    return 0;
}

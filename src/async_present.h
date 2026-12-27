#ifndef M13_ASYNC_PRESENT_H
#define M13_ASYNC_PRESENT_H

#include <stdbool.h>

// Zero-config async presentation for Android TextureView / HWUI (FCL / Pojav / Zalith).
// Discovers pojav_environ->pojavWindow (ANativeWindow*) in-process and moves
// poll(releaseFenceFd) + ANativeWindow::queueBuffer(..., -1) onto a background FIFO thread.
// Enabled by default; set M13_ASYNC_PRESENT=0 to disable, or M13_SYNC_PRESENT=1 for sync fallback.
bool m13_async_present_enabled(void);
void m13_async_present_ensure_window(void);
void m13_async_present_detach_all(void);

#endif

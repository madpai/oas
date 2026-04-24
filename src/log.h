#ifndef OAS_LOG_H
#define OAS_LOG_H

#include "common.h"

typedef enum {
    LL_DEBUG = 0,
    LL_INFO  = 1,
    LL_WARN  = 2,
    LL_ERROR = 3,
} LogLevel;

/* Initialize logging. path = file to write to (NULL = stderr only).
 * Also opens stderr echo at INFO+ by default. */
void log_init(const char* path);
void log_shutdown(void);

/* Set minimum level that goes to file/stderr. Default: DEBUG -> file, INFO -> stderr. */
void log_set_file_level(LogLevel lvl);
void log_set_stderr_level(LogLevel lvl);

/* Core logger. Appends newline if none. */
void log_msg(LogLevel lvl, const char* fmt, ...);

/* Ring buffer access — debug overlay reads last N lines for on-screen display. */
#define LOG_RING_LINES 16
#define LOG_RING_LINE_LEN 160
const char* log_ring_get(int i_from_oldest, LogLevel* out_lvl);
int         log_ring_count(void);

/* Convenience */
#define LOG_D(...) log_msg(LL_DEBUG, __VA_ARGS__)
#define LOG_I(...) log_msg(LL_INFO,  __VA_ARGS__)
#define LOG_W(...) log_msg(LL_WARN,  __VA_ARGS__)
#define LOG_E(...) log_msg(LL_ERROR, __VA_ARGS__)

/* Structured gameplay event — always INFO, prefixed [EVENT] for easy grep */
#define LOG_EVENT(...) log_msg(LL_INFO, "[EVENT] " __VA_ARGS__)

/* Open/close the log file at runtime (default: file logging off).
 * Pass NULL to close. Creates logs/ if needed. */
void log_open_file(const char* path);
void log_close_file(void);

/* Queue a screenshot unconditionally (manual console use). */
void log_screenshot_request(const char* suffix);

/* Queue a screenshot only when auto-screenshot is enabled (gameplay events). */
void log_auto_screenshot_request(const char* suffix);

/* Enable/disable automatic event screenshots. Default: off. */
void log_set_auto_screenshot(bool enabled);
bool log_get_auto_screenshot(void);

/* Called once per frame by the renderer. If a screenshot was queued,
 * writes the full path to out (max bytes) and returns true; clears the queue. */
bool log_screenshot_consume(char* out, int max);

/* Assert with logging. On failure, logs and calls abort(). */
#define OAS_ASSERT(cond, ...) do { \
    if (!(cond)) { \
        log_msg(LL_ERROR, "ASSERT FAILED: %s at %s:%d", #cond, __FILE__, __LINE__); \
        log_msg(LL_ERROR, __VA_ARGS__); \
        log_shutdown(); \
        abort(); \
    } \
} while(0)

#endif

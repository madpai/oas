#define _POSIX_C_SOURCE 200809L
#include "log.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>

static FILE*    g_file = NULL;
static char     g_screenshot_path[256];
static bool     g_screenshot_queued  = false;
static bool     g_auto_screenshot    = false;
static LogLevel g_file_level         = LL_DEBUG;
static LogLevel g_stderr_level       = LL_WARN;

/* Ring buffer — newest entry at index (g_ring_next-1) % LOG_RING_LINES */
static char     g_ring[LOG_RING_LINES][LOG_RING_LINE_LEN];
static LogLevel g_ring_lvl[LOG_RING_LINES];
static int      g_ring_next = 0;   /* next slot to write */
static int      g_ring_filled = 0; /* total written, up to LOG_RING_LINES */

static const char* level_name(LogLevel l) {
    switch (l) {
        case LL_DEBUG: return "DEBUG";
        case LL_INFO:  return "INFO ";
        case LL_WARN:  return "WARN ";
        case LL_ERROR: return "ERROR";
    }
    return "?????";
}

void log_open_file(const char* path) {
    if (g_file) { fclose(g_file); g_file = NULL; }
    if (!path) return;
    mkdir("logs", 0755);
    g_file = fopen(path, "a");
    if (g_file) {
        time_t t = time(NULL);
        struct tm* lt = localtime(&t);
        char when[64];
        strftime(when, sizeof(when), "%Y-%m-%d %H:%M:%S", lt);
        fprintf(g_file, "# OAS log opened at %s\n", when);
        fflush(g_file);
    } else {
        fprintf(stderr, "[log] could not open %s for writing\n", path);
    }
}

void log_close_file(void) {
    if (g_file) { fclose(g_file); g_file = NULL; }
}

void log_set_auto_screenshot(bool enabled) { g_auto_screenshot = enabled; }
bool log_get_auto_screenshot(void)         { return g_auto_screenshot; }

void log_auto_screenshot_request(const char* suffix) {
    if (!g_auto_screenshot) return;
    log_screenshot_request(suffix);
}

void log_screenshot_request(const char* suffix) {
    if (g_screenshot_queued) return;  /* one pending at a time */
    /* Ensure logs/ directory exists */
    mkdir("logs", 0755);
    /* Build timestamp prefix */
    time_t t = time(NULL);
    struct tm* lt = localtime(&t);
    char ts[16];
    strftime(ts, sizeof(ts), "%H%M%S", lt);
    /* Sanitize suffix: keep alphanumeric, replace anything else with _ */
    char safe[128];
    int j = 0;
    for (int i = 0; suffix[i] && j < 127; i++) {
        char c = suffix[i];
        safe[j++] = ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                     (c >= '0' && c <= '9') || c == '-') ? c : '_';
    }
    safe[j] = '\0';
    snprintf(g_screenshot_path, sizeof(g_screenshot_path),
             "logs/ss_%s_%s.png", ts, safe);
    g_screenshot_queued = true;
}

bool log_screenshot_consume(char* out, int max) {
    if (!g_screenshot_queued) return false;
    g_screenshot_queued = false;
    strncpy(out, g_screenshot_path, (size_t)(max - 1));
    out[max - 1] = '\0';
    return true;
}

void log_init(const char* path) {
    if (path) log_open_file(path);
}

void log_shutdown(void) { log_close_file(); }

void log_set_file_level(LogLevel lvl)   { g_file_level   = lvl; }
void log_set_stderr_level(LogLevel lvl) { g_stderr_level = lvl; }

void log_msg(LogLevel lvl, const char* fmt, ...) {
    /* Build the body once, then route to all sinks */
    char body[LOG_RING_LINE_LEN];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);

    /* Timestamp (wall clock, seconds.millis since midnight-ish is overkill —
     * use plain HH:MM:SS.mmm). Portable: time() + gettimeofday() on POSIX,
     * time() alone on Windows (millis subsecond is lost but we keep seconds). */
    time_t raw_t;
    int ms = 0;
#if defined(_WIN32)
    raw_t = time(NULL);
    /* Windows doesn't expose POSIX clock_gettime without extra headers;
     * sub-second precision not critical for a log timestamp. */
#else
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    raw_t = ts.tv_sec;
    ms = (int)(ts.tv_nsec / 1000000);
#endif
    struct tm* lt = localtime(&raw_t);
    char tm_buf[32];
    strftime(tm_buf, sizeof(tm_buf), "%H:%M:%S", lt);

    /* File sink */
    if (g_file && lvl >= g_file_level) {
        fprintf(g_file, "%s.%03d %s %s\n", tm_buf, ms, level_name(lvl), body);
        fflush(g_file);
    }
    /* stderr sink */
    if (lvl >= g_stderr_level) {
        fprintf(stderr, "%s %s\n", level_name(lvl), body);
    }

    /* Ring buffer (for on-screen overlay) — store body only */
    strncpy(g_ring[g_ring_next], body, LOG_RING_LINE_LEN - 1);
    g_ring[g_ring_next][LOG_RING_LINE_LEN - 1] = '\0';
    g_ring_lvl[g_ring_next] = lvl;
    g_ring_next = (g_ring_next + 1) % LOG_RING_LINES;
    if (g_ring_filled < LOG_RING_LINES) g_ring_filled++;
}

const char* log_ring_get(int i_from_oldest, LogLevel* out_lvl) {
    if (i_from_oldest < 0 || i_from_oldest >= g_ring_filled) return NULL;
    int start = (g_ring_next - g_ring_filled + LOG_RING_LINES) % LOG_RING_LINES;
    int idx = (start + i_from_oldest) % LOG_RING_LINES;
    if (out_lvl) *out_lvl = g_ring_lvl[idx];
    return g_ring[idx];
}

int log_ring_count(void) { return g_ring_filled; }

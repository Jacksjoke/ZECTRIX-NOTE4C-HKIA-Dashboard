#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

enum board { PAX_ARR, PAX_DEP, BOARD_COUNT };
#define FLIGHT_CAP 30
#define ROWS 9
#define AIRLINE_CAP 36
#define AIRLINE_ROWS 9

static inline bool is_arrival(enum board b) { return b == PAX_ARR; }

struct flight {
    time_t scheduled, estimate;
    char number[16], route[32], status[64], facility[16], terminal[12];
};
static inline time_t flight_time(const struct flight *f) {
    return f->estimate ? f->estimate : f->scheduled;
}
struct airline_info {
    char code[4];
    char terminal[4];
    char aisles[12];
    uint16_t flights;
};
struct schedule {
    struct flight rows[FLIGHT_CAP];
    int count;
    struct airline_info airlines[AIRLINE_CAP];
    int airline_count;
    time_t published;
    time_t fetched;
};

struct flight_stream;

// Streaming JSON parser for HKIA passenger flight feeds (O(1) memory, no DOM tree).
// Caller sets TZ=HKT-8. Allocate/free via flight_stream_new()/flight_stream_free()
// so the ~5 KB working state stays off the task stack.
struct flight_stream *flight_stream_new(enum board b, time_t now);
bool flight_stream_feed(struct flight_stream *st, const char *chunk, size_t len);
// Finalizes parsing. On failure the caller's schedule is untouched.
bool flight_stream_finish(struct flight_stream *st, struct schedule *out);
void flight_stream_free(struct flight_stream *st);

// Convenience one-shot parser over a complete JSON buffer (length excludes NUL).
// A failed parse leaves the caller's schedule untouched.
bool flight_parse(const char *json, size_t length, enum board b, time_t now, struct schedule *out);
// Remove elapsed rows from a cache sorted by flight_time(), preserving its source timestamps.
bool flight_expire(struct schedule *s, time_t now);
// First instant a cached row should disappear, or zero for an empty board.
time_t flight_next_expiry(const struct schedule *s);
bool flight_alert(const char *status);

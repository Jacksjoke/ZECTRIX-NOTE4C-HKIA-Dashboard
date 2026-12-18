#include "flights.h"
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

static bool clock_text(const char *s) {
    return strlen(s) >= 5 && isdigit((unsigned char)s[0]) && isdigit((unsigned char)s[1]) &&
        s[2] == ':' && isdigit((unsigned char)s[3]) && isdigit((unsigned char)s[4]) &&
        (s[0] < '2' || (s[0] == '2' && s[1] <= '3')) && s[3] <= '5';
}
static time_t day_start(const char *date) {
    int y, m, d;
    if (strlen(date) != 10 || strspn(date, "0123456789") != 4 || date[4] != '-' ||
        strspn(date + 5, "0123456789") != 2 || date[7] != '-' || strspn(date + 8, "0123456789") != 2 ||
        sscanf(date, "%4d-%2d-%2d", &y, &m, &d) != 3 ||
        y < 2020 || y > 2099) return 0;
    struct tm t = {.tm_year = y - 1900, .tm_mon = m - 1, .tm_mday = d};
    time_t result = mktime(&t);
    return t.tm_mday == d && t.tm_mon == m - 1 ? result : 0;
}

static time_t at_time(time_t midnight, const char *clock) {
    if (!midnight || !clock_text(clock)) return 0;
    int hour = (clock[0] - '0') * 10 + clock[1] - '0';
    int minute = (clock[3] - '0') * 10 + clock[4] - '0';
    return midnight + 3600 * hour + 60 * minute;
}

static time_t published_time(const char *s) {
    if (strlen(s) != 25 || s[10] != 'T' || strcmp(s + 19, "+08:00") != 0) return 0;
    char date[11];
    memcpy(date, s, 10);
    date[10] = 0;
    return at_time(day_start(date), s + 11); // The display shows minute precision.
}

static bool status_is(const char *status, const char *label) {
    size_t length = strlen(label);
    return !strncasecmp(status, label, length) && (status[length] == '\0' || status[length] == ' ');
}

static bool completed(enum board b, const char *status) {
    if (is_arrival(b)) return status_is(status, "Landed") || status_is(status, "At gate");
    return status_is(status, "Dep") || status_is(status, "Departed");
}

static time_t estimated_time(time_t midnight, const char *status) {
    const char *clock;
    if (!strncasecmp(status, "Est at ", 7)) clock = status + 7;
    else if (!strncasecmp(status, "Delayed to ", 11)) clock = status + 11;
    else return 0;

    if (strlen(clock) == 5) return at_time(midnight, clock);
    // HKIA supplies an explicit date when the estimate falls on a different day.
    if (strlen(clock) != 18 || clock[5] != ' ' || clock[6] != '(' || clock[9] != '/' ||
        clock[12] != '/' || clock[17] != ')') return 0;
    char iso_date[11];
    snprintf(iso_date, sizeof(iso_date), "%.4s-%.2s-%.2s", clock + 13, clock + 10, clock + 7);
    return at_time(day_start(iso_date), clock);
}

bool flight_expire(struct schedule *s, time_t now) {
    int past = 0;
    while (past < s->count && flight_time(&s->rows[past]) + 60 <= now) ++past;
    if (!past) return false;
    s->count -= past;
    memmove(s->rows, s->rows + past, (size_t)s->count * sizeof(s->rows[0]));
    return true;
}

time_t flight_next_expiry(const struct schedule *s) {
    return s->count ? flight_time(&s->rows[0]) + 60 : 0;
}

bool flight_alert(const char *s) {
    return !strncasecmp(s, "cancel", 6) || !strncasecmp(s, "delay", 5) ||
        !strncasecmp(s, "divert", 6) || !strncasecmp(s, "final call", 10) ||
        !strncasecmp(s, "gate closed", 11);
}

static void insert(struct schedule *s, const struct flight *f) {
    // Keep a bounded, stable list even if date buckets arrive out of order.
    int pos = 0;
    while (pos < s->count && flight_time(&s->rows[pos]) <= flight_time(f)) ++pos;
    if (pos == FLIGHT_CAP) return;
    if (s->count < FLIGHT_CAP) ++s->count;
    memmove(s->rows + pos + 1, s->rows + pos, (size_t)(s->count - pos - 1) * sizeof(*f));
    s->rows[pos] = *f;
}

/* --- Streaming RFC 8259 JSON parser tailored for HKIA flight feeds --- */

enum { MAX_DEPTH = 16, STR_CAP = 64 };
enum cont_type { CONT_OBJ, CONT_ARR };
enum expect_state { EXP_VAL, EXP_KEY_OR_END, EXP_KEY, EXP_COLON, EXP_VAL_OR_END, EXP_COMMA_OR_END, EXP_EOF };
enum lex_state { LEX_NONE, LEX_STR, LEX_ESC, LEX_UNI, LEX_LIT, LEX_NUM };
enum bucket_key { BK_OTHER, BK_DATE, BK_ARRIVAL, BK_CARGO, BK_UPDATED, BK_LIST };
enum row_key { RK_OTHER, RK_TIME, RK_STATUS, RK_TERMINAL, RK_FACILITY, RK_AISLE, RK_ROUTE, RK_FLIGHT };
enum flight_key { FK_OTHER, FK_NO };

enum { AIRLINE_ACCUM_CAP = 64, AISLE_TRACK_CAP = 6 };
struct airline_accum {
    char code[4];
    char terminal[4];
    char aisle_tok[AISLE_TRACK_CAP][4];
    uint16_t aisle_hits[AISLE_TRACK_CAP];
    uint8_t aisle_n;
    uint16_t flights;
    uint16_t t1_hits, t2_hits;
};

struct flight_stream {
    struct schedule candidate;
    struct airline_accum tmp_airlines[AIRLINE_ACCUM_CAP];
    int tmp_airline_count;
    enum board board;
    time_t minute;
    char today[11];
    bool found_today;
    int matched_buckets;
    int total_list_count;
    int total_usable;
    bool valid;
    bool error;

    /* JSON parser state */
    uint8_t stack[MAX_DEPTH];
    uint16_t arr_idx[MAX_DEPTH];
    int depth;
    enum expect_state expect;
    enum lex_state lex;
    bool str_is_key;
    char str[STR_CAP];
    size_t str_len;
    bool str_trunc;
    uint16_t uni_val;
    uint8_t uni_digits;
    const char *lit_target;
    uint8_t lit_pos;
    bool lit_bool;
    bool lit_is_bool;
    uint8_t num_phase; /* 0=start/sign, 1=lead0, 2=int, 3=dot_start, 4=frac, 5=exp_sign, 6=exp_start, 7=exp */

    /* Bucket state (depth 2) */
    struct {
        char date[16];
        char updated[32];
        time_t midnight;
        bool has_arrival, arrival;
        bool has_cargo, cargo;
        bool list_is_array;
        bool in_list;
        bool parse_rows;
        int list_count;
        int usable;
        enum bucket_key key;
    } bucket;

    /* Row state (depth 4) */
    struct {
        char number[16];
        char clock[8];
        char status[64];
        char route[32];
        char facility[16];
        char aisle[12];
        char terminal[12];
        size_t route_used;
        bool route_full;
        bool clock_bad;
        bool active;
        bool in_route;
        bool in_flight_arr;
        bool in_first_flight;
        enum row_key key;
        enum flight_key fkey;
    } row;
};

static void str_push(struct flight_stream *st, char c) {
    if (st->str_len + 1 < STR_CAP) {
        st->str[st->str_len++] = c;
    } else {
        st->str_trunc = true;
    }
}

static void str_push_utf8(struct flight_stream *st, uint16_t cp) {
    if (cp == 0) {
        str_push(st, '?');
    } else if (cp < 0x80) {
        str_push(st, (char)cp);
    } else if (cp < 0x800) {
        str_push(st, (char)(0xC0 | (cp >> 6)));
        str_push(st, (char)(0x80 | (cp & 0x3F)));
    } else {
        str_push(st, (char)(0xE0 | (cp >> 12)));
        str_push(st, (char)(0x80 | ((cp >> 6) & 0x3F)));
        str_push(st, (char)(0x80 | (cp & 0x3F)));
    }
}

static void copy_field(char *dst, size_t cap, const char *src, size_t len) {
    size_t n = len < cap - 1 ? len : cap - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

static bool bucket_matches(const struct flight_stream *st) {
    return st->bucket.has_arrival && st->bucket.has_cargo &&
        !st->bucket.cargo && st->bucket.arrival == is_arrival(st->board);
}

static void record_airline(struct flight_stream *st) {
    if (is_arrival(st->board)) return;
    // Extract IATA carrier prefix (2-3 alphanumeric chars before space)
    char code[4] = {0};
    size_t clen = 0;
    for (const char *p = st->row.number; *p && *p != ' ' && clen < 3; ++p) {
        if (isalnum((unsigned char)*p)) code[clen++] = (char)toupper((unsigned char)*p);
    }
    if (clen < 2) return;

    struct airline_accum *a = NULL;
    for (int i = 0; i < st->tmp_airline_count; ++i) {
        if (!strcmp(st->tmp_airlines[i].code, code)) { a = &st->tmp_airlines[i]; break; }
    }
    if (!a) {
        if (st->tmp_airline_count >= AIRLINE_ACCUM_CAP) return;
        a = &st->tmp_airlines[st->tmp_airline_count++];
        memset(a, 0, sizeof(*a));
        memcpy(a->code, code, clen + 1);
    }
    if (a->flights < UINT16_MAX) ++a->flights;

    if (!strcmp(st->row.terminal, "T1")) ++a->t1_hits;
    else if (!strcmp(st->row.terminal, "T2")) ++a->t2_hits;
    else if (!a->terminal[0] && st->row.terminal[0])
        copy_field(a->terminal, sizeof(a->terminal), st->row.terminal, strlen(st->row.terminal));

    // Track distinct check-in aisle frequencies so the top 3 primary aisles are shown
    const char *aisle = st->row.aisle;
    if (aisle[0] && strcmp(aisle, "--") != 0) {
        char tok[4] = {0};
        size_t tlen = 0;
        for (const char *p = aisle; *p && tlen < 3; ++p) {
            if (isalnum((unsigned char)*p)) tok[tlen++] = (char)toupper((unsigned char)*p);
        }
        if (tlen > 0) {
            int found = -1;
            for (int k = 0; k < a->aisle_n; ++k)
                if (!strcmp(a->aisle_tok[k], tok)) { found = k; break; }
            if (found >= 0) {
                if (a->aisle_hits[found] < UINT16_MAX) ++a->aisle_hits[found];
            } else if (a->aisle_n < AISLE_TRACK_CAP) {
                memcpy(a->aisle_tok[a->aisle_n], tok, tlen + 1);
                a->aisle_hits[a->aisle_n++] = 1;
            }
        }
    }
}

static void finish_row(struct flight_stream *st) {
    if (!st->row.active) return;
    st->row.active = false;
    struct flight f = {0};
    f.scheduled = st->row.clock_bad ? 0 : at_time(st->bucket.midnight, st->row.clock);
    if (!st->row.number[0] || !f.scheduled || strlen(st->row.clock) != 5) return;
    ++st->bucket.usable;
    record_airline(st);
    const char *status = st->row.status;
    if (completed(st->board, status)) return;
    f.estimate = estimated_time(st->bucket.midnight, status);
    if (!f.estimate && (status_is(status, "Delayed") || status_is(status, "Est at"))) return;
    time_t at = flight_time(&f);
    if (at < st->minute || at > st->minute + 24 * 3600) return;
    if (st->candidate.count == FLIGHT_CAP && at >= flight_time(&st->candidate.rows[FLIGHT_CAP - 1]))
        return;
    snprintf(f.status, sizeof(f.status), "%s", *status ? status : "Scheduled");
    snprintf(f.number, sizeof(f.number), "%s", st->row.number);
    snprintf(f.route, sizeof(f.route), "%s", st->row.route[0] ? st->row.route : "--");
    snprintf(f.facility, sizeof(f.facility), "%s", st->row.facility[0] ? st->row.facility : "--");
    snprintf(f.terminal, sizeof(f.terminal), "%s", st->row.terminal);
    insert(&st->candidate, &f);
}

static void note_list_element(struct flight_stream *st) {
    if (st->depth == 3 && st->bucket.in_list) ++st->bucket.list_count;
}

static void on_key(struct flight_stream *st) {
    const char *k = st->str;
    if (st->depth == 2) {
        if (st->str_trunc) { st->bucket.key = BK_OTHER; return; }
        if (!strcmp(k, "date")) st->bucket.key = BK_DATE;
        else if (!strcmp(k, "arrival")) st->bucket.key = BK_ARRIVAL;
        else if (!strcmp(k, "cargo")) st->bucket.key = BK_CARGO;
        else if (!strcmp(k, "lastUpdatedTime")) st->bucket.key = BK_UPDATED;
        else if (!strcmp(k, "list")) st->bucket.key = BK_LIST;
        else st->bucket.key = BK_OTHER;
    } else if (st->depth == 4 && st->row.active) {
        if (st->str_trunc) { st->row.key = RK_OTHER; return; }
        if (!strcmp(k, "time")) st->row.key = RK_TIME;
        else if (!strcmp(k, "status")) st->row.key = RK_STATUS;
        else if (!strcmp(k, "terminal")) st->row.key = RK_TERMINAL;
        else if (!strcmp(k, "aisle")) st->row.key = RK_AISLE;
        else if (!strcmp(k, is_arrival(st->board) ? "baggage" : "gate")) st->row.key = RK_FACILITY;
        else if (!strcmp(k, is_arrival(st->board) ? "origin" : "destination")) st->row.key = RK_ROUTE;
        else if (!strcmp(k, "flight")) st->row.key = RK_FLIGHT;
        else st->row.key = RK_OTHER;
    } else if (st->depth == 6 && st->row.in_first_flight) {
        st->row.fkey = (!st->str_trunc && !strcmp(k, "no")) ? FK_NO : FK_OTHER;
    }
}

static void on_string(struct flight_stream *st) {
    note_list_element(st);
    if (st->depth == 2) {
        if (st->bucket.key == BK_DATE) {
            if (!st->str_trunc && st->str_len < sizeof(st->bucket.date)) {
                copy_field(st->bucket.date, sizeof(st->bucket.date), st->str, st->str_len);
                st->bucket.midnight = day_start(st->bucket.date);
            } else {
                st->bucket.date[0] = 0;
                st->bucket.midnight = 0;
            }
        } else if (st->bucket.key == BK_UPDATED) {
            if (!st->str_trunc && st->str_len < sizeof(st->bucket.updated))
                copy_field(st->bucket.updated, sizeof(st->bucket.updated), st->str, st->str_len);
            else
                st->bucket.updated[0] = 0;
        }
        st->bucket.key = BK_OTHER;
    } else if (st->depth == 4 && st->row.active) {
        switch (st->row.key) {
        case RK_TIME:
            if (st->str_trunc || st->str_len != 5) st->row.clock_bad = true;
            else copy_field(st->row.clock, sizeof(st->row.clock), st->str, st->str_len);
            break;
        case RK_STATUS:
            copy_field(st->row.status, sizeof(st->row.status), st->str, st->str_len);
            break;
        case RK_TERMINAL:
            copy_field(st->row.terminal, sizeof(st->row.terminal), st->str, st->str_len);
            break;
        case RK_FACILITY:
            copy_field(st->row.facility, sizeof(st->row.facility), st->str, st->str_len);
            break;
        case RK_AISLE:
            copy_field(st->row.aisle, sizeof(st->row.aisle), st->str, st->str_len);
            break;
        default:
            break;
        }
        st->row.key = RK_OTHER;
    } else if (st->depth == 5 && st->row.in_route) {
        if (st->str_len && !st->row.route_full) {
            size_t avail = sizeof(st->row.route) - st->row.route_used;
            int added = snprintf(st->row.route + st->row.route_used, avail, "%s%s",
                                 st->row.route_used ? "/" : "", st->str);
            if (added < 0 || (size_t)added >= avail) st->row.route_full = true;
            else st->row.route_used += (size_t)added;
        }
    } else if (st->depth == 6 && st->row.in_first_flight) {
        if (st->row.fkey == FK_NO)
            copy_field(st->row.number, sizeof(st->row.number), st->str, st->str_len);
        st->row.fkey = FK_OTHER;
    }
}

static void on_bool(struct flight_stream *st, bool val) {
    note_list_element(st);
    if (st->depth == 2) {
        if (st->bucket.key == BK_ARRIVAL) {
            st->bucket.has_arrival = true;
            st->bucket.arrival = val;
        } else if (st->bucket.key == BK_CARGO) {
            st->bucket.has_cargo = true;
            st->bucket.cargo = val;
        }
        st->bucket.key = BK_OTHER;
    }
}

static void on_primitive_other(struct flight_stream *st) {
    note_list_element(st);
    if (st->depth == 2) st->bucket.key = BK_OTHER;
    else if (st->depth == 4 && st->row.active) st->row.key = RK_OTHER;
    else if (st->depth == 6 && st->row.in_first_flight) st->row.fkey = FK_OTHER;
}

static void on_obj_start(struct flight_stream *st) {
    /* depth has already been incremented for this object */
    if (st->depth == 1) {
        /* Root must be an array, not an object. */
        st->error = true;
        return;
    }
    if (st->depth == 2) {
        memset(&st->bucket, 0, sizeof(st->bucket));
    } else if (st->depth == 3) {
        st->bucket.key = BK_OTHER;
    } else if (st->depth == 4 && st->bucket.in_list) {
        ++st->bucket.list_count;
        if (st->bucket.parse_rows) {
            memset(&st->row, 0, sizeof(st->row));
            st->row.active = true;
        }
    } else if (st->depth == 5 && st->row.active) {
        st->row.key = RK_OTHER;
    } else if (st->depth == 6 && st->row.in_flight_arr && st->arr_idx[4] == 0) {
        st->row.in_first_flight = true;
        st->row.fkey = FK_OTHER;
    } else if (st->depth == 7 && st->row.in_first_flight) {
        st->row.fkey = FK_OTHER;
    }
}

static void on_obj_end(struct flight_stream *st) {
    /* depth is still at this object's level */
    if (st->depth == 2) {
        if (st->valid && bucket_matches(st)) {
            if (!st->bucket.list_is_array || !st->bucket.midnight) {
                st->valid = false;
            } else {
                ++st->matched_buckets;
                st->total_list_count += st->bucket.list_count;
                st->total_usable += st->bucket.usable;
                time_t pub = published_time(st->bucket.updated);
                if (!strcmp(st->today, st->bucket.date)) {
                    st->found_today = true;
                    if (pub) st->candidate.published = pub;
                } else if (!st->found_today && pub > st->candidate.published) {
                    st->candidate.published = pub;
                }
            }
        }
    } else if (st->depth == 4 && st->row.active) {
        finish_row(st);
    } else if (st->depth == 6 && st->row.in_first_flight) {
        st->row.in_first_flight = false;
    }
}

static void on_arr_start(struct flight_stream *st) {
    /* depth has already been incremented for this array */
    if (st->depth == 3) {
        if (st->bucket.key == BK_LIST) {
            st->bucket.list_is_array = true;
            st->bucket.in_list = true;
            st->bucket.parse_rows = st->valid && bucket_matches(st) && st->bucket.midnight != 0;
        }
        st->bucket.key = BK_OTHER;
    } else if (st->depth == 4 && st->bucket.in_list) {
        ++st->bucket.list_count;
    } else if (st->depth == 5 && st->row.active) {
        if (st->row.key == RK_ROUTE) st->row.in_route = true;
        else if (st->row.key == RK_FLIGHT) st->row.in_flight_arr = true;
        st->row.key = RK_OTHER;
    } else if (st->depth == 7 && st->row.in_first_flight) {
        st->row.fkey = FK_OTHER;
    }
}

static void on_arr_end(struct flight_stream *st) {
    /* depth is still at this array's level */
    if (st->depth == 3 && st->bucket.in_list) {
        st->bucket.in_list = false;
        st->bucket.parse_rows = false;
    } else if (st->depth == 5) {
        st->row.in_route = false;
        st->row.in_flight_arr = false;
    }
}

static bool is_json_ws(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int hex_nibble(unsigned char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void value_finished(struct flight_stream *st) {
    st->expect = st->depth ? EXP_COMMA_OR_END : EXP_EOF;
}

struct flight_stream *flight_stream_new(enum board b, time_t now) {
#ifdef ESP_PLATFORM
    struct flight_stream *st = heap_caps_calloc(1, sizeof(*st), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!st) st = calloc(1, sizeof(*st));
#else
    struct flight_stream *st = calloc(1, sizeof(*st));
#endif
    if (!st) return NULL;
    st->board = b;
    st->candidate.fetched = now;
    st->minute = now - now % 60;
    struct tm local;
    localtime_r(&now, &local);
    strftime(st->today, sizeof(st->today), "%Y-%m-%d", &local);
    st->valid = true;
    st->expect = EXP_VAL;
    return st;
}

void flight_stream_free(struct flight_stream *st) {
    free(st);
}

bool flight_stream_feed(struct flight_stream *st, const char *chunk, size_t len) {
    if (!st || st->error) return false;
    for (size_t i = 0; i < len; ) {
        unsigned char c = (unsigned char)chunk[i];
        if (st->lex == LEX_STR) {
            ++i;
            if (c == '"') {
                st->str[st->str_len] = 0;
                st->lex = LEX_NONE;
                if (st->str_is_key) {
                    on_key(st);
                    st->expect = EXP_COLON;
                } else {
                    on_string(st);
                    value_finished(st);
                }
            } else if (c == '\\') {
                st->lex = LEX_ESC;
            } else if (c < 0x20) {
                st->error = true;
                return false;
            } else {
                str_push(st, (char)c);
            }
            continue;
        }
        if (st->lex == LEX_ESC) {
            ++i;
            switch (c) {
            case '"':  str_push(st, '"');  st->lex = LEX_STR; break;
            case '\\': str_push(st, '\\'); st->lex = LEX_STR; break;
            case '/':  str_push(st, '/');  st->lex = LEX_STR; break;
            case 'b':  str_push(st, '\b'); st->lex = LEX_STR; break;
            case 'f':  str_push(st, '\f'); st->lex = LEX_STR; break;
            case 'n':  str_push(st, '\n'); st->lex = LEX_STR; break;
            case 'r':  str_push(st, '\r'); st->lex = LEX_STR; break;
            case 't':  str_push(st, '\t'); st->lex = LEX_STR; break;
            case 'u':
                st->uni_val = 0;
                st->uni_digits = 0;
                st->lex = LEX_UNI;
                break;
            default:
                st->error = true;
                return false;
            }
            continue;
        }
        if (st->lex == LEX_UNI) {
            ++i;
            int h = hex_nibble(c);
            if (h < 0) { st->error = true; return false; }
            st->uni_val = (uint16_t)((st->uni_val << 4) | h);
            if (++st->uni_digits == 4) {
                str_push_utf8(st, st->uni_val);
                st->lex = LEX_STR;
            }
            continue;
        }
        if (st->lex == LEX_LIT) {
            if (c != (unsigned char)st->lit_target[st->lit_pos]) {
                st->error = true;
                return false;
            }
            ++i;
            if (!st->lit_target[++st->lit_pos]) {
                st->lex = LEX_NONE;
                if (st->lit_is_bool) on_bool(st, st->lit_bool);
                else on_primitive_other(st);
                value_finished(st);
            }
            continue;
        }
        if (st->lex == LEX_NUM) {
            bool consumed = true;
            switch (st->num_phase) {
            case 0: /* after '-' */
                if (c == '0') st->num_phase = 1;
                else if (c >= '1' && c <= '9') st->num_phase = 2;
                else { st->error = true; return false; }
                break;
            case 1: /* after leading '0' */
                if (c == '.') st->num_phase = 3;
                else if (c == 'e' || c == 'E') st->num_phase = 5;
                else consumed = false;
                break;
            case 2: /* integer digits */
                if (c >= '0' && c <= '9') break;
                if (c == '.') st->num_phase = 3;
                else if (c == 'e' || c == 'E') st->num_phase = 5;
                else consumed = false;
                break;
            case 3: /* after '.' */
                if (c >= '0' && c <= '9') st->num_phase = 4;
                else { st->error = true; return false; }
                break;
            case 4: /* fraction digits */
                if (c >= '0' && c <= '9') break;
                if (c == 'e' || c == 'E') st->num_phase = 5;
                else consumed = false;
                break;
            case 5: /* after 'e'/'E' */
                if (c == '+' || c == '-') st->num_phase = 6;
                else if (c >= '0' && c <= '9') st->num_phase = 7;
                else { st->error = true; return false; }
                break;
            case 6: /* after exponent sign */
                if (c >= '0' && c <= '9') st->num_phase = 7;
                else { st->error = true; return false; }
                break;
            case 7: /* exponent digits */
                if (c >= '0' && c <= '9') break;
                consumed = false;
                break;
            }
            if (consumed) { ++i; continue; }
            st->lex = LEX_NONE;
            on_primitive_other(st);
            value_finished(st);
            /* Fall through without consuming delimiter c. */
        }

        if (is_json_ws(c)) { ++i; continue; }
        if (st->expect == EXP_EOF) { st->error = true; return false; }

        if (st->expect == EXP_COLON) {
            if (c != ':') { st->error = true; return false; }
            ++i;
            st->expect = EXP_VAL;
            continue;
        }
        if (st->expect == EXP_COMMA_OR_END) {
            if (c == ',') {
                ++i;
                if (st->stack[st->depth - 1] == CONT_OBJ) {
                    st->expect = EXP_KEY;
                } else {
                    ++st->arr_idx[st->depth - 1];
                    st->expect = EXP_VAL;
                }
                continue;
            }
            if (c == '}' && st->stack[st->depth - 1] == CONT_OBJ) {
                ++i;
                on_obj_end(st);
                --st->depth;
                value_finished(st);
                continue;
            }
            if (c == ']' && st->stack[st->depth - 1] == CONT_ARR) {
                ++i;
                on_arr_end(st);
                --st->depth;
                value_finished(st);
                continue;
            }
            st->error = true;
            return false;
        }
        if (st->expect == EXP_KEY_OR_END || st->expect == EXP_KEY) {
            if (c == '}' && st->expect == EXP_KEY_OR_END) {
                ++i;
                on_obj_end(st);
                --st->depth;
                value_finished(st);
                continue;
            }
            if (c == '"') {
                ++i;
                st->lex = LEX_STR;
                st->str_is_key = true;
                st->str_len = 0;
                st->str_trunc = false;
                continue;
            }
            st->error = true;
            return false;
        }
        /* EXP_VAL or EXP_VAL_OR_END */
        if (c == ']' && st->expect == EXP_VAL_OR_END) {
            ++i;
            on_arr_end(st);
            --st->depth;
            value_finished(st);
            continue;
        }
        if (st->depth == 0 && c != '[') {
            st->error = true;
            return false;
        }
        if (c == '{') {
            if (st->depth >= MAX_DEPTH) { st->error = true; return false; }
            ++i;
            st->stack[st->depth++] = CONT_OBJ;
            st->expect = EXP_KEY_OR_END;
            on_obj_start(st);
            if (st->error) return false;
            continue;
        }
        if (c == '[') {
            if (st->depth >= MAX_DEPTH) { st->error = true; return false; }
            ++i;
            st->stack[st->depth] = CONT_ARR;
            st->arr_idx[st->depth] = 0;
            ++st->depth;
            st->expect = EXP_VAL_OR_END;
            on_arr_start(st);
            if (st->error) return false;
            continue;
        }
        if (c == '"') {
            ++i;
            st->lex = LEX_STR;
            st->str_is_key = false;
            st->str_len = 0;
            st->str_trunc = false;
            continue;
        }
        if (c == 't') {
            ++i;
            st->lex = LEX_LIT;
            st->lit_target = "true";
            st->lit_pos = 1;
            st->lit_is_bool = true;
            st->lit_bool = true;
            continue;
        }
        if (c == 'f') {
            ++i;
            st->lex = LEX_LIT;
            st->lit_target = "false";
            st->lit_pos = 1;
            st->lit_is_bool = true;
            st->lit_bool = false;
            continue;
        }
        if (c == 'n') {
            ++i;
            st->lex = LEX_LIT;
            st->lit_target = "null";
            st->lit_pos = 1;
            st->lit_is_bool = false;
            continue;
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            ++i;
            st->lex = LEX_NUM;
            st->num_phase = (c == '-') ? 0 : (c == '0' ? 1 : 2);
            continue;
        }
        st->error = true;
        return false;
    }
    return !st->error;
}

static int cmp_airline_accum(const void *pa, const void *pb) {
    const struct airline_accum *a = (const struct airline_accum *)pa;
    const struct airline_accum *b = (const struct airline_accum *)pb;
    if (b->flights != a->flights) return (int)b->flights - (int)a->flights;
    return strcmp(a->code, b->code);
}

static void finalize_airlines(struct flight_stream *st) {
    if (st->tmp_airline_count <= 0) return;
    qsort(st->tmp_airlines, (size_t)st->tmp_airline_count, sizeof(st->tmp_airlines[0]), cmp_airline_accum);
    int n = st->tmp_airline_count < AIRLINE_CAP ? st->tmp_airline_count : AIRLINE_CAP;
    st->candidate.airline_count = n;
    for (int i = 0; i < n; ++i) {
        struct airline_accum *src = &st->tmp_airlines[i];
        struct airline_info *dst = &st->candidate.airlines[i];
        memset(dst, 0, sizeof(*dst));
        snprintf(dst->code, sizeof(dst->code), "%s", src->code);
        dst->flights = src->flights;
        if (src->t1_hits || src->t2_hits)
            snprintf(dst->terminal, sizeof(dst->terminal), "%s", src->t2_hits > src->t1_hits ? "T2" : "T1");
        else if (src->terminal[0])
            snprintf(dst->terminal, sizeof(dst->terminal), "%s", src->terminal);
        else
            snprintf(dst->terminal, sizeof(dst->terminal), "T1");

        // Pick up to 3 most frequent check-in aisles, then sort alphabetically and join with '/'
        for (int a = 0; a < src->aisle_n; ++a)
            for (int b = a + 1; b < src->aisle_n; ++b)
                if (src->aisle_hits[b] > src->aisle_hits[a] ||
                    (src->aisle_hits[b] == src->aisle_hits[a] && strcmp(src->aisle_tok[a], src->aisle_tok[b]) > 0)) {
                    char tmp[4];
                    uint16_t th = src->aisle_hits[a];
                    memcpy(tmp, src->aisle_tok[a], sizeof(tmp));
                    memcpy(src->aisle_tok[a], src->aisle_tok[b], sizeof(tmp));
                    memcpy(src->aisle_tok[b], tmp, sizeof(tmp));
                    src->aisle_hits[a] = src->aisle_hits[b];
                    src->aisle_hits[b] = th;
                }
        int keep = src->aisle_n < 3 ? src->aisle_n : 3;
        for (int a = 0; a < keep; ++a)
            for (int b = a + 1; b < keep; ++b)
                if (strcmp(src->aisle_tok[a], src->aisle_tok[b]) > 0) {
                    char tmp[4];
                    memcpy(tmp, src->aisle_tok[a], sizeof(tmp));
                    memcpy(src->aisle_tok[a], src->aisle_tok[b], sizeof(tmp));
                    memcpy(src->aisle_tok[b], tmp, sizeof(tmp));
                }
        if (keep == 0) {
            snprintf(dst->aisles, sizeof(dst->aisles), "--");
        } else {
            size_t used = 0;
            for (int a = 0; a < keep; ++a) {
                int added = snprintf(dst->aisles + used, sizeof(dst->aisles) - used,
                                     "%s%s", a ? "/" : "", src->aisle_tok[a]);
                if (added > 0 && used + (size_t)added < sizeof(dst->aisles))
                    used += (size_t)added;
            }
        }
    }
}

bool flight_stream_finish(struct flight_stream *st, struct schedule *out) {
    if (!st || st->error || st->lex != LEX_NONE || st->depth != 0 || st->expect != EXP_EOF)
        return false;
    if (!st->valid || st->matched_buckets <= 0) return false;
    if (st->total_list_count > 0 && st->total_usable <= 0) return false;
    finalize_airlines(st);
    *out = st->candidate;
    return true;
}

bool flight_parse(const char *json, size_t length, enum board b, time_t now, struct schedule *out) {
    if (!json) return false;
    struct flight_stream *st = flight_stream_new(b, now);
    if (!st) return false;
    bool ok = flight_stream_feed(st, json, length) && flight_stream_finish(st, out);
    flight_stream_free(st);
    return ok;
}

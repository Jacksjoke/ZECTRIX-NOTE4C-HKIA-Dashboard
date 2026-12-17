#include "screen.h"
#include "qr/qrcodegen.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "font.inc"

enum ink { BLACK, WHITE, YELLOW, RED };
static const char *const tabs[] = {
    [PAGE_DEPARTURES] = "PAX DEP",
    [PAGE_ARRIVALS]   = "PAX ARR",
    [PAGE_AIRLINES]   = "AIRLINES",
    [PAGE_MAPS]       = "MAPS",
    [PAGE_WEATHER]    = "WEATHER",
};

/* --- Low-level 4-color SSD2683 drawing primitives --- */

static void pixel(uint8_t *fb, int x, int y, enum ink ink) {
    if ((unsigned)x >= SCREEN_W || (unsigned)y >= SCREEN_H) return;
    uint8_t *v = &fb[(y * SCREEN_W + x) / 4];
    int shift = 6 - 2 * (x % 4);
    *v = (uint8_t)((*v & ~(3u << shift)) | ((unsigned)ink << shift));
}

static void rect(uint8_t *fb, int x, int y, int w, int h, enum ink ink) {
    if (w <= 0 || h <= 0) return;
    if (x == 0 && w == SCREEN_W && y >= 0 && y + h <= SCREEN_H) {
        memset(fb + y * (SCREEN_W / 4), ink * 0x55, (size_t)h * (SCREEN_W / 4));
        return;
    }
    for (int j = y; j < y + h; ++j)
        for (int i = x; i < x + w; ++i) pixel(fb, i, j, ink);
}

static void box_outline(uint8_t *fb, int x, int y, int w, int h, int t, enum ink ink) {
    rect(fb, x, y, w, t, ink);
    rect(fb, x, y + h - t, w, t, ink);
    rect(fb, x, y, t, h, ink);
    rect(fb, x + w - t, y, t, h, ink);
}

static void pill(uint8_t *fb, int x, int y, int w, int h, enum ink fill, bool bordered, enum ink border) {
    if (w < 3 || h < 3) return;
    rect(fb, x + 1, y, w - 2, h, fill);
    rect(fb, x, y + 1, w, h - 2, fill);
    if (bordered) {
        rect(fb, x + 1, y, w - 2, 1, border);
        rect(fb, x + 1, y + h - 1, w - 2, 1, border);
        rect(fb, x, y + 1, 1, h - 2, border);
        rect(fb, x + w - 1, y + 1, 1, h - 2, border);
    }
}

static void dotted_h(uint8_t *fb, int x, int y, int w, enum ink ink) {
    for (int i = x; i < x + w; i += 3) pixel(fb, i, y, ink);
}

static void draw_line(uint8_t *fb, int x0, int y0, int x1, int y1, int thick, enum ink ink) {
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int r0 = thick / 2;
    for (;;) {
        if (thick <= 1) pixel(fb, x0, y0, ink);
        else rect(fb, x0 - r0, y0 - r0, thick, thick, ink);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void draw_circle(uint8_t *fb, int cx, int cy, int r, enum ink ink) {
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        pixel(fb, cx + x, cy + y, ink); pixel(fb, cx + y, cy + x, ink);
        pixel(fb, cx - y, cy + x, ink); pixel(fb, cx - x, cy + y, ink);
        pixel(fb, cx - x, cy - y, ink); pixel(fb, cx - y, cy - x, ink);
        pixel(fb, cx + y, cy - x, ink); pixel(fb, cx + x, cy - y, ink);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

static void fill_circle(uint8_t *fb, int cx, int cy, int r, enum ink ink) {
    for (int dy = -r; dy <= r; ++dy)
        for (int dx = -r; dx <= r; ++dx)
            if (dx * dx + dy * dy <= r * r) pixel(fb, cx + dx, cy + dy, ink);
}

static int edge_fn(int ax, int ay, int bx, int by, int px, int py) {
    return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}

static void fill_triangle(uint8_t *fb, int x0, int y0, int x1, int y1, int x2, int y2, enum ink ink) {
    int minx = x0 < x1 ? (x0 < x2 ? x0 : x2) : (x1 < x2 ? x1 : x2);
    int maxx = x0 > x1 ? (x0 > x2 ? x0 : x2) : (x1 > x2 ? x1 : x2);
    int miny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
    int maxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
    for (int y = miny; y <= maxy; ++y) {
        for (int x = minx; x <= maxx; ++x) {
            int e0 = edge_fn(x0, y0, x1, y1, x, y);
            int e1 = edge_fn(x1, y1, x2, y2, x, y);
            int e2 = edge_fn(x2, y2, x0, y0, x, y);
            if ((e0 >= 0 && e1 >= 0 && e2 >= 0) || (e0 <= 0 && e1 <= 0 && e2 <= 0))
                pixel(fb, x, y, ink);
        }
    }
}

struct pt { int x, y; };

static void fill_poly(uint8_t *fb, const struct pt *pts, int n, enum ink ink) {
    int miny = pts[0].y, maxy = pts[0].y;
    for (int i = 1; i < n; ++i) {
        if (pts[i].y < miny) miny = pts[i].y;
        if (pts[i].y > maxy) maxy = pts[i].y;
    }
    int nodes[24];
    for (int y = miny; y <= maxy; ++y) {
        int count = 0;
        for (int i = 0, j = n - 1; i < n; j = i++) {
            int yi = pts[i].y, yj = pts[j].y;
            if ((yi < y && yj >= y) || (yj < y && yi >= y)) {
                if (count < 24)
                    nodes[count++] = pts[i].x + (y - yi) * (pts[j].x - pts[i].x) / (yj - yi);
            }
        }
        for (int i = 1; i < count; ++i) {
            int v = nodes[i], k = i - 1;
            while (k >= 0 && nodes[k] > v) { nodes[k + 1] = nodes[k]; --k; }
            nodes[k + 1] = v;
        }
        for (int i = 0; i + 1 < count; i += 2)
            rect(fb, nodes[i], y, nodes[i + 1] - nodes[i] + 1, 1, ink);
    }
}

/* --- Typography helpers --- */

static int width(const struct font *f, const char *s) {
    int w = 0;
    for (; *s; ++s) {
        unsigned c = (unsigned char)*s;
        w += f->glyphs[(c >= 32 && c <= 126 ? c : '?') - 32].advance;
    }
    return w;
}

// Coordinates are baseline aligned. Columns clip at their own right edge.
static int label(uint8_t *fb, int x, int y, int end, const struct font *f, enum ink ink, const char *s) {
    for (; *s; ++s) {
        unsigned c = (unsigned char)*s;
        const struct glyph *g = &f->glyphs[(c >= 32 && c <= 126 ? c : '?') - 32];
        if (x + g->advance > end) break;
        int stride = (g->w + 7) / 8;
        for (int j = 0; j < g->h; ++j)
            for (int i = 0; i < g->w; ++i)
                if (f->data[g->offset + j * stride + i / 8] & (0x80 >> (i % 8)))
                    pixel(fb, x + i + g->left, y + j + g->top, ink);
        x += g->advance;
    }
    return x;
}

static void center_label(uint8_t *fb, int cx, int y, const struct font *f, enum ink ink, const char *s) {
    int w = width(f, s);
    label(fb, cx - w / 2, y, SCREEN_W, f, ink, s);
}

static void fit_label(uint8_t *fb, int x, int y, int end, const struct font *primary,
                      enum ink ink, const char *text) {
    if (width(primary, text) <= end - x) {
        label(fb, x, y, end, primary, ink, text);
    } else if (width(&f14, text) <= end - x) {
        label(fb, x, y, end, &f14, ink, text);
    } else {
        int pen = label(fb, x, y, end - width(&f14, "..."), &f14, ink, text);
        label(fb, pen, y, end, &f14, ink, "...");
    }
}

static void fit_center_pill(uint8_t *fb, int x, int w, int y, const struct font *primary,
                            enum ink ink, const char *text) {
    const struct font *f = width(primary, text) <= w - 4 ? primary : &f14;
    int tw = width(f, text);
    if (tw <= w - 4) label(fb, x + (w - tw) / 2, y, x + w - 1, f, ink, text);
    else fit_label(fb, x + 2, y, x + w - 2, &f14, ink, text);
}

static void local_format(char *buf, size_t n, const char *fmt, time_t t) {
    struct tm local;
    localtime_r(&t, &local);
    strftime(buf, n, fmt, &local);
}

/* --- Unified Aviation Chrome --- */

static enum auto_mode current_auto_mode = AUTO_OFF;

void screen_auto_mode(enum auto_mode mode) {
    current_auto_mode = mode;
}

static void masthead(uint8_t *fb, const char *badge, bool show_auto) {
    memset(fb, 0x55, FRAME_BYTES);
    rect(fb, 0, 0, SCREEN_W, 25, BLACK);
    pill(fb, 6, 4, 36, 17, YELLOW, false, YELLOW);
    center_label(fb, 24, 17, &f14, BLACK, "HKG");
    label(fb, 48, 18, 220, &f18, WHITE, "HKIA Flight Info");
    int right_edge = 318;
    if (badge && *badge) {
        int bw = width(&f14, badge) + 10;
        int bx = right_edge - bw;
        pill(fb, bx, 5, bw, 15, YELLOW, false, YELLOW);
        center_label(fb, bx + bw / 2, 17, &f14, BLACK, badge);
        right_edge = bx - 5;
    }
    if (show_auto && current_auto_mode != AUTO_OFF) {
        const char *tag = "AUTO";
        int aw = width(&f14, tag) + 10;
        int ax = right_edge - aw;
        if (current_auto_mode == AUTO_ACTIVE) {
            pill(fb, ax, 5, aw, 15, YELLOW, false, YELLOW);
            center_label(fb, ax + aw / 2, 17, &f14, BLACK, tag);
        } else {
            // AUTO_PAUSED: hollow yellow-bordered badge while 10-min manual hold counts down
            pill(fb, ax, 5, aw, 15, BLACK, true, YELLOW);
            center_label(fb, ax + aw / 2, 17, &f14, YELLOW, tag);
        }
    }
}

void screen_battery(uint8_t *fb, int percent) {
    char text[8] = "--%";
    rect(fb, 322, 0, 78, 25, BLACK);
    rect(fb, 325, 7, 22, 11, WHITE);
    rect(fb, 347, 10, 2, 5, WHITE);
    rect(fb, 327, 9, 18, 7, BLACK);
    if (percent >= 0 && percent <= 100) {
        int fill = (percent * 16 + 50) / 100;
        rect(fb, 328, 10, fill, 5, percent <= 15 ? RED : YELLOW);
        snprintf(text, sizeof(text), "%d%%", percent);
    }
    label(fb, 394 - width(&f16, text), 18, 396, &f16, WHITE, text);
}

static void page_header_badge(uint8_t *fb, enum page page, const char *badge) {
    masthead(fb, badge, true);
    for (int i = 0; i < PAGE_COUNT; ++i) {
        int left = i * SCREEN_W / PAGE_COUNT, right = (i + 1) * SCREEN_W / PAGE_COUNT;
        if ((enum page)i == page) {
            rect(fb, left, 25, right - left, 19, YELLOW);
            rect(fb, left, 41, right - left, 3, BLACK);
        } else if (i > 0 && (enum page)(i - 1) != page) {
            rect(fb, left, 28, 1, 13, BLACK);
        }
        center_label(fb, (left + right) / 2, 39, &f16, BLACK, tabs[i]);
    }
    rect(fb, 0, 44, SCREEN_W, 1, BLACK);
}

static void page_header(uint8_t *fb, enum page page) {
    page_header_badge(fb, page, page == PAGE_MAPS ? "OFFLINE" : NULL);
}

static void setup_header(uint8_t *fb, const char *title) {
    masthead(fb, "PORTAL", false);
    rect(fb, 0, 25, SCREEN_W, 20, YELLOW);
    label(fb, 8, 40, 392, &f16, BLACK, title);
    rect(fb, 0, 44, SCREEN_W, 1, BLACK);
}

static void footer(uint8_t *fb, const char *left, const char *right, int page_idx, int page_total, bool warning) {
    rect(fb, 0, 278, SCREEN_W, 22, warning ? YELLOW : WHITE);
    rect(fb, 0, 278, SCREEN_W, 1, BLACK);
    int left_limit = 392;
    if (*right) {
        int rw = width(&f14, right) + 14;
        int rx = 394 - rw;
        pill(fb, rx, 281, rw, 16, BLACK, false, BLACK);
        center_label(fb, rx + rw / 2, 294, &f14, YELLOW, right);
        left_limit = rx - 6;
    }
    if (page_total > 1) {
        int dots_w = page_total * 9;
        int dx = left_limit - dots_w - 2;
        for (int i = 0; i < page_total; ++i) {
            int px = dx + i * 9;
            if (i == page_idx) rect(fb, px, 286, 6, 6, BLACK);
            else {
                rect(fb, px, 286, 6, 6, warning ? YELLOW : WHITE);
                box_outline(fb, px, 286, 6, 6, 1, BLACK);
            }
        }
        left_limit = dx - 6;
    }
    label(fb, 8, 294, left_limit, &f14, BLACK, left);
}

/* --- Page 1 & 2: HKIA FIDS Flight Board (9 spacious rows with badges) --- */

static bool urgent_pill_status(const char *s) {
    return !strncasecmp(s, "cancel", 6) || !strncasecmp(s, "divert", 6) ||
           !strncasecmp(s, "final call", 10) || !strncasecmp(s, "gate closed", 11);
}

static bool boarding_status(const char *s) {
    return !strncasecmp(s, "boarding", 8);
}

void screen_board(uint8_t *fb, enum board b, const struct schedule *s, int first,
                  const char *error, time_t now, time_t footer_stamp) {
    bool arrival = is_arrival(b);
    page_header(fb, arrival ? PAGE_ARRIVALS : PAGE_DEPARTURES);
    char text[100];
    if (s->count) {
        int end = first + ROWS < s->count ? first + ROWS : s->count;
        char day[12], previous_day[12];
        local_format(previous_day, sizeof(previous_day), "%d %b", flight_time(&s->rows[first]));
        local_format(day, sizeof(day), "%d %b", flight_time(&s->rows[end - 1]));
        bool overnight = strcmp(day, previous_day) != 0;

        bool has_terminal = false;
        for (int i = first; i < end; ++i)
            if (s->rows[i].terminal[0]) { has_terminal = true; break; }

        int flight_x = 56;
        int route_x = 122;
        int fac_x = has_terminal ? 194 : 226;
        int fac_w = 38;
        int status_x = 274;

        label(fb, 8, 57, flight_x - 3, &f14, BLACK, previous_day);
        label(fb, flight_x, 57, route_x - 3, &f14, BLACK, "Flight");
        label(fb, route_x, 57, fac_x - 3, &f14, BLACK, arrival ? "From" : "To");
        center_label(fb, fac_x + fac_w / 2, 57, &f14, BLACK, arrival ? "Belt" : "Gate");
        if (has_terminal) center_label(fb, 250, 57, &f14, BLACK, "Term");
        label(fb, status_x, 57, 394, &f14, BLACK, arrival ? "ETA / Status" : "Status");
        rect(fb, 6, 60, 388, 2, BLACK);

        int row_h = overnight ? 22 : 23;
        int y = 63;
        for (int i = first; i < end; ++i) {
            const struct flight *r = &s->rows[i];
            time_t at = flight_time(r);
            local_format(day, sizeof(day), "%d %b", at);
            bool new_day = strcmp(day, previous_day) != 0;
            if (new_day) {
                rect(fb, 6, y + 6, 388, 1, BLACK);
                int dw = width(&f14, day) + 10;
                pill(fb, 6, y, dw, 13, YELLOW, true, BLACK);
                center_label(fb, 6 + dw / 2, y + 11, &f14, BLACK, day);
                strcpy(previous_day, day);
                y += 14;
            } else if (i > first) {
                dotted_h(fb, 6, y, 388, BLACK);
            }

            int baseline = y + (overnight ? 16 : 17);
            local_format(text, sizeof(text), "%H:%M", at);
            label(fb, 8, baseline, flight_x - 3, &f18, BLACK, text);
            fit_label(fb, flight_x, baseline, route_x - 3, &f18, BLACK, r->number);
            fit_label(fb, route_x, baseline, fac_x - 4, &f16, BLACK, r->route);

            bool is_urgent = urgent_pill_status(r->status);
            bool is_board = boarding_status(r->status);
            bool fac_hot = is_board || is_urgent || (arrival && r->estimate);
            if (strcmp(r->facility, "--") != 0) {
                pill(fb, fac_x, y + 3, fac_w, row_h - 6, fac_hot ? YELLOW : WHITE, true, BLACK);
                fit_center_pill(fb, fac_x, fac_w, baseline - 1, &f16, BLACK, r->facility);
            } else {
                center_label(fb, fac_x + fac_w / 2, baseline, &f16, BLACK, "--");
            }

            if (has_terminal && r->terminal[0])
                fit_center_pill(fb, 236, 28, baseline - 1, &f14, BLACK, r->terminal);

            const char *status = r->status;
            bool delayed = flight_alert(status) || r->estimate > r->scheduled;
            if (arrival && r->estimate) {
                local_format(text, sizeof(text), "ETA %H:%M", r->estimate);
                status = text;
            } else if (r->estimate) {
                char scheduled[24];
                local_format(scheduled, sizeof(scheduled), "%d %b", r->scheduled);
                bool same_day = strcmp(day, scheduled) == 0;
                local_format(scheduled, sizeof(scheduled), same_day ? "%H:%M" : "%d/%m %H:%M", r->scheduled);
                snprintf(text, sizeof(text), "Was %s", scheduled);
                status = text;
            }

            if (is_urgent) {
                pill(fb, status_x, y + 3, 120, row_h - 6, RED, false, RED);
                fit_center_pill(fb, status_x, 120, baseline - 1, &f14, WHITE, status);
            } else if (is_board) {
                pill(fb, status_x, y + 3, 120, row_h - 6, YELLOW, true, BLACK);
                fit_center_pill(fb, status_x, 120, baseline - 1, &f14, BLACK, status);
            } else if (strcmp(status, "Scheduled") != 0) {
                if (delayed) {
                    rect(fb, status_x, y + 4, 3, row_h - 8, RED);
                    fit_label(fb, status_x + 6, baseline - 1, 394, &f16, RED, status);
                } else {
                    rect(fb, status_x, y + 4, 3, row_h - 8, YELLOW);
                    fit_label(fb, status_x + 6, baseline - 1, 394, &f16, BLACK, status);
                }
            }
            y += row_h;
        }
    } else {
        bool waiting = !s->fetched;
        const char *empty = error ? "No upcoming flights in cache" : "No upcoming flights";
        label(fb, 14, 152, 391, &f27, BLACK, waiting ? "Waiting for flight data" : empty);
        label(fb, 15, 178, 391, &f18, BLACK, "The board refreshes automatically.");
    }
    screen_board_footer(fb, s, first, error, now, footer_stamp);
}

void screen_board_footer(uint8_t *fb, const struct schedule *s, int first, const char *error,
                         time_t now, time_t footer_stamp) {
    char text[100], stamp[32], range[40] = "";
    int page_idx = 0, page_total = 0;
    if (s->count) {
        int end = first + ROWS < s->count ? first + ROWS : s->count;
        page_total = (s->count + ROWS - 1) / ROWS;
        page_idx = first / ROWS;
        snprintf(range, sizeof(range), "%d-%d/%d%s", first + 1, end, s->count,
                 s->count > ROWS && !error ? " >" : "");
    }
    bool aged = s->published && (now - s->published > 15 * 60 || s->published > now + 5 * 60);
    const char *state = error ? error : (aged ? "STALE FEED" : (s->published ? "HKIA" : "FETCHED"));
    snprintf(text, sizeof(text), "%s", state);
    if (s->fetched) {
        local_format(stamp, sizeof(stamp), "%d %b %H:%M HKT", footer_stamp);
        snprintf(text, sizeof(text), "%s  |  %s", state, stamp);
    }
    footer(fb, text, range, page_idx, page_total, error || aged);
}

/* --- Page 3: HKIA Airlines & Check-in Aisle Directory (Live + Offline Guide) --- */

struct carrier_name { const char *code; const char *name; const char *region; };
static const struct carrier_name carrier_names[] = {
    {"CX", "Cathay Pacific",     "HK"},
    {"UO", "HK Express",         "HK"},
    {"HX", "Hong Kong Airlines", "HK"},
    {"HB", "Greater Bay Air",    "HK"},
    {"CA", "Air China",          "China"},
    {"MU", "China Eastern",      "China"},
    {"CZ", "China Southern",     "China"},
    {"ZH", "Shenzhen Airlines",  "China"},
    {"MF", "XiamenAir",          "China"},
    {"FM", "Shanghai Airlines",  "China"},
    {"HO", "Juneyao Air",        "China"},
    {"HU", "Hainan Airlines",    "China"},
    {"3U", "Sichuan Airlines",   "China"},
    {"SC", "Shandong Airlines",  "China"},
    {"GJ", "Loong Air",          "China"},
    {"9C", "Spring Airlines",    "China"},
    {"GS", "Tianjin Airlines",   "China"},
    {"KN", "China United",       "China"},
    {"TV", "Tibet Airlines",     "China"},
    {"AQ", "9 Air",              "China"},
    {"NX", "Air Macau",          "Macau"},
    {"BR", "EVA Air",            "Taiwan"},
    {"CI", "China Airlines",     "Taiwan"},
    {"JX", "STARLUX Airlines",   "Taiwan"},
    {"AE", "Mandarin Airlines",  "Taiwan"},
    {"IT", "Tigerair Taiwan",    "Taiwan"},
    {"JL", "Japan Airlines",     "Japan"},
    {"NH", "ANA",                "Japan"},
    {"MM", "Peach Aviation",     "Japan"},
    {"NQ", "Air Japan",          "Japan"},
    {"KE", "Korean Air",         "Korea"},
    {"OZ", "Asiana Airlines",    "Korea"},
    {"7C", "Jeju Air",           "Korea"},
    {"TW", "T'way Air",          "Korea"},
    {"LJ", "Jin Air",            "Korea"},
    {"ZE", "Eastar Jet",         "Korea"},
    {"BX", "Air Busan",          "Korea"},
    {"YP", "Air Premia",         "Korea"},
    {"SQ", "Singapore Airlines", "SE Asia"},
    {"TR", "Scoot",              "SE Asia"},
    {"TG", "Thai Airways",       "SE Asia"},
    {"FD", "Thai AirAsia",       "SE Asia"},
    {"SL", "Thai Lion Air",      "SE Asia"},
    {"PG", "Bangkok Airways",    "SE Asia"},
    {"VZ", "Thai VietJet",       "SE Asia"},
    {"MH", "Malaysia Airlines",  "SE Asia"},
    {"AK", "AirAsia",            "SE Asia"},
    {"OD", "Batik Air MY",       "SE Asia"},
    {"PR", "Philippine Air",     "SE Asia"},
    {"5J", "Cebu Pacific",       "SE Asia"},
    {"Z2", "AirAsia PH",         "SE Asia"},
    {"VN", "Vietnam Airlines",   "SE Asia"},
    {"VJ", "VietJet Air",        "SE Asia"},
    {"GA", "Garuda Indonesia",   "SE Asia"},
    {"ID", "Batik Air ID",       "SE Asia"},
    {"BI", "Royal Brunei",       "SE Asia"},
    {"KR", "Cambodia Airways",   "SE Asia"},
    {"AI", "Air India",          "S.Asia"},
    {"6E", "IndiGo",             "S.Asia"},
    {"UL", "SriLankan",          "S.Asia"},
    {"RA", "Nepal Airlines",     "S.Asia"},
    {"BG", "Biman Bangladesh",   "S.Asia"},
    {"EK", "Emirates",           "MidEast"},
    {"QR", "Qatar Airways",      "MidEast"},
    {"EY", "Etihad Airways",     "MidEast"},
    {"GF", "Gulf Air",           "MidEast"},
    {"QF", "Qantas",             "Oceania"},
    {"NZ", "Air New Zealand",    "Oceania"},
    {"FJ", "Fiji Airways",       "Oceania"},
    {"PX", "Air Niugini",        "Oceania"},
    {"BA", "British Airways",    "Europe"},
    {"LH", "Lufthansa",          "Europe"},
    {"LX", "SWISS",              "Europe"},
    {"AF", "Air France",         "Europe"},
    {"KL", "KLM",                "Europe"},
    {"AY", "Finnair",            "Europe"},
    {"TK", "Turkish Airlines",   "Europe"},
    {"SU", "Aeroflot",           "Europe"},
    {"UA", "United Airlines",    "N.Amer"},
    {"AC", "Air Canada",         "N.Amer"},
    {"DL", "Delta Air Lines",    "N.Amer"},
    {"AA", "American Airlines",  "N.Amer"},
    {"ET", "Ethiopian Air",      "Africa"},
    {"OM", "MIAT Mongolian",     "N.Asia"},
    {"KC", "Air Astana",         "C.Asia"},
    {"S7", "S7 Airlines",        "N.Asia"},
};

// Curated HKIA fallback directory (verified against T1 & T2 check-in aisles) when offline.
static const struct airline_info fallback_airlines[] = {
    {"CX", "T1", "A/C/D", 0}, {"UO", "T2", "U",     0}, {"HX", "T2", "Q/R",   0},
    {"HB", "T2", "Q/S",   0}, {"MU", "T1", "J",     0}, {"CA", "T1", "J",     0},
    {"BR", "T1", "E",     0}, {"CI", "T1", "F",     0}, {"5J", "T2", "R",     0},
    {"SQ", "T1", "F",     0}, {"TG", "T1", "H",     0}, {"PR", "T1", "F",     0},
    {"UA", "T1", "G",     0}, {"EK", "T1", "G",     0}, {"KE", "T1", "G",     0},
    {"NH", "T1", "E",     0}, {"JL", "T1", "G",     0}, {"AK", "T2", "V",     0},
    {"QR", "T1", "E",     0}, {"OZ", "T1", "E",     0}, {"MH", "T1", "H",     0},
    {"JX", "T1", "H",     0}, {"QF", "T1", "J",     0}, {"BA", "T1", "J",     0},
    {"LH", "T1", "F",     0}, {"LX", "T1", "F",     0}, {"AF", "T1", "D",     0},
};

static const struct carrier_name *find_carrier(const char *code) {
    for (unsigned i = 0; i < sizeof(carrier_names) / sizeof(carrier_names[0]); ++i)
        if (!strcasecmp(carrier_names[i].code, code)) return &carrier_names[i];
    return NULL;
}

static bool is_hk_home_carrier(const char *code) {
    return !strcasecmp(code, "CX") || !strcasecmp(code, "UO") ||
           !strcasecmp(code, "HX") || !strcasecmp(code, "HB");
}

int screen_airlines_count(const struct schedule *dep) {
    if (dep && dep->airline_count > 0) return dep->airline_count;
    return (int)(sizeof(fallback_airlines) / sizeof(fallback_airlines[0]));
}

void screen_airlines(uint8_t *fb, const struct schedule *dep, int first,
                     const char *error, time_t now) {
    bool live = dep && dep->airline_count > 0;
    const struct airline_info *list = live ? dep->airlines : fallback_airlines;
    int total = screen_airlines_count(dep);
    if (first < 0) first = 0;
    if (first >= total) first = ((total - 1) / AIRLINE_ROWS) * AIRLINE_ROWS;

    page_header_badge(fb, PAGE_AIRLINES, live ? NULL : "GUIDE");

    // Column headers
    center_label(fb, 28, 57, &f14, BLACK, "Code");
    label(fb, 55, 57, 224, &f14, BLACK, "Airline");
    center_label(fb, 244, 57, &f14, BLACK, "Term");
    center_label(fb, 304, 57, &f14, BLACK, "Check-in");
    const char *rcol = live ? "Deps" : "Region";
    label(fb, 392 - width(&f14, rcol), 57, 394, &f14, BLACK, rcol);
    rect(fb, 6, 60, 388, 2, BLACK);

    int end = first + AIRLINE_ROWS < total ? first + AIRLINE_ROWS : total;
    const int row_h = 23;
    int y = 63;
    for (int i = first; i < end; ++i) {
        const struct airline_info *a = &list[i];
        if (i > first) dotted_h(fb, 6, y, 388, BLACK);

        int py = y + 3;
        int base = y + 17;

        // IATA Code badge (Solid black/yellow for HK home carriers, white bordered for others)
        bool hk = is_hk_home_carrier(a->code);
        pill(fb, 8, py, 40, 17, hk ? BLACK : WHITE, !hk, BLACK);
        center_label(fb, 28, base, &f14, hk ? YELLOW : BLACK, a->code);

        // Airline name
        const struct carrier_name *cn = find_carrier(a->code);
        char fallback_name[24];
        const char *name = cn ? cn->name : (snprintf(fallback_name, sizeof(fallback_name), "Airline %s", a->code), fallback_name);
        fit_label(fb, 55, base, 224, &f16, BLACK, name);

        // Terminal badge (Red warning pill for T2, clean white bordered pill for T1)
        bool is_t2 = !strcasecmp(a->terminal, "T2");
        pill(fb, 228, py, 32, 17, is_t2 ? RED : WHITE, !is_t2, BLACK);
        center_label(fb, 244, base, &f14, is_t2 ? WHITE : BLACK, a->terminal[0] ? a->terminal : "T1");

        // Yellow Check-in Aisle pill
        if (a->aisles[0] && strcmp(a->aisles, "--") != 0) {
            pill(fb, 268, py, 72, 17, YELLOW, true, BLACK);
            fit_center_pill(fb, 268, 72, base, &f14, BLACK, a->aisles);
        } else {
            center_label(fb, 304, base, &f14, BLACK, "--");
        }

        // Right column: Live departure count or region tag
        if (live) {
            char cnt[12];
            snprintf(cnt, sizeof(cnt), "%u", (unsigned)a->flights);
            label(fb, 392 - width(&f16, cnt), base, 394, &f16, BLACK, cnt);
        } else {
            const char *reg = cn ? cn->region : "--";
            label(fb, 392 - width(&f14, reg), base, 394, &f14, BLACK, reg);
        }
        y += row_h;
    }

    char left[96], stamp[32], range[40];
    int page_total = (total + AIRLINE_ROWS - 1) / AIRLINE_ROWS;
    int page_idx = first / AIRLINE_ROWS;
    snprintf(range, sizeof(range), "%d-%d/%d%s", first + 1, end, total, total > AIRLINE_ROWS ? " >" : "");
    bool aged = live && dep->published && (now - dep->published > 15 * 60 || dep->published > now + 5 * 60);
    if (live) {
        time_t ts = dep->published ? dep->published : dep->fetched;
        local_format(stamp, sizeof(stamp), "%d %b %H:%M HKT", ts);
        snprintf(left, sizeof(left), "%s  |  %s", error ? error : (aged ? "STALE" : "HKIA Check-in"), stamp);
    } else {
        snprintf(left, sizeof(left), "HKIA Check-in Guide  |  Hold UP/DN Page");
    }
    footer(fb, left, range, page_idx, page_total, live && (error || aged));
}

/* --- Page 4: HKIA Airfield Gate Map & Public Transport Diagram --- */

static void draw_station_node(uint8_t *fb, int cx, int cy, enum ink ring, enum ink core) {
    fill_circle(fb, cx, cy, 6, ring);
    fill_circle(fb, cx, cy, 4, WHITE);
    fill_circle(fb, cx, cy, 2, core);
}

static void draw_runway(uint8_t *fb, int x, int y, int w) {
    // Solid black tarmac strip (7px tall) with white piano-key thresholds & dashed centerline
    rect(fb, x, y, w, 7, BLACK);
    for (int k = 0; k < 3; ++k) {
        rect(fb, x + 3, y + 1 + k * 2, 6, 1, WHITE);
        rect(fb, x + w - 9, y + 1 + k * 2, 6, 1, WHITE);
    }
    for (int cx = x + 15; cx < x + w - 17; cx += 14) {
        int len = cx + 8 < x + w - 13 ? 8 : (x + w - 13 - cx);
        if (len > 0) rect(fb, cx, y + 3, len, 1, WHITE);
    }
}

static void draw_chamfer_building(uint8_t *fb, int x, int y, int w, int h, int c) {
    struct pt pts[8] = {
        {x + c, y},         {x + w - c, y},
        {x + w, y + c},     {x + w, y + h - c},
        {x + w - c, y + h}, {x + c, y + h},
        {x, y + h - c},     {x, y + c},
    };
    struct pt shadow[8];
    for (int i = 0; i < 8; ++i) { shadow[i].x = pts[i].x + 2; shadow[i].y = pts[i].y + 2; }
    fill_poly(fb, shadow, 8, BLACK);
    fill_poly(fb, pts, 8, WHITE);
    for (int i = 0; i < 8; ++i) {
        int j = (i + 1) % 8;
        draw_line(fb, pts[i].x, pts[i].y, pts[j].x, pts[j].y, 2, BLACK);
    }
}

static void draw_shadow_card(uint8_t *fb, int x, int y, int w, int h) {
    rect(fb, x + 2, y + 2, w, h, BLACK);
    rect(fb, x, y, w, h, WHITE);
    box_outline(fb, x, y, w, h, 2, BLACK);
}

static void draw_aircraft_mini(uint8_t *fb, int cx, int cy, enum ink ink) {
    // Sleek jet silhouette heading East along the taxiway under Sky Bridge
    rect(fb, cx - 6, cy - 1, 12, 2, ink);
    pixel(fb, cx + 6, cy, ink);
    draw_line(fb, cx + 2, cy, cx - 2, cy - 5, 2, ink);
    draw_line(fb, cx + 2, cy, cx - 2, cy + 5, 2, ink);
    draw_line(fb, cx - 5, cy, cx - 7, cy - 3, 1, ink);
    draw_line(fb, cx - 5, cy, cx - 7, cy + 3, 1, ink);
}

static void draw_icon_train(uint8_t *fb, int x, int y) {
    // Aerodynamic Airport Express train silhouette (18x12)
    rect(fb, x, y + 1, 13, 9, BLACK);
    rect(fb, x + 13, y + 2, 2, 8, BLACK);
    rect(fb, x + 15, y + 4, 2, 6, BLACK);
    rect(fb, x + 17, y + 6, 1, 4, BLACK);
    rect(fb, x + 1, y + 6, 15, 2, YELLOW);
    rect(fb, x + 2, y + 3, 4, 2, WHITE);
    rect(fb, x + 7, y + 3, 4, 2, WHITE);
    rect(fb, x + 12, y + 3, 2, 2, WHITE);
    rect(fb, x, y + 11, 18, 1, BLACK);
    pixel(fb, x + 3, y + 10, WHITE);
    pixel(fb, x + 13, y + 10, WHITE);
}

static void draw_icon_ferry(uint8_t *fb, int x, int y) {
    // SkyPier fast ferry + stylized sea ripples (22x14)
    rect(fb, x + 7, y, 3, 2, RED);
    rect(fb, x + 4, y + 2, 11, 4, YELLOW);
    box_outline(fb, x + 4, y + 2, 11, 4, 1, BLACK);
    rect(fb, x + 1, y + 6, 18, 4, BLACK);
    pixel(fb, x + 1, y + 9, WHITE);
    pixel(fb, x + 18, y + 9, WHITE);
    pixel(fb, x + 19, y + 6, BLACK);
    pixel(fb, x + 19, y + 7, BLACK);
    pixel(fb, x + 5, y + 7, WHITE);
    pixel(fb, x + 10, y + 7, WHITE);
    pixel(fb, x + 15, y + 7, WHITE);
    for (int i = 0; i < 20; i += 4) {
        rect(fb, x + i, y + 11, 2, 1, BLACK);
        rect(fb, x + i + 2, y + 12, 2, 1, BLACK);
    }
}

static void draw_icon_bus(uint8_t *fb, int x, int y) {
    // Yellow bus pictogram on dark header bar (16x11)
    pill(fb, x, y, 16, 9, YELLOW, false, YELLOW);
    rect(fb, x + 2, y + 2, 3, 3, BLACK);
    rect(fb, x + 6, y + 2, 3, 3, BLACK);
    rect(fb, x + 10, y + 2, 4, 3, BLACK);
    rect(fb, x + 3, y + 8, 3, 3, WHITE);
    pixel(fb, x + 4, y + 9, BLACK);
    rect(fb, x + 10, y + 8, 3, 3, WHITE);
    pixel(fb, x + 11, y + 9, BLACK);
}

static void draw_icon_taxi(uint8_t *fb, int x, int y) {
    // HK taxi silhouette with red roof sign on dark header bar (18x11)
    rect(fb, x + 6, y, 5, 2, RED);
    rect(fb, x + 4, y + 2, 9, 3, YELLOW);
    rect(fb, x + 5, y + 3, 3, 2, BLACK);
    rect(fb, x + 9, y + 3, 3, 2, BLACK);
    rect(fb, x + 1, y + 5, 16, 4, YELLOW);
    rect(fb, x + 3, y + 8, 3, 3, WHITE);
    pixel(fb, x + 4, y + 9, BLACK);
    rect(fb, x + 12, y + 8, 3, 3, WHITE);
    pixel(fb, x + 13, y + 9, BLACK);
}

static void gate_map(uint8_t *fb) {
    // 1. North Runway / Third Runway (07L / 25R) — HKIA Three-Runway System (3RS)
    draw_runway(fb, 10, 47, 344);
    label(fb, 10, 66, 48, &f14, BLACK, "07L");
    label(fb, 354 - width(&f14, "25R"), 66, 358, &f14, BLACK, "25R");

    // Aviation North compass rose (top-right)
    center_label(fb, 378, 56, &f14, RED, "N");
    fill_triangle(fb, 378, 58, 373, 66, 383, 66, RED);
    draw_line(fb, 373, 66, 378, 74, 1, BLACK);
    draw_line(fb, 383, 66, 378, 74, 1, BLACK);
    rect(fb, 368, 66, 4, 1, BLACK);
    rect(fb, 384, 66, 4, 1, BLACK);

    // 2. T2 Concourse (T2C — Boarding Gates opening in 2027, between 07L/25R & 07C/25C)
    draw_chamfer_building(fb, 94, 57, 206, 25, 4);
    const int t2c_stubs[] = {112, 136, 160, 184, 208, 232, 256, 280};
    for (unsigned i = 0; i < sizeof(t2c_stubs) / sizeof(t2c_stubs[0]); ++i)
        rect(fb, t2c_stubs[i], 55, 2, 2, BLACK);
    label(fb, 104, 75, 218, &f16, BLACK, "T2 Concourse");
    pill(fb, 218, 62, 72, 15, RED, false, RED);
    center_label(fb, 254, 75, &f14, WHITE, "Upcoming");

    // Planned 2027 underground APM tunnel (T2 <-> under Centre Runway <-> T2 Concourse)
    for (int xx = 303; xx < 362; xx += 6) rect(fb, xx, 70, 4, 3, RED);
    for (int yy = 70; yy < 150; yy += 6) rect(fb, 360, yy, 3, 4, RED);
    fill_triangle(fb, 361, 117, 356, 124, 366, 124, RED);
    draw_station_node(fb, 300, 71, BLACK, RED);

    // 3. Centre Runway (07C / 25C)
    draw_runway(fb, 10, 88, 336);
    label(fb, 10, 107, 48, &f14, BLACK, "07C");
    label(fb, 346 - width(&f14, "25C"), 107, 350, &f14, BLACK, "25C");

    // Subtle taxiway centerline entering under Sky Bridge + taxiing jet silhouette
    for (int tx = 140; tx < 172; tx += 5) rect(fb, tx, 141, 2, 1, BLACK);
    draw_aircraft_mini(fb, 156, 141, BLACK);

    // North Satellite Concourse (13-21) + Jetbridge stubs
    draw_chamfer_building(fb, 138, 97, 86, 31, 4);
    const int sat_gates[] = {150, 168, 194, 212};
    for (unsigned i = 0; i < sizeof(sat_gates) / sizeof(sat_gates[0]); ++i)
        rect(fb, sat_gates[i], 95, 2, 2, BLACK);
    center_label(fb, 181, 109, &f14, BLACK, "Satellite");
    pill(fb, 155, 112, 52, 14, YELLOW, true, BLACK);
    center_label(fb, 181, 124, &f14, BLACK, "13-21");

    // Elevated Yellow Sky Bridge spanning over the taxiway
    rect(fb, 176, 128, 14, 29, BLACK);
    rect(fb, 174, 128, 14, 28, YELLOW);
    box_outline(fb, 174, 128, 14, 28, 1, BLACK);
    for (int yy = 133; yy < 153; yy += 5) rect(fb, 177, yy, 8, 1, BLACK);
    label(fb, 194, 142, 258, &f14, BLACK, "Sky Bridge");
    label(fb, 194, 153, 258, &f14, RED, "~5m walk");

    // Midfield Concourse (West) + Jetbridge stubs
    draw_chamfer_building(fb, 10, 150, 68, 60, 5);
    const int mf_gates[] = {24, 44, 64};
    for (unsigned i = 0; i < sizeof(mf_gates) / sizeof(mf_gates[0]); ++i) {
        rect(fb, mf_gates[i], 147, 2, 3, BLACK);
        rect(fb, mf_gates[i], 212, 2, 3, BLACK);
    }
    center_label(fb, 44, 167, &f16, BLACK, "Midfield");
    pill(fb, 16, 188, 56, 15, YELLOW, true, BLACK);
    center_label(fb, 44, 201, &f14, BLACK, "201-230");

    // Iconic HKIA Terminal 1 Y-Shaped Concourse with East Main Hall + architectural shadow
    static const struct pt t1_poly[14] = {
        { 96, 128}, {118, 128}, {160, 156}, {268, 156}, {268, 150}, {310, 150},
        {310, 210}, {268, 210}, {268, 206}, {160, 206}, {118, 232}, { 96, 232},
        {130, 192}, {130, 166},
    };
    struct pt t1_shadow[14];
    for (int i = 0; i < 14; ++i) { t1_shadow[i].x = t1_poly[i].x + 2; t1_shadow[i].y = t1_poly[i].y + 2; }
    fill_poly(fb, t1_shadow, 14, BLACK);
    fill_poly(fb, t1_poly, 14, WHITE);
    for (int i = 0; i < 14; ++i) {
        int j = (i + 1) % 14;
        draw_line(fb, t1_poly[i].x, t1_poly[i].y, t1_poly[j].x, t1_poly[j].y, 2, BLACK);
    }
    // Miniature jetbridge gate stubs along T1 Central & Y-piers
    const int t1_stubs[] = {200, 220, 240, 258};
    for (unsigned i = 0; i < sizeof(t1_stubs) / sizeof(t1_stubs[0]); ++i) {
        rect(fb, t1_stubs[i], 153, 2, 3, BLACK);
        rect(fb, t1_stubs[i], 208, 2, 3, BLACK);
    }
    // NW & SW wing jetbridge ticks
    draw_line(fb, 105, 139, 101, 142, 2, BLACK);
    draw_line(fb, 116, 152, 112, 155, 2, BLACK);
    draw_line(fb, 105, 221, 101, 218, 2, BLACK);
    draw_line(fb, 116, 208, 112, 205, 2, BLACK);

    // Terminal 1 East Hall Level 4 Remote Bus Gates: 511-515 (North) & 520-524 (South)
    center_label(fb, 290, 118, &f14, BLACK, "L4 Bus");
    pill(fb, 262, 122, 56, 15, BLACK, false, BLACK);
    center_label(fb, 290, 135, &f14, YELLOW, "511-515");
    for (int yy = 138; yy < 150; yy += 3) rect(fb, 289, yy, 2, 2, BLACK);

    for (int yy = 212; yy < 220; yy += 3) rect(fb, 289, yy, 2, 2, BLACK);
    pill(fb, 262, 220, 56, 15, BLACK, false, BLACK);
    center_label(fb, 290, 233, &f14, YELLOW, "520-524");
    label(fb, 257 - width(&f14, "L4 Bus"), 233, 259, &f14, BLACK, "L4 Bus");

    // Terminal 1 internal zone labels & gate pills
    center_label(fb, 157, 170, &f16, BLACK, "T1 West");
    pill(fb, 133, 188, 48, 15, YELLOW, true, BLACK);
    center_label(fb, 157, 201, &f14, BLACK, "40-80");

    center_label(fb, 248, 170, &f16, BLACK, "T1 East");
    pill(fb, 200, 188, 96, 15, YELLOW, true, BLACK);
    center_label(fb, 248, 201, &f14, BLACK, "1-12 / 22-36");

    // Terminal 2 Main Building (East — Check-in & Security)
    draw_chamfer_building(fb, 328, 150, 60, 60, 5);
    center_label(fb, 358, 168, &f18, BLACK, "T2");
    center_label(fb, 358, 202, &f14, BLACK, "Security");

    // Bold Red APM underground rail (T2 -> T1 East -> T1 West -> Midfield)
    const int rail_y = 179;
    rect(fb, 44, rail_y - 2, 314, 5, RED);
    const int arrows[] = {316, 196, 98};
    for (unsigned i = 0; i < sizeof(arrows) / sizeof(arrows[0]); ++i) {
        int ax = arrows[i];
        fill_triangle(fb, ax, rail_y, ax + 7, rail_y - 5, ax + 7, rail_y + 5, RED);
    }
    const int stops[] = {44, 157, 244, 358};
    for (unsigned i = 0; i < sizeof(stops) / sizeof(stops[0]); ++i)
        draw_station_node(fb, stops[i], rail_y, BLACK, RED);

    // 4. South Runway (07R / 25L)
    label(fb, 10, 239, 48, &f14, BLACK, "07R");
    label(fb, 390 - width(&f14, "25L"), 239, 392, &f14, BLACK, "25L");
    draw_runway(fb, 10, 242, 380);

    // Crisp 4-item map legend bar
    rect(fb, 10, 261, 20, 5, RED);
    fill_circle(fb, 20, 263, 4, BLACK);
    fill_circle(fb, 20, 263, 2, WHITE);
    label(fb, 35, 268, 106, &f14, BLACK, "APM (2-4m)");

    pill(fb, 114, 258, 15, 11, YELLOW, true, BLACK);
    label(fb, 134, 268, 198, &f14, BLACK, "L6 Gates");

    pill(fb, 206, 258, 15, 11, BLACK, false, BLACK);
    rect(fb, 209, 262, 9, 3, YELLOW);
    label(fb, 226, 268, 282, &f14, BLACK, "L4 Bus");

    pill(fb, 288, 258, 15, 11, RED, false, RED);
    label(fb, 308, 268, 392, &f14, BLACK, "T2 Upcoming");
}

static void transport_map(uint8_t *fb) {
    label(fb, 10, 61, 130, &f16, BLACK, "Public transport");
    label(fb, 118, 61, 290, &f14, BLACK, "from HKIA T1");
    pill(fb, 310, 47, 78, 16, YELLOW, true, BLACK);
    center_label(fb, 349, 61, &f14, BLACK, "HKG -> CITY");
    rect(fb, 10, 66, 380, 2, BLACK);

    // Zone 1 — Airport Express (MTR AEL) full 4-station schematic route map
    draw_shadow_card(fb, 10, 71, 378, 64);
    draw_icon_train(fb, 18, 78);
    label(fb, 42, 89, 150, &f16, BLACK, "Airport Express");
    label(fb, 224, 89, 300, &f14, BLACK, "05:54-00:48");
    pill(fb, 304, 76, 76, 16, RED, false, RED);
    center_label(fb, 342, 89, &f14, WHITE, "EVERY 10m");

    const int track_y = 106;
    rect(fb, 44, track_y - 2, 300, 5, BLACK);
    rect(fb, 44, track_y - 1, 300, 3, YELLOW);
    const int chevrons[] = {98, 198, 298};
    for (unsigned i = 0; i < sizeof(chevrons) / sizeof(chevrons[0]); ++i)
        fill_triangle(fb, chevrons[i], track_y, chevrons[i] - 7, track_y - 4, chevrons[i] - 7, track_y + 4, BLACK);
    draw_station_node(fb, 44, track_y, BLACK, YELLOW);
    draw_station_node(fb, 144, track_y, BLACK, BLACK);
    draw_station_node(fb, 244, track_y, BLACK, BLACK);
    draw_station_node(fb, 344, track_y, RED, RED);

    center_label(fb, 44, 127, &f14, BLACK, "Airport");
    {
        int w1 = width(&f14, "Tsing Yi ");
        int w2 = width(&f14, "14m");
        int sx = 144 - (w1 + w2) / 2;
        label(fb, sx, 127, 204, &f14, BLACK, "Tsing Yi ");
        label(fb, sx + w1, 127, 204, &f14, RED, "14m");
    }
    {
        int w1 = width(&f14, "Kowloon ");
        int w2 = width(&f14, "21m");
        int sx = 244 - (w1 + w2) / 2;
        label(fb, sx, 127, 304, &f14, BLACK, "Kowloon ");
        label(fb, sx + w1, 127, 304, &f14, RED, "21m");
    }
    {
        int w1 = width(&f14, "Central ");
        int w2 = width(&f14, "24m");
        int sx = 344 - (w1 + w2) / 2;
        label(fb, sx, 127, 386, &f14, BLACK, "Central ");
        label(fb, sx + w1, 127, 386, &f14, RED, "24m");
    }

    // Zone 2 — Public Buses (Ground Transport Centre, Level 3)
    draw_shadow_card(fb, 10, 142, 238, 129);
    rect(fb, 10, 142, 238, 19, BLACK);
    draw_icon_bus(fb, 18, 146);
    label(fb, 41, 157, 180, &f14, YELLOW, "Public Buses");
    label(fb, 242 - width(&f14, "GTC  L3"), 157, 244, &f14, WHITE, "GTC  L3");

    // 4 public bus categories: A-routes, S1/S64 MTR feeder, N/NA night, B4 HZMB
    const struct {
        const char *code;
        const char *dest;
        const char *info;
        enum ink fill;
        enum ink text_ink;
        bool bordered;
        enum ink info_ink;
    } buses[4] = {
        {"A11-A47",  "HK, Kln & NT",    "45-60m", YELLOW, BLACK,  true,  BLACK},
        {"S1 / S64", "Tung Chung MTR",  "12m",    WHITE,  BLACK,  true,  BLACK},
        {"N / NA",   "Overnight city",  "00-05h", BLACK,  YELLOW, false, RED},
        {"B4",       "HZMB Port",       "24h",    YELLOW, BLACK,  true,  RED},
    };
    for (int i = 0; i < 4; ++i) {
        int ry = 166 + i * 27;
        if (i > 0) dotted_h(fb, 16, ry - 4, 226, BLACK);
        pill(fb, 16, ry, 58, 16, buses[i].fill, buses[i].bordered, BLACK);
        center_label(fb, 45, ry + 13, &f14, buses[i].text_ink, buses[i].code);
        int iw = width(&f14, buses[i].info);
        label(fb, 80, ry + 13, 238 - iw, &f14, BLACK, buses[i].dest);
        label(fb, 242 - iw, ry + 13, 244, &f14, buses[i].info_ink, buses[i].info);
    }

    // Zone 3 Top — Hong Kong Taxis (24h, color-coded regional queues)
    draw_shadow_card(fb, 256, 142, 132, 77);
    rect(fb, 256, 142, 132, 19, BLACK);
    draw_icon_taxi(fb, 263, 146);
    label(fb, 286, 157, 354, &f14, YELLOW, "Taxis");
    label(fb, 382 - width(&f14, "24h"), 157, 384, &f14, WHITE, "24h");

    const struct {
        const char *name;
        const char *area;
        enum ink fill;
        enum ink text_ink;
        bool bordered;
    } taxis[3] = {
        {"Urban",  "HK & Kln",   RED,    WHITE, false},
        {"NT",     "New Terr.",  WHITE,  BLACK, true},
        {"Lantau", "Lantau Is.", YELLOW, BLACK, true},
    };
    for (int i = 0; i < 3; ++i) {
        int ty = 165 + i * 17;
        pill(fb, 262, ty, 48, 15, taxis[i].fill, taxis[i].bordered, BLACK);
        center_label(fb, 286, ty + 13, &f14, taxis[i].text_ink, taxis[i].name);
        label(fb, 316, ty + 13, 384, &f14, BLACK, taxis[i].area);
    }

    // Zone 3 Bottom — SkyPier Cross-Boundary Ferry (E2)
    draw_shadow_card(fb, 256, 226, 132, 45);
    draw_icon_ferry(fb, 263, 231);
    label(fb, 290, 243, 352, &f14, BLACK, "SkyPier");
    pill(fb, 354, 230, 28, 15, WHITE, true, RED);
    center_label(fb, 368, 243, &f14, RED, "E2");
    center_label(fb, 322, 263, &f14, BLACK, "Macau / GBA ferry");
}

void screen_map(uint8_t *fb, enum airport_map map) {
    page_header(fb, PAGE_MAPS);
    bool gates = map == MAP_GATES;
    if (gates) gate_map(fb);
    else transport_map(fb);
    footer(fb, gates ? "Map 1 of 2  |  Boarding gates" : "Map 2 of 2  |  Public transport",
           gates ? "OK  Transport >" : "OK  Gates >", -1, 0, false);
}

/* --- Page 4: Chek Lap Kok (VHHH) Aviation Weather Instrument --- */

static bool old_observation(time_t at, time_t now) {
    return now - at > 25 * 60 || at > now + 5 * 60;
}

static void observation_stamp(uint8_t *fb, int x, int y, int w, const struct observation *r, bool failed, time_t now) {
    if (!r->at) {
        label(fb, x, y, x + w, &f14, BLACK, "No observation");
        return;
    }
    char stamp[24], text[48];
    local_format(stamp, sizeof(stamp), "%d %b %H:%M", r->at);
    bool stale = old_observation(r->at, now);
    snprintf(text, sizeof(text), "%s%s", failed ? "Cached " : (stale ? "Stale " : ""), stamp);
    label(fb, x, y, x + w, &f14, (failed || stale) ? RED : BLACK, text);
}

static void weather_value(uint8_t *fb, int x, int y, int max_w, const char *value, const char *unit, bool degrees) {
    int reserve = width(&f18, unit) + (degrees ? 13 : 6);
    const struct font *font = width(&f38, value) + reserve <= max_w ? &f38 : &f22;
    if (width(font, value) + reserve > max_w) font = &f16;
    label(fb, x, y, x + max_w - reserve, font, BLACK, value);
    int pos = x + width(font, value) + 4;
    if (degrees) {
        int dy = (font == &f38) ? 24 : 18;
        rect(fb, pos, y - dy, 5, 5, BLACK);
        rect(fb, pos + 1, y - dy + 1, 3, 3, WHITE);
        pos += 6;
    }
    label(fb, pos, y, x + max_w + 2, &f18, BLACK, unit);
}

struct compass_dir { const char *name; const char *abbr; int8_t dx, dy; };
// Unit vectors * 100 pointing FROM center toward the named compass direction (screen Y down).
static const struct compass_dir compass_dirs[] = {
    {"North",           "N",     0, -100},
    {"North-northeast", "NNE",  38,  -92},
    {"Northeast",       "NE",   71,  -71},
    {"East-northeast",  "ENE",  92,  -38},
    {"East",            "E",   100,    0},
    {"East-southeast",  "ESE",  92,   38},
    {"Southeast",       "SE",   71,   71},
    {"South-southeast", "SSE",  38,   92},
    {"South",           "S",     0,  100},
    {"South-southwest", "SSW", -38,   92},
    {"Southwest",       "SW",  -71,   71},
    {"West-southwest",  "WSW", -92,   38},
    {"West",            "W",  -100,    0},
    {"West-northwest",  "WNW", -92,  -38},
    {"Northwest",       "NW",  -71,  -71},
    {"North-northwest", "NNW", -38,  -92},
};

static const struct compass_dir *lookup_wind_dir(const char *s) {
    if (!s || !*s) return NULL;
    for (unsigned i = 0; i < sizeof(compass_dirs) / sizeof(compass_dirs[0]); ++i)
        if (!strcasecmp(s, compass_dirs[i].name) || !strcasecmp(s, compass_dirs[i].abbr))
            return &compass_dirs[i];
    return NULL;
}

static void draw_wind_compass(uint8_t *fb, int cx, int cy, const char *dir_str) {
    const int r = 36;
    draw_circle(fb, cx, cy, r, BLACK);
    draw_circle(fb, cx, cy, r - 1, BLACK);

    // 12 degree ticks every 30 deg (sin/cos * 100)
    static const int8_t tx[12] = {  0,  50,  87, 100,  87,  50,   0, -50, -87,-100, -87, -50 };
    static const int8_t ty[12] = {-100, -87, -50,   0,  50,  87, 100,  87,  50,   0, -50, -87 };
    for (int i = 0; i < 12; ++i) {
        int inner = (i % 3 == 0) ? r - 6 : r - 3;
        draw_line(fb, cx + tx[i] * inner / 100, cy + ty[i] * inner / 100,
                  cx + tx[i] * r / 100, cy + ty[i] * r / 100, 1, BLACK);
    }

    // HKIA Runway 07/25 axis (~073 deg / 253 deg -> dx=96, dy=-29)
    int rx = 24 * 96 / 100, ry = 24 * (-29) / 100;
    draw_line(fb, cx - rx, cy - ry, cx + rx, cy + ry, 5, YELLOW);
    draw_line(fb, cx - rx, cy - ry, cx + rx, cy + ry, 1, BLACK);

    // Cardinal markers
    center_label(fb, cx, cy - r - 4, &f14, RED, "N");
    center_label(fb, cx, cy + r + 14, &f14, BLACK, "S");
    center_label(fb, cx - r - 9, cy + 5, &f14, BLACK, "W");
    center_label(fb, cx + r + 9, cy + 5, &f14, BLACK, "E");

    const struct compass_dir *d = lookup_wind_dir(dir_str);
    if (d) {
        // Meteorological arrow: originates on windward rim, points leeward across center.
        int sx = cx + d->dx * 30 / 100;
        int sy = cy + d->dy * 30 / 100;
        int ex = cx - d->dx * 18 / 100;
        int ey = cy - d->dy * 18 / 100;
        draw_line(fb, sx, sy, ex, ey, 3, RED);
        // Perpendicular vector (-dy, dx) for arrowhead wings
        int bx = ex + d->dx * 9 / 100;
        int by = ey + d->dy * 9 / 100;
        int px = -d->dy * 6 / 100;
        int py = d->dx * 6 / 100;
        fill_triangle(fb, ex, ey, bx + px, by + py, bx - px, by - py, RED);
    } else if (dir_str && *dir_str) {
        const char *tag = !strncasecmp(dir_str, "calm", 4) ? "CALM" : "VAR";
        pill(fb, cx - 22, cy - 8, 44, 16, WHITE, true, BLACK);
        center_label(fb, cx, cy + 4, &f14, BLACK, tag);
    }
}

void screen_weather(uint8_t *fb, const struct airport_weather *weather, const char *error, time_t now) {
    page_header(fb, PAGE_WEATHER);
    label(fb, 10, 65, 160, &f20, BLACK, "Chek Lap Kok");
    pill(fb, 134, 51, 44, 16, YELLOW, true, BLACK);
    center_label(fb, 156, 63, &f14, BLACK, "VHHH");
    const char *source = "Hong Kong Observatory";
    label(fb, 390 - width(&f14, source), 64, 392, &f14, BLACK, source);
    rect(fb, 10, 70, 380, 2, BLACK);

    const struct observation *temp = &weather->readings[AIR_TEMPERATURE];
    const struct observation *humidity = &weather->readings[HUMIDITY];
    const struct observation *wind = &weather->readings[WIND];
    bool shared = temp->at && !old_observation(temp->at, now);
    for (int i = 0; i < WEATHER_SERIES_COUNT; ++i)
        if (weather->failed[i] || weather->readings[i].at != temp->at) shared = false;

    // LEFT TOP: Temperature Card
    box_outline(fb, 10, 78, 188, 92, 2, BLACK);
    label(fb, 18, 95, 190, &f14, BLACK, "Air temperature");
    weather_value(fb, 18, 136, 170, temp->at ? temp->value : "--", "C", true);
    if (shared && temp->at) {
        float tv = strtof(temp->value, NULL);
        int fill = (int)(tv * 166.0f / 40.0f);
        if (fill < 0) fill = 0;
        if (fill > 166) fill = 166;
        box_outline(fb, 18, 148, 168, 10, 1, BLACK);
        rect(fb, 134, 149, 25, 8, YELLOW);
        rect(fb, 159, 149, 26, 8, RED);
        if (fill > 0) rect(fb, 19, 149, fill, 8, tv >= 33.0f ? RED : BLACK);
        rect(fb, 18 + fill, 145, 3, 16, RED);
    } else {
        observation_stamp(fb, 18, 161, 172, temp, weather->failed[AIR_TEMPERATURE], now);
    }

    // LEFT BOTTOM: Humidity Card
    box_outline(fb, 10, 178, 188, 92, 2, BLACK);
    label(fb, 18, 195, 190, &f14, BLACK, "Relative humidity");
    weather_value(fb, 18, 236, 170, humidity->at ? humidity->value : "--", "%", false);
    if (shared && humidity->at) {
        int hv = (int)(strtof(humidity->value, NULL) + 5.0f) / 10;
        if (hv < 0) hv = 0;
        if (hv > 10) hv = 10;
        for (int i = 0; i < 10; ++i) {
            int bx = 18 + i * 17;
            enum ink col = i < hv - 1 ? BLACK : (i == hv - 1 && hv > 0 ? YELLOW : WHITE);
            rect(fb, bx, 248, 14, 11, col);
            box_outline(fb, bx, 248, 14, 11, 1, BLACK);
        }
    } else {
        observation_stamp(fb, 18, 261, 172, humidity, weather->failed[HUMIDITY], now);
    }

    // RIGHT: Aviation Wind Compass + Speed & Gust Gauge
    box_outline(fb, 206, 78, 184, 192, 2, BLACK);
    rect(fb, 206, 78, 184, 18, BLACK);
    center_label(fb, 298, 92, &f14, YELLOW, "10-min wind  RWY 07/25");
    draw_wind_compass(fb, 298, 147, wind->direction);

    const struct compass_dir *wd = lookup_wind_dir(wind->direction);
    char spd[28];
    if (wind->at) {
        if (wd) snprintf(spd, sizeof(spd), "%s %s km/h", wd->abbr, wind->value);
        else snprintf(spd, sizeof(spd), "%s km/h", wind->value);
    } else {
        snprintf(spd, sizeof(spd), "-- km/h");
    }
    label(fb, 214, 224, 316, &f16, BLACK, spd);

    if (wind->gust[0]) {
        float gv = strtof(wind->gust, NULL);
        bool high_gust = gv >= 40.0f;
        char gtxt[18];
        snprintf(gtxt, sizeof(gtxt), "GUST %s", wind->gust);
        pill(fb, 316, 210, 68, 17, high_gust ? RED : YELLOW, !high_gust, BLACK);
        center_label(fb, 350, 223, &f14, high_gust ? WHITE : BLACK, gtxt);
    }

    if (shared && wind->at) {
        float sv = strtof(wind->value, NULL);
        float gv = wind->gust[0] ? strtof(wind->gust, NULL) : sv;
        int sw = (int)(sv * 164.0f / 60.0f);
        int gw = (int)(gv * 164.0f / 60.0f);
        if (sw < 0) sw = 0;
        if (sw > 164) sw = 164;
        if (gw < sw) gw = sw;
        if (gw > 164) gw = 164;
        box_outline(fb, 214, 234, 168, 11, 1, BLACK);
        if (sw > 0) rect(fb, 215, 235, sw, 9, BLACK);
        if (gw > sw) rect(fb, 215 + sw, 235, gw - sw, 9, RED);
        label(fb, 214, 260, 240, &f14, BLACK, "0");
        center_label(fb, 298, 260, &f14, BLACK, "30");
        label(fb, 382 - width(&f14, "60 km/h"), 260, 384, &f14, BLACK, "60 km/h");
    } else {
        observation_stamp(fb, 214, 258, 170, wind, weather->failed[WIND], now);
    }

    char observed[56] = "HKO station observations";
    if (shared) local_format(observed, sizeof(observed), "Observed  %d %b %H:%M HKT", temp->at);
    footer(fb, error ? error : observed, shared ? "Hold OK  Refresh" : "Hong Kong time", -1, 0, error != NULL);
}

/* --- First-Time Install Index / Welcome Poster --- */

void screen_welcome(uint8_t *fb) {
    memset(fb, 0x55, FRAME_BYTES);

    // Minimalist double-line gallery poster frame
    box_outline(fb, 7, 7, 386, 286, 1, BLACK);
    box_outline(fb, 10, 10, 380, 280, 1, BLACK);

    // Top aviation wings crest + [HKG] badge
    pill(fb, 178, 22, 44, 19, YELLOW, true, BLACK);
    center_label(fb, 200, 36, &f16, BLACK, "HKG");
    // Stepped symmetric wings left & right of [HKG]
    rect(fb, 144, 26, 29, 2, BLACK);
    rect(fb, 151, 31, 22, 2, BLACK);
    rect(fb, 159, 36, 14, 2, BLACK);
    rect(fb, 227, 26, 29, 2, BLACK);
    rect(fb, 227, 31, 22, 2, BLACK);
    rect(fb, 227, 36, 14, 2, BLACK);

    // Hero title & concise product subtitle
    center_label(fb, 200, 71, &f27, BLACK, "HKIA Flight Info");
    center_label(fb, 200, 91, &f14, BLACK, "ZECTRIX NOTE4C  |  Live Flights, Maps & Weather");

    // Chek Lap Kok / Lantau Island architectural silhouette (x=30..370, horizon y=210)
    const int base_y = 210;

    // 1. Lantau mountain ridgeline in the background
    draw_line(fb, 32, 205, 86, 154, 1, BLACK);
    draw_line(fb, 86, 154, 150, 140, 1, BLACK);
    draw_line(fb, 150, 140, 208, 153, 1, BLACK);
    draw_line(fb, 208, 153, 282, 134, 1, BLACK);
    draw_line(fb, 282, 134, 334, 158, 1, BLACK);
    draw_line(fb, 334, 158, 368, 205, 1, BLACK);

    // 2. Commercial jet climbing off Runway 07/25 with dotted ascent path
    for (int i = 0; i < 6; ++i)
        rect(fb, 54 + i * 7, 144 - i * 3, 3, 1, BLACK);
    // Climbing jet silhouette (nose up-right at ~22 deg)
    draw_line(fb, 94, 126, 120, 114, 3, BLACK);          // fuselage
    draw_line(fb, 107, 120, 98, 108, 2, BLACK);          // upper swept wing
    draw_line(fb, 110, 120, 113, 133, 2, BLACK);         // lower swept wing
    fill_triangle(fb, 95, 124, 91, 116, 100, 122, RED);  // red tailfin accent

    // 3. Left — HKIA Sky Bridge span over apron
    rect(fb, 56, 184, 7, 26, BLACK);
    rect(fb, 102, 184, 7, 26, BLACK);
    rect(fb, 48, 176, 68, 10, BLACK);
    rect(fb, 52, 179, 60, 4, YELLOW);
    for (int x = 60; x < 110; x += 8) rect(fb, x, 179, 1, 4, BLACK);

    // 4. Center — Iconic HKIA Terminal 1 vaulted wave-roof concourse
    rect(fb, 126, 178, 116, 32, BLACK);
    // 3 sweeping roof arches along top of Terminal 1
    for (int a = 0; a < 3; ++a) {
        int ax = 126 + a * 39;
        static const int arch_h[19] = {0,2,4,5,7,8,9,10,10,11,10,10,9,8,7,5,4,2,0};
        for (int dx = 0; dx < 38; ++dx) {
            int idx = dx / 2;
            int h = arch_h[idx < 19 ? idx : 18];
            if (h > 0) rect(fb, ax + dx, 178 - h, 1, h, BLACK);
        }
    }
    // Illuminated yellow concourse glass facade with evenly spaced mullions
    rect(fb, 134, 187, 98, 11, YELLOW);
    for (int x = 142; x < 232; x += 10) rect(fb, x, 187, 2, 11, BLACK);
    rect(fb, 134, 192, 98, 1, BLACK);
    // Subtle white vertical lobby columns below facade
    for (int x = 138; x < 232; x += 13) rect(fb, x, 202, 2, 6, WHITE);

    // 5. Right-Center — Iconic HKIA Air Traffic Control (ATC) Tower
    // Tall tapered black shaft with subtle vertical beacon-slit windows
    static const struct pt shaft[4] = {
        {266, 146}, {282, 146}, {285, 210}, {263, 210},
    };
    fill_poly(fb, shaft, 4, BLACK);
    for (int y = 152; y < 204; y += 5) {
        rect(fb, 271, y, 2, 2, WHITE);
        rect(fb, 276, y, 2, 2, WHITE);
    }
    // Flared panoramic ATC control cab
    static const struct pt cab[4] = {
        {254, 126}, {294, 126}, {286, 146}, {262, 146},
    };
    fill_poly(fb, cab, 4, BLACK);
    // Yellow backlit control-room windows + dark mullions
    static const struct pt glass[4] = {
        {258, 130}, {290, 130}, {286, 139}, {262, 139},
    };
    fill_poly(fb, glass, 4, YELLOW);
    for (int x = 266; x <= 282; x += 8) rect(fb, x, 130, 2, 9, BLACK);
    // Roof equipment deck, radar dome & red obstruction beacon
    rect(fb, 261, 122, 26, 4, BLACK);
    fill_circle(fb, 274, 121, 5, BLACK);
    rect(fb, 274, 110, 1, 10, BLACK);
    rect(fb, 266, 115, 1, 8, BLACK);
    fill_circle(fb, 274, 108, 2, RED);

    // 6. Right — Terminal 2 Concourse Pavilion
    rect(fb, 306, 186, 46, 24, BLACK);
    static const struct pt t2_roof[4] = {
        {302, 186}, {329, 176}, {356, 186}, {302, 186},
    };
    fill_poly(fb, t2_roof, 3, BLACK);
    rect(fb, 312, 192, 34, 6, YELLOW);
    for (int x = 319; x < 342; x += 9) rect(fb, x, 192, 2, 6, BLACK);

    // 7. Horizon shoreline & dashed Chek Lap Kok water ripples
    rect(fb, 30, base_y, 340, 1, BLACK);
    for (int x = 36; x < 362; x += 14) rect(fb, x, base_y + 4, 7, 1, BLACK);
    for (int x = 50; x < 350; x += 18) rect(fb, x, base_y + 8, 9, 1, BLACK);

    // Centered bold dark CTA pill (matching poster layout)
    pill(fb, 66, 230, 268, 24, BLACK, false, BLACK);
    center_label(fb, 200, 247, &f16, YELLOW, "Press any button to start setup");

    // Clean uppercase aviation footer
    center_label(fb, 200, 274, &f14, BLACK, "HONG KONG INTERNATIONAL AIRPORT  |  V3.0.0");
}

/* --- Wi-Fi Setup Screens --- */

void screen_setup(uint8_t *fb, const char *ssid, const char *password) {
    setup_header(fb, "Wi-Fi setup  -  Connect your phone");
    char payload[80];
    snprintf(payload, sizeof(payload), "WIFI:T:WPA;S:%s;P:%s;;", ssid, password);
    enum { max_version = 4, scale = 4 };
    uint8_t scratch[qrcodegen_BUFFER_LEN_FOR_VERSION(max_version)];
    uint8_t qr[qrcodegen_BUFFER_LEN_FOR_VERSION(max_version)];
    bool encoded = qrcodegen_encodeText(payload, scratch, qr, qrcodegen_Ecc_MEDIUM,
                                        1, max_version, qrcodegen_Mask_AUTO, true);

    // Framed QR area with scan-target corner brackets
    int qx = 12, qy = 58, qs = 164;
    // Corner brackets
    rect(fb, qx, qy, 18, 4, BLACK);               rect(fb, qx, qy, 4, 18, BLACK);
    rect(fb, qx + qs - 18, qy, 18, 4, BLACK);     rect(fb, qx + qs - 4, qy, 4, 18, BLACK);
    rect(fb, qx, qy + qs - 4, 18, 4, BLACK);      rect(fb, qx, qy + qs - 18, 4, 18, BLACK);
    rect(fb, qx + qs - 18, qy + qs - 4, 18, 4, BLACK); rect(fb, qx + qs - 4, qy + qs - 18, 4, 18, BLACK);

    if (encoded) {
        int size = qrcodegen_getSize(qr);
        int offset = (qs - size * scale) / 2;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x)
                if (qrcodegen_getModule(qr, x, y))
                    rect(fb, qx + offset + x * scale, qy + offset + y * scale, scale, scale, BLACK);
    }
    center_label(fb, qx + qs / 2, 240, &f14, BLACK, "Scan with phone camera");

    // Step 1: Credentials
    pill(fb, 186, 58, 20, 20, YELLOW, true, BLACK);
    center_label(fb, 196, 73, &f14, BLACK, "1");
    label(fb, 212, 73, 392, &f16, BLACK, "Join setup Wi-Fi");
    box_outline(fb, 186, 82, 204, 46, 2, BLACK);
    fit_label(fb, 194, 100, 384, &f18, BLACK, ssid);
    fit_label(fb, 194, 120, 384, &f16, RED, password);

    // Step 2: Captive portal
    pill(fb, 186, 140, 20, 20, YELLOW, true, BLACK);
    center_label(fb, 196, 155, &f14, BLACK, "2");
    label(fb, 212, 155, 392, &f16, BLACK, "Portal opens automatically");
    label(fb, 212, 173, 392, &f14, BLACK, "Or open http://192.168.4.1");

    // Step 3: Save
    pill(fb, 186, 192, 20, 20, YELLOW, true, BLACK);
    center_label(fb, 196, 207, &f14, BLACK, "3");
    label(fb, 212, 207, 392, &f16, BLACK, "Pick 2.4 GHz Wi-Fi & save");
    label(fb, 212, 225, 392, &f14, BLACK, "Board restarts automatically");

    footer(fb, "Up / Down  Browse nearby networks", "CAPTIVE PORTAL", -1, 0, false);
}

void screen_networks(uint8_t *fb, const struct nearby *list, int first, bool failed) {
    setup_header(fb, "Wi-Fi setup  /  Nearby 2.4 GHz networks");
    char text[72];
    if (failed) {
        snprintf(text, sizeof(text), "%s",
                 list->count ? "Scan failed. Showing previous results." : "Scan failed. Press OK to retry.");
    } else if (list->count) {
        snprintf(text, sizeof(text), "Choose on phone  |  %d-%d of %d strongest first", first + 1,
                 first + NETWORK_ROWS < list->count ? first + NETWORK_ROWS : list->count, list->count);
    } else {
        snprintf(text, sizeof(text), "No networks found. Press OK to retry.");
    }
    label(fb, 10, 64, 394, &f14, failed ? RED : BLACK, text);
    rect(fb, 10, 69, 380, 2, BLACK);

    for (int i = 0; i < NETWORK_ROWS && first + i < list->count; ++i) {
        const struct access_point *ap = &list->items[first + i];
        int y = 74 + i * 39;
        if (i > 0) dotted_h(fb, 10, y, 380, BLACK);

        // ASCII-safe display name (phone displays full UTF-8)
        char name[33];
        int n = 0;
        for (const uint8_t *p = ap->ssid; *p; ++p) {
            if ((*p & 0xc0) == 0x80) continue;
            name[n++] = *p >= 32 && *p <= 126 ? (char)*p : '?';
        }
        name[n] = 0;

        bool is_open = !strcmp(ap->security, "open");
        bool is_pers = !strcmp(ap->security, "personal");
        const char *sec = is_pers ? "WPA" : (is_open ? "Open" : "Unsupp");
        enum ink sec_bg = is_pers ? WHITE : (is_open ? YELLOW : RED);
        enum ink sec_fg = (!is_pers && !is_open) ? WHITE : BLACK;

        // 3-bar signal strength icon on the far right (x=370..388)
        int bars = ap->rssi >= -60 ? 3 : (ap->rssi >= -75 ? 2 : 1);
        for (int b = 0; b < 3; ++b) {
            int bh = 5 + b * 4;
            int bx = 370 + b * 6;
            int by = y + 25 - bh;
            if (b < bars) rect(fb, bx, by, 4, bh, BLACK);
            else box_outline(fb, bx, by, 4, bh, 1, BLACK);
        }

        snprintf(text, sizeof(text), "%d dBm", ap->rssi);
        int rssi_x = 364 - width(&f14, text);
        label(fb, rssi_x, y + 24, 366, &f14, BLACK, text);

        int sec_w = 48;
        int sec_x = rssi_x - sec_w - 6;
        pill(fb, sec_x, y + 10, sec_w, 17, sec_bg, sec_bg != RED, BLACK);
        center_label(fb, sec_x + sec_w / 2, y + 23, &f14, sec_fg, sec);

        fit_label(fb, 10, y + 25, sec_x - 8, &f20, BLACK, n ? name : "?");
    }
    footer(fb, "Up / Down  Browse or return to QR", "OK  Scan", -1, 0, false);
}

/* --- On-Device Interactive Settings Menu (Hold OK >= 10 s from any page) --- */

static void draw_icon_wifi_arcs(uint8_t *fb, int cx, int by, enum ink ink) {
    // 3 concentric Wi-Fi wave arcs centered at (cx, by), ~15x11 px
    fill_circle(fb, cx, by, 1, ink);
    for (int dx = -3; dx <= 3; ++dx)
        pixel(fb, cx + dx, by - 4 + (dx * dx) / 6, ink);
    for (int dx = -5; dx <= 5; ++dx)
        pixel(fb, cx + dx, by - 7 + (dx * dx) / 10, ink);
    for (int dx = -7; dx <= 7; ++dx)
        pixel(fb, cx + dx, by - 10 + (dx * dx) / 14, ink);
}

static void draw_icon_cycle(uint8_t *fb, int cx, int cy, enum ink ink) {
    // Circular auto-cycle arrows (14x14)
    draw_circle(fb, cx, cy, 6, ink);
    rect(fb, cx - 7, cy - 1, 3, 2, ink == BLACK ? WHITE : BLACK);
    rect(fb, cx + 5, cy, 3, 2, ink == BLACK ? WHITE : BLACK);
    // Top-right arrowhead
    fill_triangle(fb, cx + 6, cy - 1, cx + 2, cy - 4, cx + 6, cy - 5, ink);
    // Bottom-left arrowhead
    fill_triangle(fb, cx - 6, cy + 1, cx - 2, cy + 4, cx - 6, cy + 5, ink);
}

static void draw_icon_clock(uint8_t *fb, int cx, int cy, enum ink ink) {
    draw_circle(fb, cx, cy, 6, ink);
    rect(fb, cx, cy - 4, 1, 5, ink);
    rect(fb, cx, cy, 4, 1, ink);
}

static void draw_icon_pause(uint8_t *fb, int cx, int cy, enum ink ink) {
    draw_circle(fb, cx, cy, 6, ink);
    rect(fb, cx - 3, cy - 3, 2, 7, ink);
    rect(fb, cx + 1, cy - 3, 2, 7, ink);
}

static void draw_icon_sync(uint8_t *fb, int cx, int cy, enum ink ink) {
    // Cloud silhouette with downward sync arrow
    draw_circle(fb, cx - 3, cy - 1, 3, ink);
    draw_circle(fb, cx + 2, cy - 2, 4, ink);
    rect(fb, cx - 5, cy + 2, 11, 1, ink);
    rect(fb, cx - 4, cy - 1, 9, 3, ink == BLACK ? WHITE : BLACK);
    rect(fb, cx, cy - 1, 1, 6, ink);
    draw_line(fb, cx - 2, cy + 3, cx, cy + 5, 1, ink);
    draw_line(fb, cx + 2, cy + 3, cx, cy + 5, 1, ink);
}

static void draw_icon_qr(uint8_t *fb, int cx, int cy, enum ink ink) {
    // 3 miniature QR finder squares + data dots (13x13)
    int x = cx - 6, y = cy - 6;
    box_outline(fb, x, y, 5, 5, 1, ink);       pixel(fb, x + 2, y + 2, ink);
    box_outline(fb, x + 8, y, 5, 5, 1, ink);   pixel(fb, x + 10, y + 2, ink);
    box_outline(fb, x, y + 8, 5, 5, 1, ink);   pixel(fb, x + 2, y + 10, ink);
    rect(fb, x + 7, y + 7, 2, 2, ink);
    rect(fb, x + 11, y + 7, 2, 2, ink);
    rect(fb, x + 9, y + 9, 2, 2, ink);
    rect(fb, x + 7, y + 11, 2, 2, ink);
    rect(fb, x + 11, y + 11, 2, 2, ink);
}

static void draw_toggle_switch(uint8_t *fb, int x, int y, bool on, bool selected) {
    // Rounded pill toggle switch (36 x 18 px) + ON/OFF text left of switch
    const char *st = on ? "ON" : "OFF";
    enum ink lbl_ink = selected ? (on ? YELLOW : WHITE) : BLACK;
    label(fb, x - 6 - width(&f14, st), y + 14, x - 4, &f14, lbl_ink, st);

    int w = 36, h = 18;
    if (on) {
        enum ink track = selected ? YELLOW : BLACK;
        enum ink knob = selected ? BLACK : WHITE;
        pill(fb, x, y, w, h, track, false, track);
        fill_circle(fb, x + w - 9, y + h / 2, 6, knob);
    } else {
        enum ink track = selected ? BLACK : WHITE;
        enum ink border = selected ? YELLOW : BLACK;
        pill(fb, x, y, w, h, track, true, border);
        fill_circle(fb, x + 9, y + h / 2, 5, border);
    }
}

static int draw_keycap(uint8_t *fb, int x, int y, const char *key, const char *desc, bool dark) {
    int kw = width(&f14, key) + 10;
    pill(fb, x, y, kw, 17, dark ? BLACK : YELLOW, !dark, BLACK);
    center_label(fb, x + kw / 2, y + 13, &f14, dark ? YELLOW : BLACK, key);
    int pen = label(fb, x + kw + 5, y + 13, SCREEN_W - 8, &f14, BLACK, desc);
    return pen;
}

void screen_settings(uint8_t *fb, const struct app_settings *cfg, int selected,
                     const char *ssid, const char *ip, bool wifi_connected, time_t now) {
    memset(fb, 0x55, FRAME_BYTES);

    // Unified dark masthead: [HKG] Settings - HKIA Flight Info  [WiFi] HH:MM [Batt]
    rect(fb, 0, 0, SCREEN_W, 25, BLACK);
    pill(fb, 6, 4, 36, 17, YELLOW, false, YELLOW);
    center_label(fb, 24, 17, &f14, BLACK, "HKG");
    label(fb, 48, 18, 250, &f16, WHITE, "Settings - HKIA Flight Info");

    draw_icon_wifi_arcs(fb, 260, 17, wifi_connected ? YELLOW : WHITE);
    if (!wifi_connected) draw_line(fb, 255, 7, 265, 17, 1, RED);
    if (now > 1700000000) {
        char hhmm[8];
        local_format(hhmm, sizeof(hhmm), "%H:%M", now);
        label(fb, 275, 18, 318, &f16, WHITE, hhmm);
    }

    // 5 interactive settings rows + 1 bottom Wi-Fi status info banner
    char val_interval[12], val_resume[12];
    snprintf(val_interval, sizeof(val_interval), "%d min", cfg->auto_interval_min);
    snprintf(val_resume, sizeof(val_resume), "%d min", cfg->auto_resume_min);

    const char *labels[SET_ROW_COUNT] = {
        [SET_AUTO_ENABLED]  = "Auto-Switch Live Pages",
        [SET_AUTO_INTERVAL] = "Auto-Switch Interval",
        [SET_AUTO_RESUME]   = "Manual Pause Auto-Resume",
        [SET_SYNC_NOW]      = "Sync HKIA & HKO Data Now",
        [SET_WIFI_SETUP]    = "Launch Wi-Fi QR Setup AP",
    };
    const char *values[SET_ROW_COUNT] = {
        [SET_AUTO_ENABLED]  = NULL,
        [SET_AUTO_INTERVAL] = val_interval,
        [SET_AUTO_RESUME]   = val_resume,
        [SET_SYNC_NOW]      = "Run Now",
        [SET_WIFI_SETUP]    = "QR AP",
    };

    for (int i = 0; i < SET_ROW_COUNT; ++i) {
        int ry = 32 + i * 39;
        bool sel = (i == selected);
        pill(fb, 10, ry, 380, 34, sel ? BLACK : WHITE, !sel, BLACK);

        enum ink ic = sel ? YELLOW : BLACK;
        int icx = 28, icy = ry + 17;
        if (i == SET_AUTO_ENABLED)       draw_icon_cycle(fb, icx, icy, ic);
        else if (i == SET_AUTO_INTERVAL) draw_icon_clock(fb, icx, icy, ic);
        else if (i == SET_AUTO_RESUME)   draw_icon_pause(fb, icx, icy, ic);
        else if (i == SET_SYNC_NOW)      draw_icon_sync(fb, icx, icy, ic);
        else                             draw_icon_qr(fb, icx, icy, ic);

        label(fb, 46, ry + 23, 294, &f16, sel ? WHITE : BLACK, labels[i]);

        if (i == SET_AUTO_ENABLED) {
            draw_toggle_switch(fb, 344, ry + 8, cfg->auto_enabled, sel);
        } else {
            const char *v = values[i];
            int pw = width(&f14, v) + 18;
            if (pw < 62) pw = 62;
            int px = 381 - pw;
            bool active_opt = (i == SET_AUTO_INTERVAL || i == SET_AUTO_RESUME) && cfg->auto_enabled;
            enum ink bg = sel ? YELLOW : (active_opt ? YELLOW : WHITE);
            pill(fb, px, ry + 7, pw, 20, bg, !sel, BLACK);
            center_label(fb, px + pw / 2, ry + 22, &f14, BLACK, v);
        }
    }

    // Bottom info banner (non-selectable): current Wi-Fi SSID & IP address
    int iy = 32 + SET_ROW_COUNT * 39;
    pill(fb, 10, iy, 380, 34, WHITE, true, BLACK);
    draw_icon_wifi_arcs(fb, 28, iy + 22, BLACK);
    if (!wifi_connected) draw_line(fb, 22, iy + 12, 34, iy + 23, 2, RED);

    char info[96];
    if (wifi_connected && ssid && *ssid && ip && *ip) {
        snprintf(info, sizeof(info), "Connected: %s (%s)", ssid, ip);
    } else if (wifi_connected && ssid && *ssid) {
        snprintf(info, sizeof(info), "Connected: %s", ssid);
    } else if (ssid && *ssid) {
        snprintf(info, sizeof(info), "Saved Wi-Fi: %s (Standby)", ssid);
    } else {
        snprintf(info, sizeof(info), "Wi-Fi: Not configured");
    }
    fit_label(fb, 46, iy + 23, 380, &f16, BLACK, info);

    // Keycap action hint footer + firmware version tag
    rect(fb, 0, 272, SCREEN_W, 28, WHITE);
    rect(fb, 0, 272, SCREEN_W, 1, BLACK);
    int x = 10;
    x = draw_keycap(fb, x, 278, "UP/DN", "Move", false) + 12;
    x = draw_keycap(fb, x, 278, "OK", "Select", false) + 12;
    draw_keycap(fb, x, 278, "Hold OK", "Back", true);
    label(fb, 390 - width(&f14, "V3.0.0"), 291, 392, &f14, BLACK, "V3.0.0");
}

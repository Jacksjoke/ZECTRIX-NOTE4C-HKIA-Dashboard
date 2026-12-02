#include "flights.h"
#include "cJSON.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

static const cJSON *field(const cJSON *o, const char *key) {
    return cJSON_GetObjectItemCaseSensitive(o, key);
}
static const char *string(const cJSON *v) {
    return cJSON_IsString(v) ? v->valuestring : "";
}
static bool clock_text(const char *s) {
    return strlen(s) >= 5 && isdigit((unsigned char)s[0]) && isdigit((unsigned char)s[1]) &&
        s[2] == ':' && isdigit((unsigned char)s[3]) && isdigit((unsigned char)s[4]) &&
        (s[0] < '2' || (s[0] == '2' && s[1] <= '3')) && s[3] <= '5';
}
static time_t day_start(const char *date) {
    int y, m, d;
    if (strlen(date) != 10 || strspn(date,"0123456789") != 4 || date[4] != '-' ||
        strspn(date+5,"0123456789") != 2 || date[7] != '-' || strspn(date+8,"0123456789") != 2 ||
        sscanf(date,"%4d-%2d-%2d",&y,&m,&d) != 3 ||
        y < 2020 || y > 2099) return 0;
    struct tm t = {.tm_year=y-1900,.tm_mon=m-1,.tm_mday=d};
    time_t result = mktime(&t);
    return t.tm_mday == d && t.tm_mon == m-1 ? result : 0;
}

static time_t at_time(time_t midnight,const char *clock) {
    if (!midnight || !clock_text(clock)) return 0;
    int hour=(clock[0]-'0')*10+clock[1]-'0';
    int minute=(clock[3]-'0')*10+clock[4]-'0';
    return midnight+3600*hour+60*minute;
}

static time_t published_time(const char *s) {
    if (strlen(s) != 25 || s[10] != 'T' || strcmp(s+19,"+08:00") != 0) return 0;
    char date[11];
    memcpy(date,s,10);
    date[10] = 0;
    return at_time(day_start(date),s+11); // The display shows minute precision.
}

static bool status_is(const char *status, const char *label) {
    size_t length = strlen(label);
    return !strncasecmp(status,label,length) && (status[length] == '\0' || status[length] == ' ');
}

static bool completed(enum board b, const char *status) {
    if (is_arrival(b)) return status_is(status,"Landed") || status_is(status,"At gate");
    return status_is(status,"Dep") || status_is(status,"Departed");
}

static time_t estimated_time(time_t midnight, const char *status) {
    const char *clock;
    if (!strncasecmp(status,"Est at ",7)) clock = status+7;
    else if (!strncasecmp(status,"Delayed to ",11)) clock = status+11;
    else return 0;

    if (strlen(clock) == 5) return at_time(midnight,clock);
    // HKIA supplies an explicit date when the estimate falls on a different day.
    if (strlen(clock) != 18 || clock[5] != ' ' || clock[6] != '(' || clock[9] != '/' ||
        clock[12] != '/' || clock[17] != ')') return 0;
    char iso_date[11];
    snprintf(iso_date,sizeof(iso_date),"%.4s-%.2s-%.2s",clock+13,clock+10,clock+7);
    return at_time(day_start(iso_date),clock);
}

bool flight_expire(struct schedule *s, time_t now) {
    int past = 0;
    while (past < s->count && flight_time(&s->rows[past])+60 <= now) ++past;
    if (!past) return false;
    s->count -= past;
    memmove(s->rows,s->rows+past,s->count*sizeof(s->rows[0]));
    return true;
}

time_t flight_next_expiry(const struct schedule *s) {
    return s->count ? flight_time(&s->rows[0])+60 : 0;
}

bool flight_alert(const char *s) {
    return !strncasecmp(s,"cancel",6) || !strncasecmp(s,"delay",5) ||
        !strncasecmp(s,"divert",6) || !strncasecmp(s,"final call",10) ||
        !strncasecmp(s,"gate closed",11);
}
static void routes(char *dst, size_t size, const cJSON *list) {
    const cJSON *item;
    size_t used = 0;
    cJSON_ArrayForEach(item,list) {
        const char *code = string(item);
        if (!*code) continue;
        int added = snprintf(dst+used,size-used,"%s%s",used ? "/" : "",code);
        if (added < 0 || (size_t)added >= size-used) break;
        used += (size_t)added;
    }
    if (!*dst) snprintf(dst,size,"--");
}
static void insert(struct schedule *s, const struct flight *f) {
    // Keep a bounded, stable list even if date buckets arrive out of order.
    int pos = 0;
    while (pos < s->count && flight_time(&s->rows[pos]) <= flight_time(f)) ++pos;
    if (pos == FLIGHT_CAP) return;
    if (s->count < FLIGHT_CAP) ++s->count;
    memmove(s->rows+pos+1,s->rows+pos,(s->count-pos-1)*sizeof(*f));
    s->rows[pos] = *f;
}

bool flight_parse(const char *json, size_t length, enum board b, time_t now, struct schedule *out) {
    cJSON *root = cJSON_ParseWithLengthOpts(json,length+1,NULL,true);
    if (!cJSON_IsArray(root)) { cJSON_Delete(root); return false; }
    struct schedule candidate = {.fetched = now};
    time_t minute = now - now % 60;
    struct tm local;
    localtime_r(&now,&local);
    char today[11];
    strftime(today,sizeof(today),"%Y-%m-%d",&local);
    bool found_today = false, valid = true;
    const cJSON *g;
    cJSON_ArrayForEach(g,root) {
        const cJSON *arr = field(g,"arrival"), *cargo = field(g,"cargo");
        if (!cJSON_IsBool(arr) || !cJSON_IsFalse(cargo) ||
            !!cJSON_IsTrue(arr) != is_arrival(b)) continue;
        const char *date = string(field(g,"date"));
        const cJSON *list = field(g,"list");
        time_t midnight=day_start(date);
        if (!cJSON_IsArray(list) || !midnight) { valid = false; break; }
        if (!strcmp(today,date)) {
            found_today = true;
            candidate.published = published_time(string(field(g,"lastUpdatedTime")));
        }
        int usable = 0;
        const cJSON *row;
        cJSON_ArrayForEach(row,list) {
            const char *num = string(field(cJSON_GetArrayItem(field(row,"flight"),0),"no"));
            const char *clock = string(field(row,"time"));
            struct flight f = {.scheduled = at_time(midnight,clock)};
            if (!*num || !f.scheduled || strlen(clock) != 5) continue;
            ++usable;
            const char *status = string(field(row,"status"));
            if (completed(b,status)) continue;
            f.estimate = estimated_time(midnight,status);
            if (!f.estimate && (status_is(status,"Delayed") || status_is(status,"Est at"))) continue;
            time_t at = flight_time(&f);
            if (at < minute || at > minute+24*3600) continue;
            if (candidate.count==FLIGHT_CAP && at>=flight_time(&candidate.rows[FLIGHT_CAP-1])) continue;
            snprintf(f.status,sizeof(f.status),"%s",*status ? status : "Scheduled");
            snprintf(f.number,sizeof(f.number),"%s",num);
            routes(f.route,sizeof(f.route),field(row,is_arrival(b) ? "origin" : "destination"));
            const char *facility = string(field(row,is_arrival(b) ? "baggage" : "gate"));
            snprintf(f.facility,sizeof(f.facility),"%s",*facility ? facility : "--");
            snprintf(f.terminal,sizeof(f.terminal),"%s",string(field(row,"terminal")));
            insert(&candidate,&f);
        }
        if (cJSON_GetArraySize(list) && !usable) { valid = false; break; }
    }
    cJSON_Delete(root);
    if (!found_today || !valid) return false;
    *out = candidate;
    return true;
}

// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – the diary of the Nano in core_miner (1.0.2,
 * krok 211, ADR-0079). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Z pohledu stavového světla (každé 2 s) skládá minutové řádky a události: start, výstrahy,
 *     pool, režim, profil, pohotovost, ladění, blok a příkazy uživatele (bez hesel a jmen).
 */
#include "sh_bbox.h"
#include "sh_diary.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define STEADY_MS 10000u /* the same for so long = it is so */

/* a value that must stay before it is an event */
typedef struct {
    int      now, told, any;
    uint64_t since;
} steady;

static sh_diary_acc    g_acc;
static sh_diary_alerts g_al;
static uint64_t        g_min_ms, g_first_ms;
static int             g_minutes, g_started, g_block;
static steady          g_pool, g_mode, g_prof, g_stby, g_search;
static pthread_mutex_t g_set = PTHREAD_MUTEX_INITIALIZER;
static char            g_set_cmd[24];
static uint64_t        g_set_ms;

static int changed(steady *s, int v, uint64_t now_ms)
{
    if (!s->any || v != s->now) {
        s->now   = v;
        s->since = now_ms;
        if (!s->any) { /* the first one is the state at the start, no change */
            s->any  = 1;
            s->told = v;
        }
        return 0;
    }
    if (v == s->told || now_ms - s->since < STEADY_MS)
        return 0;
    s->told = v;
    return 1;
}

static int tick_now(sh_bbox_rec *r)
{
    char  line[96] = "";
    FILE *f        = fopen(SH_BBOX_NOW, "re");
    if (!f)
        return -1;
    int ok = fgets(line, sizeof line, f) && sh_bbox_parse_line(line, r) == 0;
    fclose(f);
    return ok && llabs((long long)time(NULL) - r->t) <= 10 ? 0 : -1; /* mm_miner runs */
}

/* the start of this run, once: a new core_miner in the same run is no start */
static void start(const struct sh_diary_look *l)
{
    char d[96];
    if (access(SH_DIARY_BOOT_FILE, F_OK) == 0)
        return;
    snprintf(d, sizeof d, "0x%02X.%X %s", l->boot_reason, l->boot_sub,
            l->version ? l->version : "");
    if (sh_diary_event("start", d) != 0)
        return;
    FILE *f = fopen(SH_DIARY_BOOT_FILE, "we");
    if (f)
        fclose(f);
}

static void minute(const struct sh_diary_look *l)
{
    char                rest[200];
    const sh_diary_acc *a = &g_acc;
    snprintf(rest, sizeof rest, "%d;%d;%d;%d;%d;%lld.%02lld;%d;%d;%d;%d;%d;%d;%d;%s;%d",
            a->pn ? (int)(a->w / a->pn) : -1, a->pn ? a->w_max : -1, a->vin_min, a->rail, a->pll,
            a->ths / a->n / 100, a->ths / a->n % 100, a->tmax, l->tboard, a->fan,
            sh_diary_err(l->in), a->wifi_min, l->pool, l->mode, sh_bbox_state_name(a->state),
            l->light);
    (void)sh_diary_put('M', rest);
    if (g_minutes++ % SH_DIARY_CHIPS_N == 0 && l->in->chips > 0) {
        size_t n = 0;
        for (int i = 0; i < l->in->chips && n + 16 < sizeof rest; i++) {
            uint64_t all = (uint64_t)l->in->pass[i] + l->in->fail[i];
            n += (size_t)snprintf(rest + n, sizeof rest - n, "%s%d/%d", i ? ";" : "",
                    l->in->temp[i], all ? (int)((uint64_t)l->in->fail[i] * 10000u / all) : -1);
        }
        (void)sh_diary_put('C', rest);
    }
}

void sh_diary_look(const struct sh_diary_look *l, uint64_t now_ms)
{
    sh_bbox_rec  t;
    sh_diary_now n = { .w = -1, .ths_x100 = l->ths_x100, .wifi_q = l->in->wifi_q };
    const char  *kind;
    char         text[SH_LIGHT_KEY_CAP + 80], key[SH_LIGHT_KEY_CAP];
    int          fresh = tick_now(&t) == 0;

    if (!g_first_ms)
        g_first_ms = g_min_ms = now_ms ? now_ms : 1;
    if (!g_started && (l->ready || now_ms - g_first_ms > 120000u)) {
        g_started = 1;
        start(l);
    }
    for (int i = 0; i < l->in->chips; i++)
        if (l->in->temp[i] > n.tmax)
            n.tmax = l->in->temp[i];
    if (fresh) {
        n.w      = t.w;
        n.vin_mv = t.vin_mv;
        n.rail   = t.rail_mv;
        n.pll    = t.pll;
        n.fan    = t.fan;
        n.state  = t.state;
    }
    sh_diary_add(&g_acc, &n);

    /* no alerts of the start itself: the chips and the pool come up in the first minutes */
    if (now_ms - g_first_ms > 180000u)
        while (sh_diary_alert(&g_al, l->warn, l->caut, now_ms, &kind, key, sizeof key))
            (void)sh_diary_event(kind, key);
    if (l->pool >= 0 && changed(&g_pool, l->pool, now_ms)) {
        snprintf(text, sizeof text, "%d %.70s", l->pool + 1, l->pool_url ? l->pool_url : "");
        (void)sh_diary_event("pool", text);
    }
    if (l->ready && changed(&g_mode, l->mode, now_ms)) {
        snprintf(text, sizeof text, "%d", l->mode);
        (void)sh_diary_event("mode", text);
    }
    if (fresh) { /* a ramp is the way to the profile */
        int p = t.state == SH_BBOX_FACTORY ? 0 : t.state == SH_BBOX_MANUAL ? 2 : 1;
        if (changed(&g_prof, p, now_ms))
            (void)sh_diary_event("run", p == 0 ? "fac" : p == 1 ? "prof" : "man");
    }
    if (l->ready && changed(&g_stby, l->standby, now_ms))
        (void)sh_diary_event("standby", l->standby ? "on" : "off");
    if (changed(&g_search, l->search, now_ms))
        (void)sh_diary_event("search", l->search == 2 ? "chips" : l->search ? "boost" : "end");
    if (l->block && !g_block)
        (void)sh_diary_event("block", "");
    g_block = l->block;

    if (now_ms - g_min_ms >= SH_DIARY_MINUTE_MS) {
        g_min_ms = now_ms;
        minute(l);
        memset(&g_acc, 0, sizeof g_acc);
    }
}

/* only commands without names and passwords carry their words; a slider gives one event in 10 s */
void sh_diary_set(const char *cmd, const char *args, int ok)
{
    static const char *const words[] = { "sh-tune", "sh-fan", "workmode", "fan-spd" };
    struct timespec          ts;
    char                     d[64];
    int                      show = 0;
    if (!cmd)
        return;
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++)
        show = show || !strcmp(cmd, words[i]);
    if (args && strstr(args, "name"))
        show = 0;
    clock_gettime(CLOCK_BOOTTIME, &ts);
    uint64_t now = (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u + 1u;
    pthread_mutex_lock(&g_set);
    int again = g_set_ms && !strcmp(g_set_cmd, cmd) && now - g_set_ms < STEADY_MS;
    if (!again) {
        snprintf(g_set_cmd, sizeof g_set_cmd, "%s", cmd);
        g_set_ms = now;
    }
    pthread_mutex_unlock(&g_set);
    if (again)
        return;
    snprintf(d, sizeof d, "%s %.20s", ok ? "ok" : "no", cmd);
    if (show && args) {
        size_t n = strlen(d);
        snprintf(d + n, sizeof d - n, " %.28s", args);
    }
    (void)sh_diary_event("set", d);
}

void sh_diary_reset(void)
{
    memset(&g_acc, 0, sizeof g_acc);
    memset(&g_al, 0, sizeof g_al);
    memset(&g_pool, 0, sizeof g_pool);
    memset(&g_mode, 0, sizeof g_mode);
    memset(&g_prof, 0, sizeof g_prof);
    memset(&g_stby, 0, sizeof g_stby);
    memset(&g_search, 0, sizeof g_search);
    g_min_ms = g_first_ms = g_set_ms = 0;
    g_minutes = g_started = g_block = 0;
}

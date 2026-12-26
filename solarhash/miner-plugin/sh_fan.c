// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Ventilátor – čistá logika: kontrola nastavení, regulátor na nejteplejší čip, pojistky.
 *
 * Změna B – fan settings: pure logic (parsing, validation, guard). No I/O, so
 * core_miner, mm_miner and the host unit test link the same code.
 */
#include "sh_fan.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* whole decimal number of 1..3 digits filling the text, else -1 */
static int small_uint(const char *s)
{
    int v = 0, n = 0;

    if (!s || !*s)
        return -1;
    for (; *s; s++, n++) {
        if (*s < '0' || *s > '9' || n >= 3)
            return -1;
        v = v * 10 + (*s - '0');
    }
    return v;
}

static int target_ok(int t)
{
    return t == SH_FAN_DEFAULT || (t >= SH_FAN_T_MIN && t <= SH_FAN_T_MAX);
}

static int fixed_ok(int d)
{
    return d == SH_FAN_AUTO || (d >= SH_FAN_DUTY_MIN && d <= SH_FAN_DUTY_MAX);
}

int sh_fan_parse_args(const char *args, sh_fan_req *out)
{
    char buf[32];

    if (!args || !out || strlen(args) >= sizeof buf)
        return -1;
    strcpy(buf, args);
    memset(out, 0, sizeof *out);

    if (!strncmp(buf, "fixed-", 6)) {
        const char *v = buf + 6;
        int         d = !strcmp(v, "auto") ? SH_FAN_AUTO : small_uint(v);
        /* "fixed-0" is not accepted: "auto" says it */
        if (d < 0 || !fixed_ok(d) || (d == SH_FAN_AUTO && strcmp(v, "auto")))
            return -1;
        out->kind  = SH_FAN_FIXED;
        out->value = (uint8_t)d;
        return 0;
    }
    if (!strncmp(buf, "use-", 4)) { /* krok 78 */
        char *v = buf + 4, *b = strchr(v, '-');
        if (!b)
            return -1;
        *b++  = '\0';
        int d = !strcmp(v, "auto") ? SH_FAN_AUTO : small_uint(v);
        int t = !strcmp(b, "def") ? SH_FAN_DEFAULT : small_uint(b);
        if (d < 0 || !fixed_ok(d) || (d == SH_FAN_AUTO && strcmp(v, "auto")) || t < 0 ||
                !target_ok(t) || (t == SH_FAN_DEFAULT && strcmp(b, "def")))
            return -1;
        out->kind  = SH_FAN_USE;
        out->value = (uint8_t)d;
        out->to    = (uint8_t)t;
        return 0;
    }
    if (!strncmp(buf, "testfix-", 8)) {
        const char *v = buf + 8;
        int         d = !strcmp(v, "off") ? SH_FAN_AUTO : small_uint(v);
        if (d < 0 || !fixed_ok(d) || (d == SH_FAN_AUTO && strcmp(v, "off")))
            return -1;
        out->kind  = SH_FAN_TESTFIX;
        out->value = (uint8_t)d;
        return 0;
    }
    if (!strncmp(buf, "test-", 5)) {
        const char *v = buf + 5;
        int         t = !strcmp(v, "off") ? SH_FAN_DEFAULT : small_uint(v);
        if (t < 0 || !target_ok(t) || (t == SH_FAN_DEFAULT && strcmp(v, "off")))
            return -1;
        out->kind  = SH_FAN_TEST;
        out->value = (uint8_t)t;
        return 0;
    }
    if (!strncmp(buf, "nightmode-", 10)) {
        char *v = buf + 10, *b = strchr(v, '-'), *c = b ? strchr(b + 1, '-') : NULL;
        out->kind = SH_FAN_NMODE;
        out->mode = out->to = 255; /* no hours given: keep the stored ones */
        if (!strcmp(v, "off")) {
            out->value = SH_FAN_NMODE_OFF;
            return 0;
        }
        if (b && !c)
            return -1;
        if (b)
            *b = *c = '\0';
        int m = small_uint(v);
        if (m < 0 || m >= SH_FAN_NMODE_MAX)
            return -1;
        if (b) {
            int from = small_uint(b + 1), to = small_uint(c + 1);
            if (from < 0 || from > 23 || to < 0 || to > 23 || from == to)
                return -1;
            out->mode = (uint8_t)from;
            out->to   = (uint8_t)to;
        }
        out->value = (uint8_t)(m + 1);
        return 0;
    }
    if (!strcmp(buf, "night-off")) {
        out->kind  = SH_FAN_NIGHT;
        out->value = SH_FAN_NIGHT_OFF;
        return 0;
    }
    if (!strncmp(buf, "night-", 6)) {
        char *a = buf + 6, *b = strchr(a, '-'), *c = b ? strchr(b + 1, '-') : NULL;
        if (!b || !c)
            return -1;
        *b = *c = '\0';
        int cap = small_uint(a), from = small_uint(b + 1), to = small_uint(c + 1);
        if (cap < SH_FAN_DUTY_MIN || cap > SH_FAN_DUTY_MAX || from < 0 || from > 23 || to < 0 ||
                to > 23 || from == to)
            return -1;
        out->kind  = SH_FAN_NIGHT;
        out->value = (uint8_t)cap;
        out->mode  = (uint8_t)from;
        out->to    = (uint8_t)to;
        return 0;
    }
    if (!strncmp(buf, "target-", 7)) {
        char *m   = buf + 7;
        char *sep = strchr(m, '-');
        if (!sep)
            return -1;
        *sep  = '\0';
        int t = small_uint(sep + 1);
        int mode;
        if (!strcmp(m, "all"))
            mode = SH_FAN_ALL;
        else if ((mode = small_uint(m)) < 0 || mode >= SH_FAN_MODES)
            return -1;
        if (t < 0 || !target_ok(t))
            return -1;
        out->kind  = SH_FAN_TARGET;
        out->mode  = (uint8_t)mode;
        out->value = (uint8_t)t;
        return 0;
    }
    return -1;
}

int sh_fan_format(const sh_fan_req *r, char *buf, size_t cap)
{
    if (!r || !buf || !cap)
        return -1;
    if (r->kind == SH_FAN_FIXED) {
        if (r->value == SH_FAN_AUTO)
            snprintf(buf, cap, "fixed-auto");
        else
            snprintf(buf, cap, "fixed-%u", r->value);
        return 0;
    }
    if (r->kind == SH_FAN_TEST) {
        if (r->value == SH_FAN_DEFAULT)
            snprintf(buf, cap, "test-off");
        else
            snprintf(buf, cap, "test-%u", r->value);
        return 0;
    }
    if (r->kind == SH_FAN_USE) {
        char d[8], t[8];
        snprintf(d, sizeof d, r->value ? "%u" : "auto", r->value);
        snprintf(t, sizeof t, r->to ? "%u" : "def", r->to);
        snprintf(buf, cap, "use-%s-%s", d, t);
        return 0;
    }
    if (r->kind == SH_FAN_TESTFIX) {
        if (r->value == SH_FAN_AUTO)
            snprintf(buf, cap, "testfix-off");
        else
            snprintf(buf, cap, "testfix-%u", r->value);
        return 0;
    }
    if (r->kind == SH_FAN_NMODE) {
        if (r->value == SH_FAN_NMODE_OFF)
            snprintf(buf, cap, "nightmode-off");
        else if (r->mode > 23)
            snprintf(buf, cap, "nightmode-%u", r->value - 1u);
        else
            snprintf(buf, cap, "nightmode-%u-%u-%u", r->value - 1u, r->mode, r->to);
        return 0;
    }
    if (r->kind == SH_FAN_NIGHT) {
        if (r->value == SH_FAN_NIGHT_OFF)
            snprintf(buf, cap, "night-off");
        else
            snprintf(buf, cap, "night-%u-%u-%u", r->value, r->mode, r->to);
        return 0;
    }
    if (r->kind == SH_FAN_TARGET) {
        if (r->mode == SH_FAN_ALL)
            snprintf(buf, cap, "target-all-%u", r->value);
        else
            snprintf(buf, cap, "target-%u-%u", r->mode, r->value);
        return 0;
    }
    snprintf(buf, cap, "?");
    return -1;
}

int sh_fan_cfg_apply(sh_fan_cfg *cfg, const sh_fan_req *r)
{
    if (!cfg || !r)
        return -1;
    if (r->kind == SH_FAN_FIXED) {
        if (!fixed_ok(r->value))
            return -1;
        cfg->fixed = r->value;
        return 0;
    }
    if (r->kind == SH_FAN_NMODE) {
        if (r->value > SH_FAN_NMODE_MAX)
            return -1;
        if (r->mode <= 23 && r->to <= 23) {
            if (r->mode == r->to)
                return -1;
            cfg->nm_from = r->mode;
            cfg->nm_to   = r->to;
        }
        cfg->night_mode = r->value;
        return 0;
    }
    if (r->kind == SH_FAN_NIGHT) {
        if (r->value != SH_FAN_NIGHT_OFF &&
                (r->value < SH_FAN_DUTY_MIN || r->value > SH_FAN_DUTY_MAX || r->mode > 23 ||
                        r->to > 23 || r->mode == r->to))
            return -1;
        cfg->night_cap = r->value;
        if (r->value != SH_FAN_NIGHT_OFF) {
            cfg->night_from = r->mode;
            cfg->night_to   = r->to;
        }
        return 0;
    }
    if (r->kind == SH_FAN_TARGET) {
        if (!target_ok(r->value) || (r->mode != SH_FAN_ALL && r->mode >= SH_FAN_MODES))
            return -1;
        for (unsigned m = 0; m < SH_FAN_MODES; m++)
            if (r->mode == SH_FAN_ALL || r->mode == m)
                cfg->target[m] = r->value;
        return 0;
    }
    return -1;
}

uint8_t sh_fan_cfg_target_value(const char *text)
{
    int v = small_uint(text);
    return v >= 0 && target_ok(v) ? (uint8_t)v : SH_FAN_DEFAULT;
}

uint8_t sh_fan_cfg_fixed_value(const char *text)
{
    int v = small_uint(text);
    return v >= 0 && fixed_ok(v) ? (uint8_t)v : SH_FAN_AUTO;
}

uint8_t sh_fan_cfg_hour_value(const char *text, uint8_t dflt)
{
    int v = small_uint(text);
    return v >= 0 && v <= 23 ? (uint8_t)v : dflt;
}

int sh_fan_cfg_describe(const sh_fan_cfg *cfg, char *buf, size_t cap)
{
    char t[SH_FAN_MODES][8], night[24], fixed[8], nmode[24];

    if (!cfg || !buf || !cap)
        return -1;
    for (unsigned m = 0; m < SH_FAN_MODES; m++) {
        if (cfg->target[m] == SH_FAN_DEFAULT)
            snprintf(t[m], sizeof t[m], "def");
        else
            snprintf(t[m], sizeof t[m], "%u", cfg->target[m]);
    }
    if (cfg->fixed == SH_FAN_AUTO)
        snprintf(fixed, sizeof fixed, "auto");
    else
        snprintf(fixed, sizeof fixed, "%u", cfg->fixed);
    if (cfg->night_cap == SH_FAN_NIGHT_OFF)
        snprintf(night, sizeof night, "off");
    else
        snprintf(night, sizeof night, "%u %u-%u", cfg->night_cap, cfg->night_from, cfg->night_to);
    if (cfg->night_mode == SH_FAN_NMODE_OFF || cfg->night_mode > SH_FAN_NMODE_MAX)
        snprintf(nmode, sizeof nmode, "off %u-%u", cfg->nm_from, cfg->nm_to);
    else
        snprintf(nmode, sizeof nmode, "%u %u-%u", cfg->night_mode - 1u, cfg->nm_from, cfg->nm_to);
    /* 0.6.2: RANGE[]/DUTY[] (fixed limits, read by nobody) dropped so that NMODE[] with its
     * hours and CLOCK[] fit the API reason (worst case 94 + 13 bytes) */
    snprintf(buf, cap, "FIXED[%s] TARGET[0:%s 1:%s 2:%s] NIGHT[%s] NMODE[%s]", fixed, t[0], t[1],
            t[2], night, nmode);
    return 0;
}

int sh_fan_effective_fixed(uint8_t fixed, int tmax, int target, int *guard)
{
    if (fixed == SH_FAN_AUTO) {
        if (guard)
            *guard = 0;
        return -1;
    }
    if (guard && tmax > 0 && target > 0) {
        if (!*guard && tmax >= target + SH_FAN_GUARD_C)
            *guard = 1;
        else if (*guard && tmax <= target)
            *guard = 0;
    }
    return guard && *guard ? -1 : (int)fixed;
}

/* ---- 0.4.0 controller (ADR-0008) ----------------------------------------- */
static int clampi(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

void sh_fan_ctl_stop(sh_fan_ctl *c)
{
    if (c)
        c->active = 0;
}

int sh_fan_ctl_step(sh_fan_ctl *c, int tmax, int target, int floor_pct, int start_x10,
        uint64_t now_ms)
{
    return sh_fan_ctl_step2(c, tmax, target, floor_pct, SH_FAN_DUTY_MAX, start_x10, now_ms);
}

int sh_fan_ctl_step2(sh_fan_ctl *c, int tmax, int target, int floor_pct, int ceil_pct,
        int start_x10, uint64_t now_ms)
{
    int hi = clampi(ceil_pct, SH_FAN_DUTY_MIN, SH_FAN_DUTY_MAX) * 10;
    int lo = clampi(floor_pct, SH_FAN_DUTY_MIN, SH_FAN_DUTY_MAX) * 10;
    if (lo > hi)
        lo = hi; /* the night cap wins over a fixed duty */

    if (!c->active) {
        c->active   = 1;
        c->duty_x10 = clampi(start_x10, lo, hi);
        c->e_prev   = tmax > 0 ? tmax - target : 0;
        c->last_ms  = now_ms;
        return (c->duty_x10 + 5) / 10;
    }
    c->duty_x10 = clampi(c->duty_x10, lo, hi); /* floor or cap may have moved */
    if (tmax <= 0 || now_ms - c->last_ms < SH_FAN_CTL_MS)
        return (c->duty_x10 + 5) / 10;
    c->last_ms = now_ms;

    int e       = tmax - target;
    int delta   = SH_FAN_KP_X10 * (e - c->e_prev) + SH_FAN_KI_X10 * e;
    c->e_prev   = e;
    delta       = clampi(delta, -SH_FAN_DOWN_X10, SH_FAN_UP_X10);
    c->duty_x10 = clampi(c->duty_x10 + delta, lo, hi);
    return (c->duty_x10 + 5) / 10;
}

int sh_fan_plan(const sh_fan_cfg *cfg, uint8_t mode, int *target, int *floor_pct)
{
    int t = mode < SH_FAN_MODES ? cfg->target[mode] : SH_FAN_DEFAULT;

    if (cfg->fixed != SH_FAN_AUTO) {
        *target    = t != SH_FAN_DEFAULT ? t : SH_FAN_FIXED_TMAX;
        *floor_pct = cfg->fixed;
        return 1;
    }
    if (t != SH_FAN_DEFAULT) {
        *target    = t;
        *floor_pct = SH_FAN_DUTY_MIN;
        return 1;
    }
    return 0;
}

int sh_fan_is_night(const sh_fan_cfg *cfg, int hour)
{
    if (!cfg || cfg->night_cap == SH_FAN_NIGHT_OFF || hour < 0 || hour > 23 ||
            cfg->night_from == cfg->night_to)
        return 0;
    if (cfg->night_from < cfg->night_to)
        return hour >= cfg->night_from && hour < cfg->night_to;
    return hour >= cfg->night_from || hour < cfg->night_to; /* over midnight */
}

int sh_fan_plan2(const sh_fan_cfg *cfg, uint8_t mode, int hour, int tmax, int *night_lift,
        int *target, int *floor_pct, int *ceil_pct)
{
    int own = sh_fan_plan(cfg, mode, target, floor_pct);

    *ceil_pct = SH_FAN_DUTY_MAX;
    if (!sh_fan_is_night(cfg, hour)) {
        if (night_lift)
            *night_lift = 0;
        return own;
    }
    if (!own) { /* factory settings: at night the plugin holds the factory-like hottest chip */
        *target    = SH_FAN_NIGHT_TGT;
        *floor_pct = SH_FAN_DUTY_MIN;
    }
    if (night_lift) {
        if (!*night_lift && tmax >= SH_FAN_NIGHT_TMAX)
            *night_lift = 1;
        else if (*night_lift && tmax > 0 && tmax <= SH_FAN_NIGHT_TMAX - SH_FAN_NIGHT_HYST)
            *night_lift = 0;
    }
    /* quiet first: a fixed duty above the cap does not apply at night */
    if (*floor_pct > cfg->night_cap)
        *floor_pct = cfg->night_cap;
    if (night_lift && *night_lift) {
        /* safety, but no louder than needed: hold the hottest chip just under the
         * lift point instead of the (cooler) day target */
        if (*target < SH_FAN_NIGHT_TGT)
            *target = SH_FAN_NIGHT_TGT;
    } else {
        *ceil_pct = cfg->night_cap;
    }
    return 1;
}

void sh_fan_cfg_load(sh_fan_cfg *cfg, sh_fan_get_fn get, void *ctx)
{
    char        buf[16], key[24];
    const char *v;

    for (unsigned m = 0; m < SH_FAN_MODES; m++) {
        snprintf(key, sizeof key, SH_FAN_KEY_TARGET, m);
        v              = get ? get(ctx, key, buf, sizeof buf) : NULL;
        cfg->target[m] = sh_fan_cfg_target_value(v);
    }
    v          = get ? get(ctx, SH_FAN_KEY_FIXED, buf, sizeof buf) : NULL;
    cfg->fixed = sh_fan_cfg_fixed_value(v);
    /* 0.6.4: the quiet night fan is gone (Libor 28. 11.: the night is the power mode, Low or
     * Mid, not a fan percentage). A stored cap is ignored; the hours stay as the default of
     * the night power hours of a 0.6.1 store. */
    cfg->night_cap  = SH_FAN_NIGHT_OFF;
    v               = get ? get(ctx, SH_FAN_KEY_NFROM, buf, sizeof buf) : NULL;
    cfg->night_from = sh_fan_cfg_hour_value(v, SH_FAN_NIGHT_DFROM);
    v               = get ? get(ctx, SH_FAN_KEY_NTO, buf, sizeof buf) : NULL;
    cfg->night_to   = sh_fan_cfg_hour_value(v, SH_FAN_NIGHT_DTO);
    v               = get ? get(ctx, SH_FAN_KEY_NMODE, buf, sizeof buf) : NULL;
    {
        int m           = small_uint(v);
        cfg->night_mode = m >= 0 && m < SH_FAN_NMODE_MAX ? (uint8_t)(m + 1) : SH_FAN_NMODE_OFF;
    }
    if (cfg->night_from == cfg->night_to)
        cfg->night_cap = SH_FAN_NIGHT_OFF; /* an empty window is no night mode */
    /* 0.6.2 own hours; 0.6.1 stored none and used the fan's night hours */
    v            = get ? get(ctx, SH_FAN_KEY_NMFROM, buf, sizeof buf) : NULL;
    cfg->nm_from = sh_fan_cfg_hour_value(v, cfg->night_from);
    v            = get ? get(ctx, SH_FAN_KEY_NMTO, buf, sizeof buf) : NULL;
    cfg->nm_to   = sh_fan_cfg_hour_value(v, cfg->night_to);
    if (cfg->nm_from == cfg->nm_to)
        cfg->night_mode = SH_FAN_NMODE_OFF;
}

int sh_fan_in_window(int from, int to, int hour)
{
    if (hour < 0 || hour > 23 || from == to)
        return 0;
    if (from < to)
        return hour >= from && hour < to;
    return hour >= from || hour < to;
}

int sh_fan_nmode_step(const sh_fan_cfg *cfg, int hour, int cur, int saved, int *seen, int *to)
{
    if (!cfg || !seen || !to || hour < 0 || hour > 23)
        return SH_NMODE_NONE; /* clock not set: never switch blindly */
    int on = cfg->night_mode != SH_FAN_NMODE_OFF && cfg->night_mode <= SH_FAN_NMODE_MAX;
    if (!on || !sh_fan_in_window(cfg->nm_from, cfg->nm_to, hour)) {
        *seen = 0;
        if (saved >= 0 && saved < SH_FAN_MODES) {
            *to = saved; /* morning, or night power switched off: back to the day mode */
            return SH_NMODE_RESTORE;
        }
        return SH_NMODE_NONE;
    }
    if (*seen)
        return SH_NMODE_NONE; /* this night already handled: a manual change stays */
    *seen     = 1;
    int night = cfg->night_mode - 1;
    if (saved < 0 && night == SH_FAN_NMODE_STBY) {
        *to = cur; /* 0.8.11: soft-off; the day mode is what comes back */
        return SH_NMODE_TO_STANDBY;
    }
    if (saved < 0 && cur != night) { /* 0.8.11: also up (0.6.1: only down) */
        *to = night;
        return SH_NMODE_TO_NIGHT;
    }
    return SH_NMODE_NONE;
}

size_t sh_fan_cfg_keys(const sh_fan_cfg *cfg, const sh_fan_req *r, char keys[][24], char vals[][8])
{
    size_t n = 0;

    if (r->kind == SH_FAN_FIXED) {
        snprintf(keys[0], 24, "%s", SH_FAN_KEY_FIXED);
        snprintf(vals[0], 8, "%u", cfg->fixed);
        return 1;
    }
    if (r->kind == SH_FAN_NMODE) {
        snprintf(keys[0], 24, "%s", SH_FAN_KEY_NMODE);
        if (cfg->night_mode == SH_FAN_NMODE_OFF)
            snprintf(vals[0], 8, "off");
        else
            snprintf(vals[0], 8, "%u", cfg->night_mode - 1u);
        snprintf(keys[1], 24, "%s", SH_FAN_KEY_NMFROM);
        snprintf(vals[1], 8, "%u", cfg->nm_from);
        snprintf(keys[2], 24, "%s", SH_FAN_KEY_NMTO);
        snprintf(vals[2], 8, "%u", cfg->nm_to);
        return 3;
    }
    if (r->kind == SH_FAN_NIGHT) {
        snprintf(keys[0], 24, "%s", SH_FAN_KEY_NCAP);
        snprintf(vals[0], 8, "%u", cfg->night_cap);
        snprintf(keys[1], 24, "%s", SH_FAN_KEY_NFROM);
        snprintf(vals[1], 8, "%u", cfg->night_from);
        snprintf(keys[2], 24, "%s", SH_FAN_KEY_NTO);
        snprintf(vals[2], 8, "%u", cfg->night_to);
        return 3;
    }
    for (unsigned m = 0; m < SH_FAN_MODES; m++) {
        if (r->mode != SH_FAN_ALL && r->mode != m)
            continue;
        snprintf(keys[n], 24, SH_FAN_KEY_TARGET, m);
        snprintf(vals[n], 8, "%u", cfg->target[m]);
        n++;
    }
    return n;
}

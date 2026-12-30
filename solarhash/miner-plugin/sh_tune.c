// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Ladění napětí a frekvence – čistá logika: kontrola příkazů, stav, pojistky (105 °C, 150 W).
 *
 * Změna I – sh-tune: argument parsing, state and safety rules (no hardware access).
 * 0.8.5 (ADR-0034): slot commands, names, the profile list for the page, the whole-part read.
 */
#include "sh_tune.h"
#include "sh_fan.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* decimal with optional leading '-', at most 4 digits; INT_MIN-ish on error */
static int small_int(const char *s, int *out)
{
    int neg = 0, v = 0, n = 0;
    if (!s || !*s)
        return -1;
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    for (; *s; s++, n++) {
        if (*s < '0' || *s > '9' || n >= 4)
            return -1;
        v = v * 10 + (*s - '0');
    }
    if (!n)
        return -1;
    *out = neg ? -v : v;
    return 0;
}

/* ---- 0.8.5 names (ADR-0034) ------------------------------------------------ */
int sh_tune_name_ok(const char *name)
{
    const unsigned char *u = (const unsigned char *)name;
    size_t               n = name ? strlen(name) : 0;
    if (!name || n > SH_TUNE_NAME_MAX)
        return 0;
    while (*u) {
        unsigned c = *u;
        int      more;
        if (c < 0x20 || c == 0x7f) /* 0.8.6: any other character (Libor 11. 12.: a comma) */
            return 0;
        if (c < 0x80)
            more = 0;
        else if (c >= 0xc2 && c <= 0xdf)
            more = 1;
        else if (c >= 0xe0 && c <= 0xef)
            more = 2;
        else if (c >= 0xf0 && c <= 0xf4)
            more = 3;
        else
            return 0;
        u++;
        for (int i = 0; i < more; i++, u++)
            if ((*u & 0xc0) != 0x80)
                return 0;
    }
    return 1;
}

static int hexval(char c)
{
    return c >= '0' && c <= '9'    ? c - '0'
            : c >= 'a' && c <= 'f' ? c - 'a' + 10
            : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                   : -1;
}

int sh_tune_name_from_hex(const char *hex, char *name, size_t cap)
{
    size_t n = hex ? strlen(hex) : 0;
    if (name && cap)
        name[0] = '\0'; /* nothing kept from before on a refusal */
    if (!hex || !name || n % 2 || n / 2 > SH_TUNE_NAME_MAX || n / 2 >= cap)
        return -1;
    for (size_t i = 0; i < n / 2; i++) {
        int h = hexval(hex[2 * i]), l = hexval(hex[2 * i + 1]);
        if (h < 0 || l < 0) {
            name[0] = '\0';
            return -1;
        }
        name[i] = (char)(h << 4 | l);
    }
    name[n / 2] = '\0';
    if (memchr(name, '\0', n / 2) || !sh_tune_name_ok(name)) {
        name[0] = '\0';
        return -1;
    }
    return 0;
}

int sh_tune_name_to_hex(const char *name, char *hex, size_t cap)
{
    size_t n = name ? strlen(name) : 0;
    if (!hex || !cap || 2 * n >= cap)
        return -1;
    for (size_t i = 0; i < n; i++)
        snprintf(hex + 2 * i, 3, "%02x", (unsigned char)name[i]);
    hex[2 * n] = '\0';
    return 0;
}

/* "store-N-t|g-<hex>", "use-N", "edit-N", "name-N-<hex>", "drop-N"; ADR-0046: an optional set
 * first ("l-", "m-", "h-", "b-"; none = the set that runs) and "use-0" = no profile (factory) */
static const char g_set_letter[SH_TUNE_SETS] = { 'l', 'm', 'h', 'b' };
/* ADR-0051: "tuned-<verb>" by SH_TUNE_TUNED_* */
static const char *const g_tuned_verb[] = { "off", "on", "keep", "back", "drop", "base", "new",
    "done" };

static int slot_args(char *s, sh_tune_req *out)
{
    for (int k = 0; k < SH_TUNE_SETS; k++)
        if (s[0] == g_set_letter[k] && s[1] == '-') {
            out->c = (uint8_t)(k + 1);
            s += 2;
            break;
        }
    static const struct {
        const char *verb;
        int         kind, more;
    } v[] = { { "store-", SH_TUNE_SLOT_STORE, 1 }, { "use-", SH_TUNE_SLOT_USE, 0 },
        { "edit-", SH_TUNE_SLOT_EDIT, 0 }, { "name-", SH_TUNE_SLOT_NAME, 1 },
        { "drop-", SH_TUNE_SLOT_DROP, 0 } };
    for (size_t i = 0; i < sizeof v / sizeof v[0]; i++) {
        size_t l = strlen(v[i].verb);
        if (strncmp(s, v[i].verb, l))
            continue;
        s += l;
        if ((s[0] < '1' && !(s[0] == '0' && v[i].kind == SH_TUNE_SLOT_USE)) ||
                s[0] > '0' + SH_TUNE_SLOTS)
            return -1;
        out->kind = (uint8_t)v[i].kind;
        out->a    = (int16_t)(s[0] - '0');
        if (!v[i].more)
            return s[1] ? -1 : 0;
        if (s[1] != '-')
            return -1;
        s += 2;
        if (v[i].kind == SH_TUNE_SLOT_STORE) {
            if ((s[0] != 't' && s[0] != 'g') || s[1] != '-')
                return -1;
            out->b = s[0] == 'g';
            s += 2;
        }
        return sh_tune_name_from_hex(s, out->name, sizeof out->name);
    }
    return -1;
}

int sh_tune_parse_args(const char *args, sh_tune_req *out)
{
    char buf[96];
    int  a, b;

    if (!args || !out || strlen(args) >= sizeof buf)
        return -1;
    strcpy(buf, args);
    memset(out, 0, sizeof *out);
    if (!strcmp(buf, "off")) {
        out->kind = SH_TUNE_OFF;
        return 0;
    }
    if (!strcmp(buf, "ping")) {
        out->kind = SH_TUNE_PING;
        return 0;
    }
    if (!strcmp(buf, "save")) {
        out->kind = SH_TUNE_SAVE;
        return 0;
    }
    if (!strcmp(buf, "clear")) {
        out->kind = SH_TUNE_CLEAR;
        return 0;
    }
    if (!strcmp(buf, "boost-on")) {
        out->kind = SH_TUNE_BOOST_ON;
        return 0;
    }
    if (!strcmp(buf, "boost-off")) {
        out->kind = SH_TUNE_BOOST_OFF;
        return 0;
    }
    if (!strcmp(buf, "autotest-start")) {
        out->kind = SH_TUNE_AUTO_START;
        return 0;
    }
    if (!strcmp(buf, "autotest-stop")) {
        out->kind = SH_TUNE_AUTO_STOP;
        return 0;
    }
    if (!strcmp(buf, "src-test")) { /* ADR-0056 */
        out->kind = SH_TUNE_SRC_TEST;
        return 0;
    }
    if (!strcmp(buf, "supply-strong") || !strcmp(buf, "supply-orig")) { /* ADR-0070 */
        out->kind = SH_TUNE_SUPPLY;
        out->a    = buf[7] == 's';
        return 0;
    }
    if (!strncmp(buf, "limit-", 6)) { /* ADR-0084 */
        char *end;
        long  w = strtol(buf + 6, &end, 10);
        if (buf[6] < '1' || buf[6] > '9' || *end || !sh_tune_limit_ok((int)w))
            return -1;
        out->kind = SH_TUNE_LIMIT;
        out->a    = (int16_t)w;
        return 0;
    }
    if (!strcmp(buf, "chiptune-start-hold") || !strcmp(buf, "chiptune-start-more")) {
        out->kind = SH_TUNE_CHIP_START; /* ADR-0064, ADR-0075 */
        out->a    = buf[15] == 'h' ? SH_TUNE_TOL_HOLD : SH_TUNE_TOL_MORE;
        return 0;
    }
    if (!strncmp(buf, "chiptune-start-more-", 20)) { /* ADR-0094 */
        char *end;
        long  w = strtol(buf + 20, &end, 10);
        if (buf[20] < '1' || buf[20] > '9' || *end || w > SH_TUNE_MORE_MAX)
            return -1;
        out->kind = SH_TUNE_CHIP_START;
        out->a    = (int16_t)(SH_TUNE_TOL_MORE_N + w);
        return 0;
    }
    if (!strncmp(buf, "chiptune-start", 14)) { /* -<5..15>: tolerated errors in 0.1 % (ADR-0062) */
        long tol = 0;
        if (buf[14] == '-') {
            char *end;
            if (buf[15] < '1' || buf[15] > '9')
                return -1;
            tol = strtol(buf + 15, &end, 10);
            if (*end || tol < SH_TUNE_TOL_MIN || tol > SH_TUNE_TOL_MAX)
                return -1;
        } else if (buf[14])
            return -1;
        out->kind = SH_TUNE_CHIP_START;
        out->a    = (int16_t)tol;
        return 0;
    }
    for (int i = 0; i <= SH_TUNE_TUNED_DONE; i++)
        if (!strncmp(buf, "tuned-", 6) && !strcmp(buf + 6, g_tuned_verb[i])) {
            out->kind = SH_TUNE_TUNED;
            out->a    = (int16_t)i;
            return 0;
        }
    /* 0.8.51: "tuned-<on|off|drop>-<l|m|h|b><1..5>" names the profile */
    if (!strncmp(buf, "tuned-", 6)) {
        static const char sets[]     = "lmhb";
        static const int  by_place[] = { SH_TUNE_TUNED_ON, SH_TUNE_TUNED_OFF, SH_TUNE_TUNED_DROP };
        for (size_t k = 0; k < sizeof by_place / sizeof by_place[0]; k++) {
            const char *v = g_tuned_verb[by_place[k]], *s = buf + 6;
            size_t      n = strlen(v);
            if (strncmp(s, v, n) || s[n] != '-' || !s[n + 1] || !s[n + 2])
                continue;
            int nth = 0; /* ADR-0067 */
            if (s[n + 3] == '-' && s[n + 4] >= '1' && s[n + 4] <= '0' + SH_TUNE_TUNED_MAX &&
                    !s[n + 5])
                nth = s[n + 4] - '0';
            else if (s[n + 3])
                return -1;
            const char *l = strchr(sets, s[n + 1]);
            /* ADR-0082: "b0" = the Boost of the search */
            if (!l || s[n + 2] < (*l == 'b' ? '0' : '1') || s[n + 2] > '0' + SH_TUNE_SLOTS)
                return -1;
            out->kind = SH_TUNE_TUNED;
            out->a    = (int16_t)by_place[k];
            out->b    = (int16_t)(s[n + 2] - '0' + SH_TUNE_TUNED_NTH * nth);
            out->c    = (uint8_t)(l - sets + 1);
            return 0;
        }
        return -1;
    }
    if (!strcmp(buf, "autotest-new")) {
        out->kind = SH_TUNE_AUTO_NEW;
        return 0;
    }
    if (!strncmp(buf, "slot-", 5)) /* 0.8.5 (ADR-0034) */
        return slot_args(buf + 5, out);
    if (!strcmp(buf, "guard-0") || !strcmp(buf, "guard-1")) {
        out->kind = SH_TUNE_GUARD;
        out->a    = (int16_t)(buf[6] - '0');
        return 0;
    }
    if (!strncmp(buf, "mark-", 5)) {
        if (small_int(buf + 5, &a) || buf[5] == '-' || buf[5] == '+' || a < 1 ||
                a > SH_TUNE_MARK_MAX)
            return -1;
        out->kind = SH_TUNE_MARK;
        out->a    = (int16_t)a;
        return 0;
    }
    if (!strncmp(buf, "pt-drop-", 8)) { /* 0.8.11: the same three numbers as use-, fan required */
        char use[40];
        if (snprintf(use, sizeof use, "use-%s", buf + 8) >= (int)sizeof use ||
                sh_tune_parse_args(use, out) != 0 || out->kind != SH_TUNE_USE || !out->c) {
            memset(out, 0, sizeof *out);
            return -1;
        }
        out->kind = SH_TUNE_PT_DROP;
        return 0;
    }
    if (!strncmp(buf, "use-", 4)) {
        char *f = buf + 4, *sep = strchr(f, '-'), *sep2;
        int   c = 0;
        if (!sep || sep == f)
            return -1;
        *sep = '\0';
        sep2 = strchr(sep + 1, '-');
        if (sep2) { /* 0.7.2: "-<fan>" */
            *sep2 = '\0';
            if (sep2[1] == '\0' || sep2[1] == '-' || sep2[1] == '+' || small_int(sep2 + 1, &c) ||
                    c < SH_TUNE_USE_FAN_MIN || c > SH_TUNE_USE_FAN_MAX)
                return -1;
        }
        if (small_int(f, &a) || f[0] == '+' || a < SH_TUNE_FREQ_MIN || a > SH_TUNE_FREQ_MAX ||
                sep[1] == '\0' || small_int(sep + 1, &b) || sep[1] == '-' || sep[1] == '+' ||
                b < SH_TUNE_VOLT_MIN || b > SH_TUNE_VOLT_MAX)
            return -1;
        out->kind = SH_TUNE_USE;
        out->a    = (int16_t)a;
        out->b    = (int16_t)b;
        out->c    = (uint8_t)c;
        return 0;
    }
    if (!strncmp(buf, "volt-", 5)) {
        if (small_int(buf + 5, &a) || a < SH_TUNE_VOLT_MIN || a > SH_TUNE_VOLT_MAX ||
                buf[5] == '-' || buf[5] == '+')
            return -1;
        out->kind = SH_TUNE_VOLT;
        out->a    = (int16_t)a;
        return 0;
    }
    if (!strncmp(buf, "freq-", 5)) {
        if (small_int(buf + 5, &a) || a < SH_TUNE_FREQ_MIN || a > SH_TUNE_FREQ_MAX ||
                buf[5] == '-' || buf[5] == '+')
            return -1;
        out->kind = SH_TUNE_FREQ;
        out->a    = (int16_t)a;
        return 0;
    }
    if (!strncmp(buf, "chip-", 5)) {
        char *n = buf + 5, *sep = strchr(n, '-');
        if (!sep || sep == n)
            return -1;
        *sep = '\0';
        if (!strcmp(n, "all"))
            a = SH_TUNE_ALL;
        else if (small_int(n, &a) || n[0] == '-' || n[0] == '+' || a < 1 || a > SH_TUNE_CHIPS)
            return -1;
        if (small_int(sep + 1, &b) || b < -SH_TUNE_OFF_MAX || b > SH_TUNE_OFF_MAX)
            return -1;
        if (a == SH_TUNE_ALL && b != 0)
            return -1; /* "all" only resets */
        out->kind = SH_TUNE_CHIP;
        out->a    = (int16_t)a;
        out->b    = (int16_t)b;
        return 0;
    }
    return -1;
}

/* ADR-0046: "l-" .. "b-" for a slot command with a set, "" without */
static const char *set_pre(const sh_tune_req *r)
{
    static const char *pre[SH_TUNE_SETS + 1] = { "", "l-", "m-", "h-", "b-" };
    return r->c <= SH_TUNE_SETS ? pre[r->c] : "";
}

int sh_tune_format(const sh_tune_req *r, char *buf, size_t cap)
{
    if (!r || !buf || !cap)
        return -1;
    switch (r->kind) {
    case SH_TUNE_OFF:
        snprintf(buf, cap, "off");
        return 0;
    case SH_TUNE_PING:
        snprintf(buf, cap, "ping");
        return 0;
    case SH_TUNE_SAVE:
        snprintf(buf, cap, "save");
        return 0;
    case SH_TUNE_CLEAR:
        snprintf(buf, cap, "clear");
        return 0;
    case SH_TUNE_BOOST_ON:
        snprintf(buf, cap, "boost-on");
        return 0;
    case SH_TUNE_BOOST_OFF:
        snprintf(buf, cap, "boost-off");
        return 0;
    case SH_TUNE_AUTO_START:
        snprintf(buf, cap, "autotest-start");
        return 0;
    case SH_TUNE_AUTO_STOP:
        snprintf(buf, cap, "autotest-stop");
        return 0;
    case SH_TUNE_AUTO_NEW:
        snprintf(buf, cap, "autotest-new");
        return 0;
    case SH_TUNE_USE:
        if (r->c)
            snprintf(buf, cap, "use-%d-%d-%d", r->a, r->b, r->c);
        else
            snprintf(buf, cap, "use-%d-%d", r->a, r->b);
        return 0;
    case SH_TUNE_SRC_TEST:
        snprintf(buf, cap, "src-test");
        return 0;
    case SH_TUNE_SUPPLY:
        snprintf(buf, cap, r->a ? "supply-strong" : "supply-orig");
        return 0;
    case SH_TUNE_LIMIT:
        snprintf(buf, cap, "limit-%d", r->a);
        return 0;
    case SH_TUNE_CHIP_START:
        if (r->a == SH_TUNE_TOL_HOLD)
            snprintf(buf, cap, "chiptune-start-hold");
        else if (r->a == SH_TUNE_TOL_MORE)
            snprintf(buf, cap, "chiptune-start-more");
        else if (r->a > SH_TUNE_TOL_MORE_N)
            snprintf(buf, cap, "chiptune-start-more-%d", r->a - SH_TUNE_TOL_MORE_N);
        else if (r->a)
            snprintf(buf, cap, "chiptune-start-%d", r->a);
        else
            snprintf(buf, cap, "chiptune-start");
        return 0;
    case SH_TUNE_TUNED:
        if (r->a < 0 || r->a > SH_TUNE_TUNED_DONE)
            return -1;
        if (r->c && r->c <= SH_TUNE_SETS) {
            int n = snprintf(buf, cap, "tuned-%s-%c%d", g_tuned_verb[r->a], "lmhb"[r->c - 1],
                    r -> b % SH_TUNE_TUNED_NTH);
            if (r->b >= SH_TUNE_TUNED_NTH && n > 0 && (size_t)n < cap)
                snprintf(buf + n, cap - (size_t)n, "-%d", r->b / SH_TUNE_TUNED_NTH);
        } else
            snprintf(buf, cap, "tuned-%s", g_tuned_verb[r->a]);
        return 0;
    case SH_TUNE_PT_DROP:
        snprintf(buf, cap, "pt-drop-%d-%d-%d", r->a, r->b, r->c);
        return 0;
    case SH_TUNE_MARK:
        snprintf(buf, cap, "mark-%d", r->a);
        return 0;
    case SH_TUNE_VOLT:
        snprintf(buf, cap, "volt-%d", r->a);
        return 0;
    case SH_TUNE_FREQ:
        snprintf(buf, cap, "freq-%d", r->a);
        return 0;
    case SH_TUNE_CHIP:
        if (r->a == SH_TUNE_ALL)
            snprintf(buf, cap, "chip-all-0");
        else
            snprintf(buf, cap, "chip-%d-%d", r->a, r->b);
        return 0;
    case SH_TUNE_SLOT_STORE:
    case SH_TUNE_SLOT_NAME: {
        char hex[2 * SH_TUNE_NAME_MAX + 1];
        if (sh_tune_name_to_hex(r->name, hex, sizeof hex) != 0)
            hex[0] = '\0';
        if (r->kind == SH_TUNE_SLOT_STORE)
            snprintf(buf, cap, "slot-%sstore-%d-%c-%s", set_pre(r), r->a, r->b ? 'g' : 't', hex);
        else
            snprintf(buf, cap, "slot-%sname-%d-%s", set_pre(r), r->a, hex);
        return 0;
    }
    case SH_TUNE_SLOT_USE:
        snprintf(buf, cap, "slot-%suse-%d", set_pre(r), r->a);
        return 0;
    case SH_TUNE_SLOT_EDIT:
        snprintf(buf, cap, "slot-%sedit-%d", set_pre(r), r->a);
        return 0;
    case SH_TUNE_SLOT_DROP:
        snprintf(buf, cap, "slot-%sdrop-%d", set_pre(r), r->a);
        return 0;
    case SH_TUNE_GUARD:
        snprintf(buf, cap, "guard-%d", r->a ? 1 : 0);
        return 0;
    default:
        snprintf(buf, cap, "?");
        return -1;
    }
}

static int any_off(const sh_tune_state *st)
{
    for (int i = 0; i < SH_TUNE_CHIPS; i++)
        if (st->off[i])
            return 1;
    return 0;
}

int sh_tune_state_apply(sh_tune_state *st, const sh_tune_req *r, int mode, uint64_t now_ms)
{
    if (!st || !r)
        return -1;
    switch (r->kind) {
    case SH_TUNE_OFF:
        memset(st, 0, sizeof *st);
        return 0;
    case SH_TUNE_PING:
        st->last_cmd_ms = now_ms;
        return 0;
    case SH_TUNE_VOLT:
        if (r->a < SH_TUNE_VOLT_MIN || r->a > SH_TUNE_VOLT_MAX)
            return -1;
        st->volt_mv = r->a;
        break;
    case SH_TUNE_FREQ:
        if (r->a < SH_TUNE_FREQ_MIN || r->a > SH_TUNE_FREQ_MAX)
            return -1;
        st->base_mhz = r->a;
        break;
    case SH_TUNE_CHIP:
        if (r->b < -SH_TUNE_OFF_MAX || r->b > SH_TUNE_OFF_MAX)
            return -1;
        if (r->a == SH_TUNE_ALL) {
            if (r->b)
                return -1;
            memset(st->off, 0, sizeof st->off);
        } else if (r->a >= 1 && r->a <= SH_TUNE_CHIPS) {
            st->off[r->a - 1] = r->b;
        } else {
            return -1;
        }
        break;
    default:
        return -1;
    }
    if (!st->active)
        st->mode = mode;
    st->active      = st->volt_mv || st->base_mhz || any_off(st);
    st->last_cmd_ms = now_ms;
    return 0;
}

int sh_tune_boost_parse(const char *v)
{
    return !(v && !strcmp(v, "off"));
}

/* ADR-0084 */
int sh_tune_limit_ok(int w)
{
    return w >= SH_TUNE_LIMIT_MIN && w <= SH_TUNE_LIMIT_MAX &&
            (w - SH_TUNE_LIMIT_MIN) % SH_TUNE_LIMIT_STEP == 0;
}

int sh_tune_supply_line(const char *line, int *limit_w)
{
    int strong = line && line[0] == '1', w = SH_TUNE_LIMIT_MIN;
    if (strong && (sscanf(line + 1, "%d", &w) != 1 || !sh_tune_limit_ok(w)))
        w = SH_TUNE_LIMIT_MIN;
    if (limit_w)
        *limit_w = w;
    return strong;
}

int sh_tune_pout_limit(int pd_limit_w)
{
    (void)pd_limit_w;
    return SH_TUNE_POUT_ABS_MAX;
}

const char *sh_tune_safety(sh_tune_state *st, int tmax, int pout_w, int pout_limit, int mode,
        uint64_t now_ms)
{
    if (!st || !st->active)
        return NULL;
    if (tmax >= SH_TUNE_TMAX_LIMIT)
        return "hottest chip at the limit";
    if (st->unguarded) { /* 0.8.5 (ADR-0034, Libor): only the temperature */
        st->pout_over_ms = 0;
        pout_limit       = 0;
    } else if (st->wide) { /* ADR-0084 */
        if (pout_w >= SH_TUNE_WIDE_HARD)
            return "power at 174 W";
        pout_limit = SH_TUNE_WIDE_W;
    } else if (pout_w >= SH_TUNE_POUT_HARD)
        return "power at 165 W";
    if (pout_limit > 0 && pout_w > pout_limit) {
        if (!st->pout_over_ms)
            st->pout_over_ms = now_ms ? now_ms : 1;
        else if (now_ms - st->pout_over_ms >= SH_TUNE_POUT_HOLD_MS)
            return st->wide ? "power above 172 W for 10 s" : "power above 150 W for 10 s";
    } else {
        st->pout_over_ms = 0;
    }
    if (mode != st->mode)
        return "work mode changed";
    if (!st->persistent && !st->editing && now_ms - st->last_cmd_ms > SH_TUNE_WATCHDOG_MS)
        return "no command from the tuning script for 15 min";
    return NULL;
}

int sh_pover_step(sh_pover_state *s, int pout_w, uint64_t now_ms)
{
    if (!s)
        return 0;
    if (pout_w <= SH_POVER_LIMIT_W) {
        s->since_ms = 0;
        return 0;
    }
    if (!s->since_ms)
        s->since_ms = now_ms ? now_ms : 1;
    uint64_t gone = now_ms > s->since_ms ? now_ms - s->since_ms : 0;
    if (gone >= SH_POVER_HOLD_MS) {
        s->since_ms = 0;
        return -1;
    }
    return (int)((SH_POVER_HOLD_MS - gone + 999) / 1000);
}

int sh_pover_left(long long deadline_ms, long long now_ms)
{
    if (deadline_ms <= 0 || now_ms - deadline_ms >= 10000)
        return 0; /* none, or the restart did not come (the file is old) */
    if (now_ms >= deadline_ms)
        return 1; /* the restart is on its way */
    long long s = (deadline_ms - now_ms + 999) / 1000;
    return s > SH_POVER_HOLD_MS / 1000 ? SH_POVER_HOLD_MS / 1000 : (int)s;
}

int sh_tune_describe_state(const sh_tune_state *st, char *buf, size_t cap)
{
    size_t n;
    if (!buf || !cap)
        return -1;
    if (!st || !st->active) {
        snprintf(buf, cap, "TUNE[off]");
        return 0;
    }
    n = (size_t)snprintf(buf, cap, "TUNE[volt %d freq %d off", st->volt_mv, st->base_mhz);
    for (int i = 0; i < SH_TUNE_CHIPS && n < cap; i++)
        if (st->off[i])
            n += (size_t)snprintf(buf + n, cap - n, " %d:%+d", i + 1, st->off[i]);
    if (n < cap)
        snprintf(buf + n, cap - n, "]");
    return 0;
}

int sh_tune_profile_format(const sh_tune_profile *p, char *buf, size_t cap)
{
    size_t n;
    if (!buf || !cap)
        return -1;
    if (!p || !p->valid) {
        snprintf(buf, cap, "off");
        return 0;
    }
    n = (size_t)snprintf(buf, cap, "%d %d %d ", p->mode, p->volt_mv, p->base_mhz);
    for (int i = 0; i < SH_TUNE_CHIPS && n < cap; i++)
        n += (size_t)snprintf(buf + n, cap - n, i ? ",%d" : "%d", p->off[i]);
    if (p->unguarded && n < cap) /* 0.8.5: without it the text is the one of 0.5.2 */
        n += (size_t)snprintf(buf + n, cap - n, " g0");
    if (p->name[0] && n < cap) {
        char hex[2 * SH_TUNE_NAME_MAX + 1];
        if (sh_tune_name_to_hex(p->name, hex, sizeof hex) != 0)
            return -1;
        n += (size_t)snprintf(buf + n, cap - n, " n=%s", hex);
    }
    if (p->fan && n < cap) /* ADR-0046 */
        n += (size_t)snprintf(buf + n, cap - n, " f%d-%d", p->fan_fixed, p->fan_target);
    return n < cap ? 0 : -1;
}

/* ADR-0046: "f<%>-<degC>": 0 or 25..100, 0 or 70..105 */
static int fan_token(const char *tok, sh_tune_profile *p)
{
    char buf[16], *dash;
    int  f, t;
    if (tok[0] != 'f' || strlen(tok) >= sizeof buf)
        return -1;
    strcpy(buf, tok + 1);
    dash = strchr(buf, '-');
    if (!dash)
        return -1;
    *dash = '\0';
    if (small_int(buf, &f) || small_int(dash + 1, &t) || buf[0] == '+' || dash[1] == '+' ||
            buf[0] == '-' || dash[1] == '-' ||
            (f != SH_FAN_AUTO && (f < SH_FAN_DUTY_MIN || f > SH_FAN_DUTY_MAX)) ||
            (t != SH_FAN_DEFAULT && (t < SH_FAN_T_MIN || t > SH_FAN_T_MAX)))
        return -1;
    p->fan        = 1;
    p->fan_fixed  = f;
    p->fan_target = t;
    return 0;
}

int sh_tune_profile_parse(const char *text, sh_tune_profile *p)
{
    char buf[SH_TUNE_PROFILE_TEXT_CAP], *s, *tok, *offs, *save = NULL;
    int  v[3];
    if (!p)
        return -1;
    memset(p, 0, sizeof *p);
    if (!text || !*text || !strcmp(text, "off"))
        return 0;
    if (strlen(text) >= sizeof buf)
        return -1;
    strcpy(buf, text);
    s = buf;
    for (int i = 0; i < 3; i++) {
        tok = strtok_r(i ? NULL : s, " ", &save);
        if (!tok || small_int(tok, &v[i]))
            return -1;
    }
    offs = strtok_r(NULL, " ", &save);
    if (!offs)
        return -1;
    /* 0.8.5: " g0" / " g1" and " n=<hex>", ADR-0046 " f<%>-<degC>", each at most once */
    int seen_g = 0, seen_n = 0, seen_f = 0;
    while ((tok = strtok_r(NULL, " ", &save)) != NULL) {
        if (!seen_f && tok[0] == 'f' && fan_token(tok, p) == 0) {
            seen_f = 1;
        } else if (!seen_g && (!strcmp(tok, "g0") || !strcmp(tok, "g1"))) {
            seen_g       = 1;
            p->unguarded = tok[1] == '0';
        } else if (!seen_n && !strncmp(tok, "n=", 2) &&
                sh_tune_name_from_hex(tok + 2, p->name, sizeof p->name) == 0) {
            seen_n = 1;
        } else {
            memset(p, 0, sizeof *p);
            return -1;
        }
    }
    int   n     = 0;
    char *save2 = NULL;
    for (char *o = strtok_r(offs, ",", &save2); o; o = strtok_r(NULL, ",", &save2)) {
        int x;
        if (n >= SH_TUNE_CHIPS || small_int(o, &x) || x < -SH_TUNE_OFF_MAX || x > SH_TUNE_OFF_MAX) {
            memset(p, 0, sizeof *p);
            return -1;
        }
        p->off[n++] = (int16_t)x;
    }
    if (n != SH_TUNE_CHIPS || v[0] < 0 || v[0] > 2 ||
            (v[1] && (v[1] < SH_TUNE_VOLT_MIN || v[1] > SH_TUNE_VOLT_MAX)) ||
            (v[2] && (v[2] < SH_TUNE_FREQ_MIN || v[2] > SH_TUNE_FREQ_MAX))) {
        memset(p, 0, sizeof *p);
        return -1;
    }
    p->mode     = v[0];
    p->volt_mv  = v[1];
    p->base_mhz = v[2];
    p->valid    = v[1] || v[2];
    for (int i = 0; i < SH_TUNE_CHIPS; i++)
        p->valid |= p->off[i] != 0;
    return 0;
}

int sh_tune_profile_log(const sh_tune_profile *p, char *buf, size_t cap)
{
    size_t n;
    if (!buf || !cap)
        return -1;
    if (!p || !p->valid) {
        snprintf(buf, cap, "PROFILE[off]");
        return 0;
    }
    n = (size_t)snprintf(buf, cap, "PROFILE[mode %d volt %d freq %d off", p->mode, p->volt_mv,
            p->base_mhz);
    for (int i = 0; i < SH_TUNE_CHIPS && n < cap; i++)
        if (p->off[i])
            n += (size_t)snprintf(buf + n, cap - n, " %d:%+d", i + 1, p->off[i]);
    if (p->unguarded && n < cap)
        n += (size_t)snprintf(buf + n, cap - n, " only-105C");
    if (n < cap)
        snprintf(buf + n, cap - n, "]");
    return 0;
}

int sh_tune_profile_free(const sh_tune_profile *p, int set, int slot)
{
    if (!p->valid || set != SH_TUNE_SET_BOOST || slot)
        return 0;
    for (int i = 0; i < SH_TUNE_CHIPS; i++)
        if (p->off[i])
            return 0; /* saved by hand */
    return 1;
}

int sh_tune_profile_describe(const sh_tune_profile *p, int slot, char *buf, size_t cap)
{
    int n = 0;
    if (!buf || !cap)
        return -1;
    if (!p || !p->valid) {
        snprintf(buf, cap, "PROFILE[off]");
        return 0;
    }
    for (int i = 0; i < SH_TUNE_CHIPS; i++)
        n += p->off[i] != 0;
    char s[8] = "";
    if (slot >= 1 && slot <= SH_TUNE_SLOTS)
        snprintf(s, sizeof s, " s%d", slot);
    snprintf(buf, cap, "PROFILE[mode %d volt %d freq %d n%d%s%s]", p->mode, p->volt_mv, p->base_mhz,
            n, p->unguarded ? " t" : "", s);
    return 0;
}

static int put(char *buf, size_t cap, size_t *o, const char *fmt, ...)
        __attribute__((format(printf, 4, 5)));
static int put(char *buf, size_t cap, size_t *o, const char *fmt, ...)
{
    va_list ap;
    if (*o >= cap)
        return -1;
    va_start(ap, fmt);
    int n = vsnprintf(buf + *o, cap - *o, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= cap - *o)
        return -1;
    *o += (size_t)n;
    return 0;
}

static int put_profile(char *buf, size_t cap, size_t *o, const sh_tune_profile *p)
{
    if (!p || !p->valid)
        return put(buf, cap, o, "null");
    /* 0.8.6: the name may hold " and \\ (any printable character); JSON escapes them */
    char   nm[2 * SH_TUNE_NAME_MAX + 1];
    size_t k = 0;
    if (sh_tune_name_ok(p->name))
        for (const char *c = p->name; *c && k + 2 < sizeof nm; c++) {
            if (*c == '"' || *c == '\\')
                nm[k++] = '\\';
            nm[k++] = *c;
        }
    nm[k] = '\0';
    if (put(buf, cap, o, "{\"name\":\"%s\",\"t\":%d,\"mode\":%d,\"v\":%d,\"f\":%d,\"off\":[", nm,
                p->unguarded ? 1 : 0, p->mode, p->volt_mv, p->base_mhz))
        return -1;
    for (int i = 0; i < SH_TUNE_CHIPS; i++)
        if (put(buf, cap, o, i ? ",%d" : "%d", p->off[i]))
            return -1;
    if (p->fan) /* ADR-0046 */
        return put(buf, cap, o, "],\"fan\":[%d,%d]}", p->fan_fixed, p->fan_target);
    return put(buf, cap, o, "]}");
}

int sh_tune_profiles_json(const sh_tune_profile *slots, int active, int edit,
        const sh_tune_profile *boost, const sh_tune_profile *sets, const int *acts, int run,
        int eset, char *buf, size_t cap)
{
    size_t o = 0;
    if (!buf || !cap)
        return -1;
    buf[0] = '\0';
    if (put(buf, cap, &o, "{\"active\":%d,\"edit\":%d,\"boost\":", active, edit) ||
            put_profile(buf, cap, &o, boost) || put(buf, cap, &o, ",\"slots\":["))
        return -1;
    for (int i = 0; i < SH_TUNE_SLOTS; i++)
        if ((i && put(buf, cap, &o, ",")) || put_profile(buf, cap, &o, slots ? &slots[i] : NULL))
            return -1;
    if (put(buf, cap, &o, "]"))
        return -1;
    if (sets && acts) { /* ADR-0046 */
        if (put(buf, cap, &o, ",\"run\":%d,\"eset\":%d,\"sets\":[", run, eset))
            return -1;
        for (int k = 0; k < SH_TUNE_SET_BOOST; k++) {
            if (put(buf, cap, &o, "%s{\"active\":%d,\"slots\":[", k ? "," : "", acts[k]))
                return -1;
            for (int i = 0; i < SH_TUNE_SLOTS; i++)
                if ((i && put(buf, cap, &o, ",")) ||
                        put_profile(buf, cap, &o, &sets[k * SH_TUNE_SLOTS + i]))
                    return -1;
            if (put(buf, cap, &o, "]}"))
                return -1;
        }
        if (put(buf, cap, &o, "]"))
            return -1;
    }
    return put(buf, cap, &o, "}\n");
}

int sh_tune_set_of(int mode, int boost)
{
    if (mode == 0 || mode == 1)
        return mode;
    if (mode == 2)
        return boost ? SH_TUNE_SET_BOOST : 2;
    return -1;
}

int sh_tune_set_mode(int set)
{
    return set == SH_TUNE_SET_BOOST ? 2 : set;
}

int sh_tune_read_join(const char *const *parts, size_t n, char *buf, size_t cap)
{
    size_t o = 0;
    if (!buf || !cap)
        return -1;
    buf[0] = '\0';
    for (size_t i = 0; parts && i < n; i++) {
        size_t l = parts[i] ? strlen(parts[i]) : 0;
        if (!l || o + l >= cap)
            continue; /* never a cut part */
        memcpy(buf + o, parts[i], l + 1);
        o += l;
    }
    return 0;
}

int sh_tune_stamp_format(const sh_tune_stamp *st, char *buf, size_t cap)
{
    if (!st || !buf || !cap)
        return -1;
    int n = snprintf(buf, cap, "r=%s m=%d why=%s\n", st->id, st->mark, st->why);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

int sh_tune_stamp_parse(const char *line, sh_tune_stamp *st)
{
    if (!line || !st)
        return -1;
    memset(st, 0, sizeof *st);
    if (sscanf(line, "r=%31s m=%d", st->id, &st->mark) != 2)
        return -1;
    const char *w = strstr(line, " why=");
    if (!w)
        return -1;
    w += 5;
    size_t n = strcspn(w, "\r\n");
    if (n >= sizeof st->why)
        n = sizeof st->why - 1;
    memcpy(st->why, w, n);
    st->why[n] = '\0';
    return 0;
}

int sh_tune_guard_step(sh_tune_guard *g, int pout_w, int pout_limit, int low, int ramping,
        uint64_t now_ms)
{
    /* whole watts: "149 and more" is over 148.4 W, "147 and less" is 147.4 W at most */
    return sh_tune_guard_step_at(g, pout_w < 0 ? -1 : pout_w * 10,
            pout_limit > 0 ? pout_limit * 10 + 4 : 0, low, ramping, now_ms,
            SH_TUNE_GUARD_W * 10 - 6, SH_TUNE_GUARD_UP_W * 10 + 4);
}

/* krok 232, ADR-0099: power in 0.1 W, judged by the average of SH_TUNE_GUARD_MS */
int sh_tune_guard_step_at(sh_tune_guard *g, int pout_x10, int limit_x10, int low, int ramping,
        uint64_t now_ms, int over_x10, int up_x10)
{
    uint64_t t = now_ms ? now_ms : 1;
    if (!g)
        return 0;
    int far = g->low_max;
    if (pout_x10 < 0) { /* no reading: never act on nothing */
        memset(g, 0, sizeof *g);
        g->low_max = far;
        return 0;
    }
    int room = (far ? far : SH_TUNE_LOW_MAX) - low;
    if (limit_x10 > 0 && pout_x10 > limit_x10) {
        if (!g->hot_ms)
            g->hot_ms = t;
        else if (t - g->hot_ms >= SH_TUNE_GUARD_HOT_MS && room > 0) {
            /* the next one comes SH_TUNE_GUARD_HOT_NEXT later if it is still over */
            g->hot_ms = t - (SH_TUNE_GUARD_HOT_MS - SH_TUNE_GUARD_HOT_NEXT);
            g->win_ms = g->under_ms = 0;
            g->sum_x10              = 0;
            g->n                    = 0;
            return room < SH_TUNE_GUARD_HOT_STEP ? room : SH_TUNE_GUARD_HOT_STEP;
        }
    } else {
        g->hot_ms = 0;
    }
    if (!g->win_ms)
        g->win_ms = t;
    g->sum_x10 += pout_x10;
    g->n++;
    if (ramping)
        g->under_ms = 0;
    if (t - g->win_ms < SH_TUNE_GUARD_MS)
        return 0;
    long     avg   = g->sum_x10 / g->n;
    uint64_t began = g->win_ms;
    g->win_ms      = 0;
    g->sum_x10     = 0;
    g->n           = 0;
    if (avg > over_x10) {
        g->under_ms = 0;
        if (room <= 0)
            return 0;
        return room < SH_TUNE_GUARD_STEP ? room : SH_TUNE_GUARD_STEP;
    }
    if (avg > up_x10 || low <= 0 || ramping) {
        g->under_ms = 0;
        return 0;
    }
    if (!g->under_ms)
        g->under_ms = began;
    if (t - g->under_ms < SH_TUNE_GUARD_UP_MS)
        return 0;
    g->under_ms = t;
    return -(low < SH_TUNE_GUARD_STEP ? low : SH_TUNE_GUARD_STEP);
}

int sh_tune_guard_format(int low, long long wait_unix, int st, char *buf, size_t cap)
{
    if (!buf || !cap)
        return -1;
    int n = snprintf(buf, cap, "low=%d wait=%lld st=%d\n", low, wait_unix, st);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

int sh_tune_guard_parse(const char *line, int *low, long long *wait_unix, int *stp)
{
    int       l, st;
    long long w;
    if (!line || sscanf(line, "low=%d wait=%lld st=%d", &l, &w, &st) != 3 || l < 0 ||
            l > SH_TUNE_LOW_FAR || w < 0 || st < SH_TUNE_GST_RUN || st > SH_TUNE_GST_RAMP)
        return -1;
    if (low)
        *low = l;
    if (wait_unix)
        *wait_unix = w;
    if (stp)
        *stp = st;
    return 0;
}

int sh_tune_guard_describe(int low, long long wait_unix, int st, long long now_unix, char *buf,
        size_t cap)
{
    if (!buf || !cap)
        return -1;
    buf[0] = '\0';
    if (st == SH_TUNE_GST_STOP)
        snprintf(buf, cap, " LOW[%d stop]", low);
    else if (st == SH_TUNE_GST_RAMP)
        snprintf(buf, cap, " LOW[%d ramp]", low);
    else if (wait_unix > now_unix)
        snprintf(buf, cap, " LOW[%d wait %lld %lld]", low, (wait_unix - now_unix + 59) / 60,
                wait_unix - now_unix); /* 0.8.16 krok 85: the seconds for a live countdown */
    else if (low > 0)
        snprintf(buf, cap, " LOW[%d]", low);
    return 0;
}

/* ---- ADR-0051: the profile that runs / a stored "Laděný" -------------------- */
static int offs_put(const int16_t *off, char *buf, size_t cap, size_t *n)
{
    for (int i = 0; i < SH_TUNE_CHIPS; i++) {
        int k = snprintf(buf + *n, cap - *n, "%c%d", i ? ',' : ' ', off[i]);
        if (k < 0 || (size_t)k >= cap - *n)
            return -1;
        *n += (size_t)k;
    }
    return 0;
}

static int offs_get(const char **s, int16_t *off)
{
    for (int i = 0; i < SH_TUNE_CHIPS; i++) {
        int v, used = 0;
        if (sscanf(*s, i ? ",%d%n" : " %d%n", &v, &used) != 1 || v < -SH_TUNE_OFF_MAX ||
                v > SH_TUNE_OFF_MAX)
            return -1;
        off[i] = (int16_t)v;
        *s += used;
    }
    return 0;
}

int sh_tune_run_format(const sh_tune_run *r, char *buf, size_t cap)
{
    if (!r || !r->valid) {
        int k = snprintf(buf, cap, "none");
        return k > 0 && (size_t)k < cap ? 0 : -1;
    }
    int k = snprintf(buf, cap, "%d %d %d %d %d", r->set, r->slot, r->on, r->volt_mv, r->base_mhz);
    if (k < 0 || (size_t)k >= cap)
        return -1;
    size_t n = (size_t)k;
    if (offs_put(r->parent, buf, cap, &n) || offs_put(r->off, buf, cap, &n))
        return -1;
    if (r->rail && r->rail != r->volt_mv) { /* ADR-0064 */
        k = snprintf(buf + n, cap - n, " %d", r->rail);
        if (k < 0 || (size_t)k >= cap - n)
            return -1;
    }
    return 0;
}

int sh_tune_run_parse(const char *text, sh_tune_run *r)
{
    int used = 0;
    memset(r, 0, sizeof *r);
    if (!text || !*text || !strncmp(text, "none", 4) || !strncmp(text, "off", 3))
        return 0;
    if (sscanf(text, "%d %d %d %d %d%n", &r->set, &r->slot, &r->on, &r->volt_mv, &r->base_mhz,
                &used) != 5 ||
            r->set < 0 || r->set >= SH_TUNE_SETS || r->slot < 0 || r->slot > SH_TUNE_SLOTS)
        goto bad;
    const char *s = text + used;
    if (offs_get(&s, r->parent) || offs_get(&s, r->off))
        goto bad;
    r->rail = (int16_t)r->volt_mv; /* ADR-0064: a rail of its own follows */
    if (sscanf(s, " %d", &used) == 1) {
        if (used < SH_TUNE_VOLT_MIN || used > SH_TUNE_VOLT_MAX)
            goto bad;
        r->rail = (int16_t)used;
    }
    r->valid = 1;
    return 0;
bad:
    memset(r, 0, sizeof *r);
    return -1;
}

int sh_tune_run_same(const sh_tune_run *a, const sh_tune_run *b)
{
    return a->valid && b->valid && a->set == b->set && a->slot == b->slot &&
            a->volt_mv == b->volt_mv && a->base_mhz == b->base_mhz &&
            !memcmp(a->parent, b->parent, sizeof a->parent);
}

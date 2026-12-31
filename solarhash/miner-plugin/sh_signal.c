// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – messages to Signal, pure logic (krok 242,
 * ADR-0103). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Zprávy na Signal: nastavení, příkaz, kdy zprávu poslat, texty a adresa pro CallMeBot.
 */
#include "sh_signal.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static const char *const g_kind[SH_SIG_KINDS] = { "heat", "stop", "chips", "pool", "guard", "boot",
    "block", "err" };

void sh_signal_default(sh_signal_cfg *c)
{
    memset(c, 0, sizeof *c);
    c->ev  = SH_SIG_DEFAULT;
    c->end = 1;
}

/* +<8..15 digits> or a UUID */
static int to_ok(const char *t)
{
    size_t n = strlen(t);
    if (*t == '+')
        return n >= 9 && n <= 16 && strspn(t + 1, "0123456789") == n - 1;
    if (n != 36)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (i == 8 || i == 13 || i == 18 || i == 23 ? t[i] != '-' : !isxdigit((unsigned char)t[i]))
            return 0;
    return 1;
}

static int key_ok(const char *k)
{
    size_t n = strlen(k);
    if (n < 3 || n > 32)
        return 0;
    for (; *k; k++)
        if (!isalnum((unsigned char)*k))
            return 0;
    return 1;
}

static int name_ok(const char *s)
{
    if (strlen(s) > 16)
        return 0;
    for (; *s; s++)
        if (!isalnum((unsigned char)*s) && !strchr(" ._-", *s))
            return 0;
    return 1;
}

int sh_signal_parse(const char *line, sh_signal_cfg *c)
{
    sh_signal_cfg n;
    int           at = 0;
    sh_signal_default(c);
    memset(&n, 0, sizeof n);
    if (!line ||
            sscanf(line, "on=%d ev=%x end=%d en=%d to=%39s key=%32s name=%n", &n.on, &n.ev, &n.end,
                    &n.en, n.to, n.key, &at) != 6 ||
            !at)
        return -1;
    size_t l = strcspn(line + at, "\r\n");
    if (l >= sizeof n.name)
        return -1;
    memcpy(n.name, line + at, l);
    if (!to_ok(n.to) || !key_ok(n.key) || !name_ok(n.name))
        return -1;
    n.on  = !!n.on;
    n.end = !!n.end;
    n.en  = !!n.en;
    n.ev &= (1u << SH_SIG_KINDS) - 1u;
    *c = n;
    return 0;
}

int sh_signal_line(const sh_signal_cfg *c, char *buf, size_t cap)
{
    int n = snprintf(buf, cap, "on=%d ev=%x end=%d en=%d to=%s key=%s name=%s\n", c->on, c->ev,
            c->end, c->en, c->to, c->key, c->name);
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

static int hexval(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* hex up to the next '-' or the end; NULL bad, else what follows it */
static const char *unhex(const char *h, char *out, size_t cap)
{
    size_t n = 0;
    while (*h && *h != '-') {
        int a = hexval(h[0]), b = a < 0 ? -1 : hexval(h[1]);
        if (b < 0 || n + 1 >= cap || !(a * 16 + b))
            return NULL;
        out[n++] = (char)(a * 16 + b);
        h += 2;
    }
    out[n] = '\0';
    return h;
}

int sh_signal_args(const char *args, sh_signal_cfg *n, int *ev)
{
    static const char *const word[] = { "on", "off", "test", "del", "end-on", "end-off" };
    if (!args || !*args)
        return SH_SIG_OP_READ;
    for (int i = 0; i < 6; i++)
        if (!strcmp(args, word[i]))
            return SH_SIG_OP_ON + i;
    for (int i = 0; i < SH_SIG_KINDS; i++) {
        size_t l = strlen(g_kind[i]);
        if (!strncmp(args, g_kind[i], l) && args[l] == '-') {
            if (ev)
                *ev = i;
            return !strcmp(args + l, "-on")     ? SH_SIG_OP_EV_ON
                    : !strcmp(args + l, "-off") ? SH_SIG_OP_EV_OFF
                                                : -1;
        }
    }
    if (!n || (strncmp(args, "set-cs-", 7) && strncmp(args, "set-en-", 7)))
        return -1;
    sh_signal_default(n);
    n->en         = args[4] == 'e';
    const char *p = unhex(args + 7, n->to, sizeof n->to);
    if (!p || *p++ != '-' || !(p = unhex(p, n->key, sizeof n->key)) || *p++ != '-' ||
            !(p = unhex(p, n->name, sizeof n->name)) || *p)
        return -1;
    if ((n->to[0] && !to_ok(n->to)) || (n->key[0] && !key_ok(n->key)) || !name_ok(n->name))
        return -1;
    return SH_SIG_OP_SET;
}

int sh_signal_step(sh_signal_one *o, int lit, uint32_t delay_ms, uint64_t now_ms)
{
    uint64_t now = now_ms ? now_ms : 1;
    if (lit) {
        o->off = 0;
        if (!o->since)
            o->since = now;
        if (o->told || now - o->since < delay_ms || (o->sent && now - o->sent < SH_SIG_AGAIN_MS))
            return 0;
        o->told = 1;
        o->sent = now;
        return 1;
    }
    o->since = 0;
    if (!o->told)
        return 0;
    if (!o->off)
        o->off = now;
    if (now - o->off < SH_SIG_CLEAR_MS)
        return 0;
    o->told = 0;
    o->off  = 0;
    return 2;
}

int sh_signal_text(int kind, int over, int v, int en, char *buf, size_t cap)
{
    static const char *const began[SH_SIG_KINDS][2] = {
        { "🔴 Přehřátí: nejteplejší čip má %d °C", "🔴 Overheating: the hottest chip has %d °C" },
        { "🔴 Těžba stojí", "🔴 The mining stands still" },
        { "🔴 Z 12 čipů počítá jen %d", "🔴 Only %d of 12 chips work" },
        { "🔴 Pool neodpovídá", "🔴 The pool does not answer" },
        { NULL, NULL }, /* guard[] */
        { "🟡 Nano znovu běží po výpadku proudu nebo pádu",
                "🟡 The Nano runs again after a power cut or a crash" },
        { "🎉 NALEZEN BLOK!", "🎉 BLOCK FOUND!" },
        { "🟡 Čip %d má moc chyb (přes 2,5 %%)",
                "🟡 Chip %d gives many bad results (over 2.5 %%)" },
    };
    static const char *const ended[SH_SIG_KINDS][2] = {
        { "🟢 Teplota je zase v pořádku", "🟢 The temperature is fine again" },
        { "🟢 Těžba zase běží", "🟢 Mining again" },
        { "🟢 Počítá zase všech 12 čipů", "🟢 All 12 chips work again" },
        { "🟢 Pool zase odpovídá", "🟢 The pool answers again" },
        { "🟢 Profil zase běží", "🟢 The profile runs again" },
        { NULL, NULL },
        { NULL, NULL },
        { "🟢 Chyby čipů jsou zase v pořádku", "🟢 The results of the chips are fine again" },
    };
    static const char *const guard[3][2] = {
        { "🔴 Příkon byl nad pojistkou, Boost je dočasně vypnutý",
                "🔴 The power was over the fuse, the Boost is off for now" },
        { "🔴 Profil stojí: čip měl třikrát 105 °C",
                "🔴 The profile stopped: a chip had 105 °C three times" },
        { "🔴 Nano se restartovalo: příkon byl 30 s nad 155 W",
                "🔴 The Nano restarted: the power was over 155 W for 30 s" },
    };
    if (kind < 0 || kind >= SH_SIG_KINDS || (kind == SH_SIG_GUARD && !over && (v < 1 || v > 3)))
        return -1;
    const char *f = kind == SH_SIG_GUARD && !over ? guard[v - 1][en ? 1 : 0]
                                                  : (over ? ended : began)[kind][en ? 1 : 0];
    if (!f)
        return -1;
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
    int n = snprintf(buf, cap, f, v); /* f is from the tables above */
#pragma GCC diagnostic pop
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

static int put(char *buf, size_t cap, size_t *n, const char *s)
{
    for (; *s; s++) {
        unsigned char c     = (unsigned char)*s;
        int           plain = isalnum(c) || strchr("-_.~", c);
        if (*n + (plain ? 1 : 3) >= cap)
            return -1;
        if (plain)
            buf[(*n)++] = (char)c;
        else
            *n += (size_t)snprintf(buf + *n, cap - *n, "%%%02X", c);
    }
    buf[*n] = '\0';
    return 0;
}

int sh_signal_url(const sh_signal_cfg *c, const char *text, char *buf, size_t cap)
{
    int    h = snprintf(buf, cap, "/signal/send.php?phone=");
    size_t n = (size_t)h;
    if (h <= 0 || n >= cap || put(buf, cap, &n, c->to) != 0)
        return -1;
    h = snprintf(buf + n, cap - n, "&apikey=%s&text=", c->key);
    if (h <= 0 || (size_t)h >= cap - n)
        return -1;
    n += (size_t)h;
    return put(buf, cap, &n, text);
}

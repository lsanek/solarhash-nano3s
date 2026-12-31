/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – messages to Signal (krok 242, ADR-0103).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Zprávy na Signal: co se stalo, si uživatel vybere; posílá je služba CallMeBot jeho klíčem.
 *
 *   ascset 0,sh-signal            "SIGNAL[on] TO[488] EV[7f] END[1] LAST[ok 1798000000] NAME[..]"
 *   ascset 0,sh-signal,set-<cs|en>-<hex to>-<hex key>-<hex name>   saved, on, a test message goes
 *                                 (an empty to or key keeps the saved one)
 *   ascset 0,sh-signal,on|off|test|del|end-on|end-off|<kind>-on|<kind>-off
 * The read shows the last three characters of the number and never the key.
 */
#ifndef SH_SIGNAL_H
#define SH_SIGNAL_H

#include <stddef.h>
#include <stdint.h>

#ifndef SH_SIGNAL_FILE
#define SH_SIGNAL_FILE "/data/userconfig/sh_signal"
#endif
#ifndef SH_SIGNAL_BOOT_FILE
#define SH_SIGNAL_BOOT_FILE "/tmp/sh_signal_boot" /* RAM: the start of this run was looked at */
#endif
#ifndef SH_SIGNAL_THREAD
#define SH_SIGNAL_THREAD 1 /* 0: the tests call sh_signal_pump themselves */
#endif
#define SH_SIGNAL_HOST "signal.callmebot.com"

/* what can be sent; the order is the bit of EV[] */
enum {
    SH_SIG_HEAT = 0, /* a chip at 105 degC */
    SH_SIG_STOP,     /* the mining stands (not the user's standby) */
    SH_SIG_CHIPS,    /* fewer than 12 chips work */
    SH_SIG_POOL,     /* no pool answers */
    SH_SIG_GUARD,    /* v: 1 the power fuse, 2 a chip had 105 degC three times, 3 a restart */
    SH_SIG_BOOT,     /* the Nano runs again after a power cut or a crash */
    SH_SIG_BLOCK,    /* a block */
    SH_SIG_ERR,      /* a chip over the errors */
    SH_SIG_KINDS
};
#define SH_SIG_DEFAULT ((1u << SH_SIG_KINDS) - 1u - (1u << SH_SIG_ERR)) /* all but the errors */

#define SH_SIG_CLEAR_MS 60000u   /* gone this long = over */
#define SH_SIG_AGAIN_MS 1800000u /* the same trouble again at the earliest */
#define SH_SIG_QUEUE    12
#define SH_SIG_LINE     160
#define SH_SIG_OLD_MS   43200000u /* no connection for 12 h: no longer news */

typedef struct {
    int      on, end, en; /* end: also that it is over; en: in English */
    unsigned ev;
    char     to[40];  /* +<country><number> or a Signal UUID */
    char     key[33]; /* of the user, from CallMeBot */
    char     name[17];
} sh_signal_cfg;

typedef struct {
    uint64_t since, off, sent;
    int      told;
} sh_signal_one;

enum {
    SH_SIG_OP_READ = 0,
    SH_SIG_OP_SET,
    SH_SIG_OP_ON,
    SH_SIG_OP_OFF,
    SH_SIG_OP_TEST,
    SH_SIG_OP_DEL,
    SH_SIG_OP_END_ON,
    SH_SIG_OP_END_OFF,
    SH_SIG_OP_EV_ON, /* *ev the kind */
    SH_SIG_OP_EV_OFF
};

/* ---- pure ---- */
void sh_signal_default(sh_signal_cfg *c);
int  sh_signal_parse(const char *line, sh_signal_cfg *c); /* the file; 0, -1 = defaults */
int  sh_signal_line(const sh_signal_cfg *c, char *buf, size_t cap);
/* SET puts what came into n (empty = not given); -1 not a command or a bad value */
int sh_signal_args(const char *args, sh_signal_cfg *n, int *ev);
/* one trouble: 1 = say it began, 2 = say it is over, 0 = nothing */
int sh_signal_step(sh_signal_one *o, int lit, uint32_t delay_ms, uint64_t now_ms);
/* a line of a message without its time; over: 1 = that it ended; v: degC, chips or the chip */
int sh_signal_text(int kind, int over, int v, int en, char *buf, size_t cap);
int sh_signal_url(const sh_signal_cfg *c, const char *text, char *buf, size_t cap);

/* ---- core_miner ---- */
struct sh_diary_look;
void sh_signal_look(const struct sh_diary_look *l, uint64_t now_ms); /* the light thread, 2 s */
/* sends what waits and is due: 1 sent, 0 nothing to do, -1 not sent (stays or is given up) */
int  sh_signal_pump(uint64_t now_ms);
void sh_signal_reset(void); /* host tests */

#endif /* SH_SIGNAL_H */

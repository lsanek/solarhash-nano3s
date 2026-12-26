/* SPDX-License-Identifier: Elastic-2.0 */
/*
 * SolarHash firmware plugin for the Avalon Nano 3S – sounds (0.8.18, krok 91, ADR-0049).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Zvuky bzučáku: trefený blok, VÝSTRAHA, POZOR (jednou, když vzniknou), odpočet 155 W
 *     (pípá celou dobu), ticho ve stejných hodinách jako zhasnuté světlo, vše jde vypnout.
 *
 * Libor 19. 12. 16:2x: sounds for a block, VÝSTRAHA, the 155 W countdown and POZOR, every one
 * can be switched off; quiet in the same hours as the light's dark hours ("ticho je ticho": no
 * exception); an alert beeps once when it appears. core_miner (sh_light_core.c) counts the new
 * alert keys and the blocks and writes SH_SOUND_FILE; mm_miner plays the patterns from the LED
 * thread (sh_light_frame, every 20 ms) on Canaan's buzzer (beep_dev.c, SND_BELL on / off, the
 * volume of Canaan's [audio] setting).
 *   ascset 0,sh-sound                       read: SOUND[on blk warn pov caut] or SOUND[off ...]
 *   ascset 0,sh-sound,on|off                all sounds
 *   ascset 0,sh-sound,<blk|warn|pov|caut>-<on|off>
 *   ascset 0,sh-sound,test-<blk|warn|pov|caut>  play it once now (also in the quiet hours)
 */
#ifndef SH_SOUND_H
#define SH_SOUND_H

#include <stddef.h>
#include <stdint.h>

#ifndef SH_SOUND_CFG_FILE
#define SH_SOUND_CFG_FILE "/data/userconfig/sh_sound"
#endif
#ifndef SH_SOUND_FILE
#define SH_SOUND_FILE "/tmp/sh_sound" /* core_miner -> mm_miner */
#endif

/* 0.8.20 krok 100 (Libor 19. 12. 18:22–18:32): a sound for every change he makes – a tick for a
 * change, a double tick up for a save, a tick and a lower tone when the Nano refuses it; the
 * samples C:\Nano\zvuky3\B1–B5 (about 1000 Hz, "nižší tón, ne tak pisklavý") */
enum {
    SH_SOUND_BLK   = 0,
    SH_SOUND_WARN  = 1,
    SH_SOUND_POV   = 2,
    SH_SOUND_CAUT  = 3,
    SH_SOUND_CHG   = 4, /* a change made (one switch "chg" for these three) */
    SH_SOUND_SAVE  = 5, /* ... saved */
    SH_SOUND_REJ   = 6, /* ... refused */
    SH_SOUND_KINDS = 7
};
#define SH_SOUND_CFG_KINDS 5 /* blk warn pov caut chg: the ones with a switch */

typedef struct sh_sound_cfg {
    int on;                 /* all sounds */
    int ev[SH_SOUND_KINDS]; /* each one (save and rej follow chg) */
    int bell;               /* krok 100: only Canaan's on / off beep (SND_BELL), no tones;
                             * krok 104: the default (Libor 19. 12. 19:24: the tones of 0.8.20 made
                             * no sound – OUT[tone 1]: SND_TONE taken by the driver, not played) */
} sh_sound_cfg;

/* krok 100: what mm_miner really played, for the web (ZKUSIT shows it): "tone 12" */
#ifndef SH_SOUND_OUT_FILE
#define SH_SOUND_OUT_FILE "/tmp/sh_sound_out"
#endif

/* what core_miner tells mm_miner */
typedef struct sh_sound_msg {
    sh_sound_cfg cfg;
    int          quiet;             /* the light's dark hours now */
    unsigned     n[SH_SOUND_KINDS]; /* events so far (pov unused) */
    unsigned     test;              /* test requests so far ... */
    int          test_kind;         /* ... of this kind (SH_SOUND_TEST_HZ: a pitch) */
    int          test_hz;           /* krok 106: the pitch of a SH_SOUND_TEST_HZ test */
    long long    t;                 /* unix s of the write */
} sh_sound_msg;

void        sh_sound_cfg_default(sh_sound_cfg *c);                 /* all on */
int         sh_sound_cfg_parse(const char *text, sh_sound_cfg *c); /* 0 ok, else defaults */
int         sh_sound_cfg_line(const sh_sound_cfg *c, char *buf, size_t cap);
const char *sh_sound_kind_name(int kind); /* "blk", "warn", "pov", "caut", "chg", "save", "rej" */
int         sh_sound_kind_on(const sh_sound_cfg *c, int kind); /* save, rej: the chg switch */

int sh_sound_msg_line(const sh_sound_msg *m, char *buf, size_t cap);
int sh_sound_msg_parse(const char *line, sh_sound_msg *m);

/* buzzer on (1) or off (0) at ms since the start of a kind's pattern; -1 = the pattern is over.
 * SH_SOUND_POV is one beat (one beep a second, repeated while the countdown runs) */
int sh_sound_level(int kind, uint64_t ms);
#define SH_SOUND_POV_PERIOD_MS 2000 /* 0.8.19: a tick every 2 s */
#define SH_SOUND_HZ            2000 /* krok 108: the low tone Libor picked on his Nano (2 kHz) */
#define SH_SOUND_HZ_HI         3000 /* krok 108: ... and the high one (3 kHz) */
/* 0.8.19 krok 94: the tone in Hz at ms (the buzzer plays it with SND_TONE), 0 = silent, -1 = over;
 * the same length as sh_sound_level, which a buzzer without SND_TONE plays (on / off). Since
 * krok 94 only a short low tick for VÝSTRAHA and the 155 W countdown (Libor 19. 12. 17:16) */
int sh_sound_tone(int kind, uint64_t ms);

/* the command: 0 ok (what = SH_SOUND_OP_*), -1 not understood */
enum { SH_SOUND_OP_READ = 0, SH_SOUND_OP_SET = 1, SH_SOUND_OP_TEST = 2 };
int sh_sound_args(const char *args, sh_sound_cfg *c, int *test_kind);

/* 0.8.22 krok 106 (Libor 19. 12. 20:39, volba 2): find the pitches this piezo really plays –
 * "hz-<2000..9000>" plays SH_SOUND_TEST_HZ_MS of that tone (SND_TONE, also in the beep mode and
 * the quiet hours). The beep of Canaan is 8000 Hz (device tree beeper-hz); 700–1250 Hz stayed
 * silent in 0.8.19/0.8.20. Returns the Hz or -1. */
#define SH_SOUND_TEST_HZ    99
#define SH_SOUND_TEST_HZ_MS 400
#define SH_SOUND_HZ_MIN     2000
#define SH_SOUND_HZ_MAX     9000
int sh_sound_hz_arg(const char *args);
/* "SOUND[on blk warn pov caut chg] BUZ[tone]", "SOUND[off blk] BUZ[bell]" (master off, the events
 * that are on; BUZ = tones or only Canaan's beep) */
int sh_sound_describe(const sh_sound_cfg *c, char *buf, size_t cap);

/* mm_miner (sh_sound_mm.c), from the LED thread: plays what core_miner asked for */
void sh_sound_step(uint64_t now_ms, int pover);
void sh_sound_mm_reset(void);

/* krok 100, core_miner (sh_light_core.c): the result of an ascset the user sent (called by
 * Canaan's mc_api_setter.c): a read nothing; refused = rej, a save = save, else chg; at once */
void sh_api_set_done(const char *subcmd, const char *args, int reads, int result);

#endif /* SH_SOUND_H */

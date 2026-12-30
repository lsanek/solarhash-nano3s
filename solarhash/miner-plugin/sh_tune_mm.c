// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin for the Avalon Nano 3S (Canaan SDK API_PLUGIN).
 * Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Ladění v mm_miner: nastaví napětí a frekvenci, hlídá pojistky a vrací tovární stav.
 *
 * Změna I – the mm_miner side of sh-tune (ADR-0012).
 *   sh_tune_route()   control op from core_miner: apply volt / freq / chip offset / off.
 *   sh_tune_tick()    every V/F tick: safety (TMax, power over 150 W, work
 *                     mode, watchdog) -> off.
 *   sh_tune_respawn() asic_miner restarted: chip offsets and the freq hold are gone in
 *                     the SDK anyway -> everything back to the factory behaviour.
 * 0.5.2 profile: "save" stores the current tuning in systemcfg.ini [solarhash]
 * tune_profile; after every start (and asic_miner restart) the tick applies it again
 * once the stored work mode runs and has been mining for SH_TUNE_APPLY_DELAY_MS. A
 * profile has no watchdog; a safety trip suspends it until the next start or "save".
 * SDK entry points only: mm_vf_set_volt_tune(), mm_vf_set_volt(), mm_vf_hold_freq(), mm_vf_snapshot(),
 * cali_resolve(), mm_telem_get(), osif_ipc_send(MSG_ASIC_VF_CHIP) (asic_miner patch).
 * Nothing is stored: after a restart the Nano runs exactly as from Canaan.
 * 0.7.1 (ADR-0016): SH_TUNE_STAMP_FILE tells core_miner (Boost autotest) about every return
 * to factory and answers "mark-<n>".
 * 0.7.11 (ADR-0028): the profile is applied at the rail it finds and raised in SH_TUNE_RAMP_MV
 * steps; while it runs, a guard lowers its frequency before the 150 W fuse would trip (and
 * raises it again when there is room); a power or temperature trip brings it back after
 * SH_TUNE_RETRY_MS, SH_TUNE_TRIP_STEP lower, at most SH_TUNE_LOW_MAX under the stored point.
 * SH_TUNE_GUARD_FILE tells core_miner (sh-tune read) how far down it runs.
 * 0.8.5 Ruční Boost (ADR-0034): five named slots (tune_prof_1..5, tune_active); slot-store saves
 * the tuning as it runs and makes it the Boost, slot-use / slot-edit / slot-name / slot-drop; a
 * profile or manual tuning marked "only 105 degC" (unguarded) has no power guard and no power
 * fuse; a temperature trip of such a profile brings it back unchanged after SH_TUNE_RETRY_MS, at
 * most SH_TUNE_UNGUARDED_TRIPS times. volt-<mV> more than a step up goes in rail steps.
 * SH_TUNE_PROFILES_FILE is the list for the page.
 * ADR-0046 (Libor 17. 12.): profiles by mode – Low, Mid, High and Boost each have their own
 * places and active profile (sh_tune_set_of()); a switch gives the factory behaviour back and
 * the new mode's own profile (or none) follows. g_rprof is the profile that runs, from g_run_set.
 */
#include "ctrl_cmds.h"
#include "sh_health.h"
#include "sh_bbox.h"
#include "sh_lic.h"
#include "sh_src.h"
#include "sh_tune.h"

#include "board_desc.h"
#include "cali.h"
#include "mc_paths.h"
#include "miner_ipc.h"
#include "mm_cfgstore.h"
#include "mm_internal.h"
#include "mm_telem.h"
#include "mm_vf.h"
#include "osif.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "sh_log.h" /* krok 231: kept in the black box too */

int sh_fan_duty_pct(void) __attribute__((weak)); /* sh_fan_mm.c */

#define SH_SECT "solarhash"

static pthread_mutex_t g_tl = PTHREAD_MUTEX_INITIALIZER;
static sh_tune_state   g_ts;
static sh_tune_profile g_prof;         /* stored profile (RAM copy) */
static int             g_prof_loaded;  /* g_prof read from systemcfg.ini */
static int             g_prof_suspend; /* a safety trip: not again until restart / save */
static uint64_t        g_work_since;   /* tick time the stored mode has been mining since */
static int             g_boost = 1;    /* 0.6.0: use the stored profile (tune_boost) */
static sh_tune_stamp   g_stamp;        /* 0.7.1: see SH_TUNE_STAMP_FILE */
static unsigned        g_reverts;
static uint64_t g_start_ms;   /* 0.7.1: with the pid, tells this mm_miner from a restarted one */
static uint64_t g_cool_until; /* 0.7.1: settings refused until then (SH_TUNE_COOLDOWN_MS) */
/* 0.7.11 (ADR-0028) */
static int      g_low;      /* MHz the profile runs under its stored frequency */
static int           g_w_x10 = -1; /* krok 232: the power now, 0.1 W, -1 no reading */
static uint64_t g_retry_at; /* after a trip: the profile again from then, 0 = no wait */
static int      g_ramp_to;  /* rail the profile is being raised to, 0 = not ramping */
static int      g_framp;    /* 0.8.15: the PLL base still goes up in steps ... */
static int      g_framp_to; /* ... to this one */
static uint64_t g_framp_next;
static uint64_t g_ramp_next;
static uint64_t g_ramp_last, g_framp_last; /* krok 122: the last step up of the rail / the PLL */
static sh_tune_guard g_guard;
/* 0.8.26 krok 114 (Libor 20. 12. 08:15: switched slot 2 -> 3 and the adapter cut out at 146 W,
 * within 9 s – the PLL drop and all 12 new shifts went at once): a switch between profiles of the
 * running mode glides – no chip's frequency changes by more than SH_TUNE_FRAMP_MHZ at a time:
 * 1 the shifts that go down and the PLL down (to the factory start when the rail must rise),
 * 2 the rail (down at once, up in steps that wait at the guard), 3 the PLL and the shifts that go
 * up, each step waiting at the guard. The 2 MHz PLL steps of krok 82 never tripped. */
static int             g_gl;      /* gliding: 0 no, 1 down, 2 rail, 3 up */
static sh_tune_profile g_gl_to;   /* where to */
static int             g_gl_base; /* the PLL the down phase goes to */
static uint64_t        g_gl_next;
static char            g_guard_line[64]; /* last line written to SH_TUNE_GUARD_FILE */
/* 0.8.5 (ADR-0034) */
#define SH_TUNE_UNGUARDED_TRIPS 3 /* temperature trips of an unguarded profile, then it waits */
static sh_tune_profile g_slot[SH_TUNE_SLOTS];
static int             g_active; /* slot the Boost (g_prof) came from, 0 none */
static int             g_edit;   /* slot applied as manual tuning now, 0 none */
static int             g_trips;  /* temperature trips of the unguarded profile since applied */
/* ADR-0046 */
static sh_tune_profile g_set[SH_TUNE_SET_BOOST][SH_TUNE_SLOTS]; /* Low, Mid, High places */
static int             g_sact[SH_TUNE_SET_BOOST];               /* their active place, 0 none */
static sh_tune_profile g_rprof;          /* the profile applied now (persistent tuning) */
static int             g_run_set   = -1; /* its set */
static int             g_state_set = -1; /* set g_low, g_retry_at, suspend and trips belong to */
static int             g_eset      = -1; /* set of g_edit */

/* 0.8.27 krok 116 (Libor 21. 12.: "zůstaly manuálně předělané čipy"): a search or Použít runs. Its
 * first minutes go on the factory settings, and the stored profile came back in the middle of them –
 * the job then tuned, measured and saved on top of the profile's chip shifts. The jobs start with
 * "off" and "mark-<n>" (nobody else sends a mark) and end with "off", "save" or "boost-on". */
#define SH_TUNE_JOB_HOLD_MS 900000 /* at most this long without a setting of the job */
static uint64_t g_job_until;       /* no stored profile until then, 0 = no job */

static void profiles_write_locked(void);
static void run_write_locked(void);

/* ADR-0051: "Laděný" of every place (slot 0 = the Boost of the search) */
/* ADR-0067: up to 5 under a profile, at most one of them on */
static sh_tune_run g_tuned[SH_TUNE_SETS][SH_TUNE_SLOTS + 1][SH_TUNE_TUNED_MAX];
static char        g_run_line[SH_TUNE_RUN_TEXT_CAP];
static int         g_strong; /* ADR-0070: the owner confirmed a stronger supply */
static int         g_limit = SH_TUNE_LIMIT_MIN; /* ADR-0084: the owner's limit for the search, W */
static int         g_job_run;   /* ... a search or Použít runs (its "mark", until its end) */
static int         g_ct_run;    /* ADR-0092: the chip tuning tries its shifts (tuned-new ... its end) */
static int         g_on_search; /* ... what is tuned by hand or by chips began as its Boost */
static uint64_t g_wide_until;   /* ... the limit was just lowered: the guard brings it down first */

/* "only 105 degC" holds with a confirmed supply only */
static int ung(int want)
{
    return want && g_strong;
}

/* atomic: core_miner reads it at any moment */
static void stamp_write_locked(void)
{
    char buf[128];
    if (sh_tune_stamp_format(&g_stamp, buf, sizeof buf) != 0)
        return;
    FILE *f  = fopen(SH_TUNE_STAMP_FILE ".tmp", "we");
    int   ok = f && fputs(buf, f) >= 0;
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok || rename(SH_TUNE_STAMP_FILE ".tmp", SH_TUNE_STAMP_FILE) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash tune: %s not written", SH_TUNE_STAMP_FILE);
}

static void stamp_reverted_locked(const char *why)
{
    if (!g_start_ms)
        g_start_ms = osif_now_ms();
    snprintf(g_stamp.id, sizeof g_stamp.id, "%d.%llu-%u", (int)getpid(),
            (unsigned long long)(g_start_ms % 100000000000ULL), ++g_reverts);
    snprintf(g_stamp.why, sizeof g_stamp.why, "%s", why);
    stamp_write_locked();
}

/* 0.7.11: how the Boost runs, for the sh-tune read in core_miner; written only on a change */
static void guard_write_locked(uint64_t now)
{
    run_write_locked(); /* ADR-0051 */
    char      line[64];
    long long wait = 0;
    if (g_retry_at && g_retry_at > now)
        wait = (long long)time(NULL) + (long long)((g_retry_at - now + 999) / 1000);
    int st  = g_prof_suspend                               ? SH_TUNE_GST_STOP
             : g_ramp_to && g_ts.active && g_ts.persistent ? SH_TUNE_GST_RAMP
                                                           : SH_TUNE_GST_RUN;
    int low = g_low > SH_TUNE_LOW_FAR ? SH_TUNE_LOW_FAR : g_low; /* the reader takes no more */
    if (sh_tune_guard_format(low, wait, st, line, sizeof line) != 0 || !strcmp(line, g_guard_line))
        return;
    FILE *f  = fopen(SH_TUNE_GUARD_FILE ".tmp", "we");
    int   ok = f && fputs(line, f) >= 0;
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok || rename(SH_TUNE_GUARD_FILE ".tmp", SH_TUNE_GUARD_FILE) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash tune: %s not written", SH_TUNE_GUARD_FILE);
    else
        snprintf(g_guard_line, sizeof g_guard_line, "%s", line);
}

/* a setting was refused: the tuning is not what the sender expects (ADR-0016) */
static mc_set_result refused_locked(const sh_tune_req *r, mc_set_result res, const char *why)
{
    char d[32], text[64];
    sh_tune_format(r, d, sizeof d);
    snprintf(text, sizeof text, "setting refused: %s", d);
    stamp_reverted_locked(text);
    osif_log(OSIF_LOG_WARN, "SolarHash tune: %s refused – %s", d, why);
    return res;
}

static void mode_cali(uint8_t mode, cali_param *cp)
{
    uint8_t aged = 0;
    cali_resolve(CALI_INI_PATH, g_board.max_asic, mode, 0, cp, &aged);
}

static int send_offsets(const int16_t *off)
{
    mc_asic_vf_chip v;
    memset(&v, 0, sizeof v);
    v.board = 0;
    for (int i = 0; i < SH_TUNE_CHIPS && i < MINER_MAX_CHIPS; i++)
        v.off_mhz[i] = off ? off[i] : 0;
    return osif_ipc_send(g_ipc_asic_mm, MSG_ASIC_VF_CHIP, &v, (int)sizeof v) == OSIF_OK ? 0 : -1;
}

static int hold_base(uint8_t mode, int base)
{
    cali_param cp;
    uint16_t   pll[ASIC_PLL_POINTS];
    mode_cali(mode, &cp);
    int step = cp.pll_interval ? cp.pll_interval : 20;
    for (int i = 0; i < ASIC_PLL_POINTS; i++)
        pll[i] = (uint16_t)(base + i * step);
    return mm_vf_hold_freq(pll) ? 0 : -1;
}

/* everything back to Canaan: power regulation on, calibration PLL, no offsets */
static void revert_locked(const char *why)
{
    int had_freq = g_ts.base_mhz, had_off = 0;
    for (int i = 0; i < SH_TUNE_CHIPS; i++)
        had_off |= g_ts.off[i] != 0;
    mm_vf_set_volt_tune(1);
    if (had_off)
        send_offsets(NULL);
    if (had_freq) {
        cali_param cp;
        uint8_t    mode = mm_workmode_running();
        mode_cali(mode, &cp);
        hold_base(mode, cp.pll_start);
    }
    memset(&g_ts, 0, sizeof g_ts);
    g_job_run = 0; /* ADR-0084 */
    g_ct_run  = 0; /* ADR-0092 */
    g_ramp_to = 0;
    g_framp   = 0;
    g_gl      = 0;                  /* krok 114 */
    sh_fan_profile_set(0, 0, 0, 0); /* ADR-0046: the stored fan settings again */
    if (g_edit) {                   /* 0.8.5: the page shows the edit is over */
        g_edit = 0;
        g_eset = -1;
        profiles_write_locked();
    }
    memset(&g_guard, 0, sizeof g_guard);
    stamp_reverted_locked(why);
    osif_log(OSIF_LOG_OP, "SolarHash tune: factory behaviour back (%s)", why);
}

/* ADR-0046: the set that runs in this work mode */
static int set_now(uint8_t mode)
{
    return sh_tune_set_of(mode, g_boost);
}

/* 0.8.33 (Libor 22. 12.: "v neplaceném režimu může jet buď tovární nastavení nebo nějaký uložený
 * automatický boost"): the paid mode as core_miner publishes it, no file = not paid. Without it
 * a manual profile and tuned chips do not run and the list for the page does not have them; they
 * stay stored and come back after the payment. */
static int g_paid;

static int paid_read(void)
{
    char   buf[48];
    FILE  *f = fopen(SH_LIC_FILE, "re");
    size_t n = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
    if (f)
        fclose(f);
    buf[n] = '\0';
    return strstr(buf, "\"unlocked\":true") != NULL;
}

/* ADR-0055/0056: a supply without PD runs factory modes only, until its test passed everything */
static int g_plain; /* without PD and not (yet) proven strong */
static int g_no_pd;

static void source_refresh_locked(void)
{
    char  kind[8] = "";
    FILE *f       = fopen(SH_SOURCE_FILE, "re");
    if (f) {
        if (fscanf(f, "%7s", kind) != 1)
            kind[0] = '\0';
        fclose(f);
    }
    g_no_pd = strcmp(kind, "plain") == 0;
    g_plain = g_no_pd && !sh_src_full();
}

static int raises_power(int kind)
{
    return kind == SH_TUNE_VOLT || kind == SH_TUNE_FREQ || kind == SH_TUNE_CHIP ||
            kind == SH_TUNE_SAVE || kind == SH_TUNE_SLOT_STORE || kind == SH_TUNE_SLOT_USE ||
            kind == SH_TUNE_SLOT_EDIT || kind == SH_TUNE_TUNED || kind == SH_TUNE_BOOST_ON;
}

/* ADR-0051: the place the profile of a set comes from */
static int active_slot(int set)
{
    return set == SH_TUNE_SET_BOOST               ? g_active
            : set >= 0 && set < SH_TUNE_SET_BOOST ? g_sact[set]
                                                  : 0;
}

/* the stored profile of a set without its tuned chips, NULL = factory */
static const sh_tune_profile *parent_profile(int set)
{
    const sh_tune_profile *p;
    if (set == SH_TUNE_SET_BOOST)
        p = &g_prof;
    else if (set >= 0 && set < SH_TUNE_SET_BOOST && g_sact[set])
        p = &g_set[set][g_sact[set] - 1];
    else
        return NULL;
    if (!p->valid || p->mode != sh_tune_set_mode(set))
        return NULL;
    return g_paid || sh_tune_profile_free(p, set, active_slot(set)) ? p : NULL;
}

/* 1: the tuned record was made from this profile (not from an older content of the place) */
static int tuned_fits(const sh_tune_run *t, const sh_tune_profile *p)
{
    return t->valid && t->volt_mv == p->volt_mv && t->base_mhz == p->base_mhz &&
            !memcmp(t->parent, p->off, sizeof t->parent);
}

/* ADR-0067: which one is on, -1 none */
static int tuned_on(int set, int slot)
{
    for (int i = 0; i < SH_TUNE_TUNED_MAX; i++)
        if (g_tuned[set][slot][i].valid && g_tuned[set][slot][i].on)
            return i;
    return -1;
}

/* the one a command without a number means: the one that is on, else the newest place */
static int tuned_cur(int set, int slot)
{
    int on = tuned_on(set, slot);
    for (int i = SH_TUNE_TUNED_MAX - 1; on < 0 && i > 0; i--)
        if (g_tuned[set][slot][i].valid)
            return i;
    return on < 0 ? 0 : on;
}

/* p as it is to run: with its tuned chips when they are on. ADR-0101: the copy is the caller's; one
 * shared by all let Low run the point of the Boost (Libor 29. 12. 23:29: 145 W in Low) */
static const sh_tune_profile *with_tuned(int set, int slot, const sh_tune_profile *p,
        sh_tune_profile *t)
{
    if (!g_paid || !p || set < 0 || set >= SH_TUNE_SETS || slot < 0 || slot > SH_TUNE_SLOTS)
        return p;
    const sh_tune_run *r = &g_tuned[set][slot][tuned_cur(set, slot)];
    if (!r->on || !tuned_fits(r, p))
        return p;
    *t = *p;
    memcpy(t->off, r->off, sizeof t->off);
    if (r->rail) /* ADR-0064 */
        t->volt_mv = r->rail;
    return t;
}

/* ADR-0046: the profile a set runs, NULL = factory (ADR-0051: with its tuned chips) */
static const sh_tune_profile *set_profile(int set, sh_tune_profile *t)
{
    if (g_plain)
        return NULL;
    return with_tuned(set, active_slot(set), parent_profile(set), t);
}

/* ADR-0051: what runs, for core_miner; "none" unless a stored profile runs complete */
static void run_write_locked(void)
{
    char                   line[SH_TUNE_RUN_TEXT_CAP];
    sh_tune_run            r;
    sh_tune_profile        t;
    const sh_tune_profile *p = g_run_set >= 0 ? parent_profile(g_run_set) : NULL;

    memset(&r, 0, sizeof r);
    const sh_tune_profile *q = p ? with_tuned(g_run_set, active_slot(g_run_set), p, &t) : NULL;
    if (p && g_ts.active && g_ts.persistent && !g_gl && !g_ramp_to && !g_framp && !g_low &&
            g_ts.volt_mv == q->volt_mv) {
        r.valid    = 1;
        r.set      = g_run_set;
        r.slot     = active_slot(g_run_set);
        r.on       = tuned_on(r.set, r.slot) >= 0 && q != p;
        r.volt_mv  = p->volt_mv;
        r.base_mhz = p->base_mhz;
        r.rail     = (int16_t)g_ts.volt_mv;
        memcpy(r.parent, p->off, sizeof r.parent);
        memcpy(r.off, g_ts.off, sizeof r.off);
    }
    if (sh_tune_run_format(&r, line, sizeof line) != 0 || !strcmp(line, g_run_line))
        return;
    FILE *f  = fopen(SH_TUNE_RUN_FILE ".tmp", "we");
    int   ok = f && fputs(line, f) >= 0;
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok || rename(SH_TUNE_RUN_FILE ".tmp", SH_TUNE_RUN_FILE) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash tune: %s not written", SH_TUNE_RUN_FILE);
    else
        snprintf(g_run_line, sizeof g_run_line, "%s", line);
}

static int tuned_put_locked(int set, int slot, int nth, const sh_tune_run *r);

/* ADR-0051: a deleted or overwritten profile takes its tuned chips with it */
static void tuned_prune_locked(void)
{
    for (int x = 0; x < SH_TUNE_SETS * (SH_TUNE_SLOTS + 1) * SH_TUNE_TUNED_MAX; x++) {
        int          j = x % SH_TUNE_TUNED_MAX, i = x / SH_TUNE_TUNED_MAX % (SH_TUNE_SLOTS + 1);
        int          k = x / SH_TUNE_TUNED_MAX / (SH_TUNE_SLOTS + 1);
        sh_tune_run *t = &g_tuned[k][i][j];
        /* ADR-0082: those of the search's Boost stay when another result takes its place; each
         * one runs only with the point it was made from (tuned_fits) */
        if (!t->valid || (k == SH_TUNE_SET_BOOST && !i))
            continue;
        const sh_tune_profile *p = i ? (k == SH_TUNE_SET_BOOST ? &g_slot[i - 1] : &g_set[k][i - 1])
                                     : (k == SH_TUNE_SET_BOOST ? &g_prof : NULL);
        if (p && p->valid && tuned_fits(t, p))
            continue;
        sh_tune_run none;
        memset(&none, 0, sizeof none);
        tuned_put_locked(k, i, j, &none);
    }
}

/* 0.8.48: ,"toff":{"<slot>":[12],..} – the tuned chips that are on in the places of the running set:
 * an edit starts with them (SH_TUNE_SLOT_EDIT), the page has to know. -> the new length */
static size_t toff_put_locked(char *buf, size_t cap, size_t len, int set)
{
    char add[96 * SH_TUNE_SLOTS];
    int  n = 0, any = 0;
    for (int i = 1; i <= SH_TUNE_SLOTS; i++) {
        const sh_tune_run     *t = &g_tuned[set][i][tuned_cur(set, i)];
        const sh_tune_profile *p = set == SH_TUNE_SET_BOOST ? &g_slot[i - 1] : &g_set[set][i - 1];
        if (!p->valid || !t->on || !tuned_fits(t, p))
            continue;
        n += snprintf(add + n, sizeof add - (size_t)n, "%s\"%d\":[", any++ ? "," : ",\"toff\":{",
                i);
        for (int c = 0; c < SH_TUNE_CHIPS && (size_t)n < sizeof add; c++)
            n += snprintf(add + n, sizeof add - (size_t)n, "%s%d", c ? "," : "", t->off[c]);
        if ((size_t)n + 3 > sizeof add)
            return len;
        n += snprintf(add + n, sizeof add - (size_t)n, "]");
    }
    if (!any || len + (size_t)n + 5 > cap || (size_t)n + 2 > sizeof add)
        return len;
    memcpy(buf + len, add, (size_t)n);
    buf[len + (size_t)n] = '}';
    return len + (size_t)n + 1;
}

/* ADR-0082: ,"tauto":{"<1..5>":[on,12 offsets,mV,parent mV,parent MHz],..} – the tuned chips of
 * the search's Boost (no place), with the point each was made from, so that the page can put it
 * under its automatic result; -> the new length */
static size_t tauto_put_locked(char *buf, size_t cap, size_t len)
{
    int any = 0;
    for (int j = 0; j < SH_TUNE_TUNED_MAX; j++) {
        const sh_tune_run *t = &g_tuned[SH_TUNE_SET_BOOST][0][j];
        char               add[160];
        if (!t->valid)
            continue;
        int n = snprintf(add, sizeof add, "%s\"%d\":[%d", any ? "," : ",\"tauto\":{", j + 1,
                t->on != 0);
        for (int c = 0; c < SH_TUNE_CHIPS; c++)
            n += snprintf(add + n, sizeof add - (size_t)n, ",%d", t->off[c]);
        n += snprintf(add + n, sizeof add - (size_t)n, ",%d,%d,%d]",
                t->rail ? t->rail : t->volt_mv, t->volt_mv, t->base_mhz);
        if (len + (size_t)n + 6 > cap)
            break;
        memcpy(buf + len, add, (size_t)n);
        len += (size_t)n;
        any = 1;
    }
    if (any)
        buf[len++] = '}';
    return len;
}

/* 0.8.48 (Libor 23. 12. 22:20): ,"tall":{"<set letter><slot>":[on,12 offsets,mV],..} – every tuned
 * profile, on or off, for its own row under the profile; ADR-0067: from the 2nd one of a profile on
 * "<set letter><slot>-<2..5>"; -> the new length */
static size_t tall_put_locked(char *buf, size_t cap, size_t len)
{
    int any = 0;
    for (int x = 0; x < SH_TUNE_SETS * SH_TUNE_SLOTS * SH_TUNE_TUNED_MAX; x++) {
        int                j = x % SH_TUNE_TUNED_MAX, i = x / SH_TUNE_TUNED_MAX % SH_TUNE_SLOTS + 1;
        int                k     = x / SH_TUNE_TUNED_MAX / SH_TUNE_SLOTS;
        const sh_tune_run *t     = &g_tuned[k][i][j];
        const sh_tune_profile *p = k == SH_TUNE_SET_BOOST ? &g_slot[i - 1] : &g_set[k][i - 1];
        char                   add[128], nth[4] = "";
        if (!p->valid || !tuned_fits(t, p))
            continue;
        if (j)
            snprintf(nth, sizeof nth, "-%d", j + 1);
        int n = snprintf(add, sizeof add, "%s\"%c%d%s\":[%d", any ? "," : ",\"tall\":{", "lmhb"[k],
                i, nth, t -> on != 0);
        for (int c = 0; c < SH_TUNE_CHIPS; c++)
            n += snprintf(add + n, sizeof add - (size_t)n, ",%d", t->off[c]);
        n += snprintf(add + n, sizeof add - (size_t)n, ",%d]", t->rail ? t->rail : t->volt_mv);
        if (len + (size_t)n + 6 > cap)
            break;
        memcpy(buf + len, add, (size_t)n);
        len += (size_t)n;
        any = 1;
    }
    if (any)
        buf[len++] = '}';
    return len;
}

/* ADR-0084: the limit of the Boost of the search that holds now, W */
static int raise_ok(void)
{
    return g_strong && g_paid;
}

static int search_limit(void)
{
    return raise_ok() ? g_limit : SH_TUNE_LIMIT_MIN;
}

/* 0.8.5: the list for the page, written on every change (atomic: the web reads it any time) */
static void profiles_write_locked(void)
{
    static char buf[16384]; /* under g_tl; 100 tuned ones are 9 kB */
    if (g_prof_loaded)
        tuned_prune_locked();
    /* 0.8.33: without the paid mode the page gets no manual profile, only the Boost of the search */
    static const sh_tune_profile none[SH_TUNE_SET_BOOST * SH_TUNE_SLOTS];
    static const int             nact[SH_TUNE_SET_BOOST];
    int                          open = g_paid;
    int                          free = sh_tune_profile_free(&g_prof, SH_TUNE_SET_BOOST, g_active);
    if (sh_tune_profiles_json(open ? g_slot : none, open ? g_active : 0, open ? g_edit : 0,
                open || free ? &g_prof : none, open ? &g_set[0][0] : none, open ? g_sact : nact,
                set_now(mm_workmode_running()), open ? g_eset : -1, buf, sizeof buf) != 0)
        return;
    /* ADR-0051: ,"tuned":{"set":s,"slot":n,"on":0|1,"off":[12]} of the running mode's profile.
     * 0.8.33: ,"locked":1 without the paid mode. The list ends with "}\n": both go before it
     * (until 0.8.32 the line end was missed and "tuned" never reached the page) */
    int                    set = set_now(mm_workmode_running());
    const sh_tune_profile *p   = set >= 0 ? parent_profile(set) : NULL;
    size_t                 len = strlen(buf);
    while (len && buf[--len] != '}') { /* to the closing brace */
    }
    if (len + 16 < sizeof buf)
        len += (size_t)snprintf(buf + len, sizeof buf - len, ",\"strong\":%d", g_strong != 0);
    if (len + 16 < sizeof buf) /* ADR-0084 */
        len += (size_t)snprintf(buf + len, sizeof buf - len, ",\"lim\":%d", search_limit());
    if (!open && len + 16 < sizeof buf)
        len += (size_t)snprintf(buf + len, sizeof buf - len, ",\"locked\":1");
    else if (p && set >= 0 && set < SH_TUNE_SETS &&
            tuned_fits(&g_tuned[set][active_slot(set)][tuned_cur(set, active_slot(set))], p)) {
        int                nth = tuned_cur(set, active_slot(set));
        const sh_tune_run *t   = &g_tuned[set][active_slot(set)][nth];
        char               add[160];
        int                n = snprintf(add, sizeof add,
                               ",\"tuned\":{\"set\":%d,\"slot\":%d,\"nth\":%d,\"on\":%d,\"off\":[", set,
                               active_slot(set), nth + 1, t->on);
        for (int i = 0; i < SH_TUNE_CHIPS && n > 0 && (size_t)n < sizeof add; i++)
            n += snprintf(add + n, sizeof add - (size_t)n, "%s%d", i ? "," : "", t->off[i]);
        if (n > 0 && (size_t)n + 3 < sizeof add && len + (size_t)n + 5 < sizeof buf) {
            strcpy(add + n, "]}");
            strcpy(buf + len, add);
            len += (size_t)n + 2;
        }
    }
    if (open && set >= 0 && set < SH_TUNE_SETS)
        len = toff_put_locked(buf, sizeof buf, len, set);
    if (open) {
        len = tall_put_locked(buf, sizeof buf, len);
        len = tauto_put_locked(buf, sizeof buf, len);
    }
    if (len + 3 < sizeof buf)
        strcpy(buf + len, "}\n");
    FILE *f  = fopen(SH_TUNE_PROFILES_FILE ".tmp", "we");
    int   ok = f && fputs(buf, f) >= 0;
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok || rename(SH_TUNE_PROFILES_FILE ".tmp", SH_TUNE_PROFILES_FILE) != 0)
        osif_log(OSIF_LOG_WARN, "SolarHash tune: %s not written", SH_TUNE_PROFILES_FILE);
}

static void slot_key(int n, char *key, size_t cap)
{
    snprintf(key, cap, SH_TUNE_KEY_SLOT "%d", n);
}

static void set_key(int set, int n, char *key, size_t cap)
{
    snprintf(key, cap, SH_TUNE_KEY_SETSLOT "%d_%d", set, n);
}

/* ADR-0067: the first one keeps the key it has had since 0.8.38 */
static void tuned_key(int set, int slot, int nth, char *key, size_t cap)
{
    if (nth)
        snprintf(key, cap, SH_TUNE_KEY_TUNED "%d_%d_%d", set, slot, nth + 1);
    else
        snprintf(key, cap, SH_TUNE_KEY_TUNED "%d_%d", set, slot);
}

static void act_key(int set, char *key, size_t cap)
{
    snprintf(key, cap, SH_TUNE_KEY_SETACT "%d", set);
}

/* ADR-0046: sets 0..2 – place n (NULL = delete, n 0 = no place) and the active place, one commit */
static int set_commit_locked(int set, int n, const sh_tune_profile *slot, int active)
{
    char        sv[SH_TUNE_PROFILE_TEXT_CAP], key[24], ak[24], av[4];
    const char *keys[2], *vals[2];
    size_t      k = 0;
    if (n) {
        set_key(set, n, key, sizeof key);
        if (slot ? sh_tune_profile_format(slot, sv, sizeof sv) != 0 : (strcpy(sv, "off"), 0))
            return -1;
        keys[k]   = key;
        vals[k++] = sv;
    }
    act_key(set, ak, sizeof ak);
    snprintf(av, sizeof av, "%d", active);
    keys[k]   = ak;
    vals[k++] = av;
    return mm_cfgstore_commit(SH_SECT, keys, vals, k);
}

/* 0.8.33: the payment came, or the 24 hours of an unverified one ran out */
static void paid_refresh_locked(uint64_t now)
{
    int paid = paid_read();
    if (paid == g_paid)
        return;
    g_paid = paid;
    osif_log(OSIF_LOG_OP, "SolarHash tune: paid mode %s", paid ? "on" : "off");
    if (!paid) {
        int moved = 0; /* tuned or hand-set chips */
        for (int i = 0; i < SH_TUNE_CHIPS; i++)
            moved |= g_ts.off[i] != 0;
        if (g_ts.active && (g_ts.persistent ? moved || !parent_profile(g_run_set) : g_edit > 0))
            revert_locked("no paid mode");
        g_edit = 0;
        g_eset = -1;
        guard_write_locked(now);
    }
    profiles_write_locked();
}

/* ADR-0070: for core_miner, the tuning of the chips */
static void supply_write_locked(void)
{
    FILE *f = fopen(SH_TUNE_SUPPLY_FILE, "we");
    int ok  = f && fprintf(f, "%d %d\n", g_strong != 0, g_strong ? g_limit : SH_TUNE_LIMIT_MIN) > 0;
    if (f && fclose(f) != 0)
        ok = 0;
    if (!ok)
        osif_log(OSIF_LOG_WARN, "SolarHash tune: %s not written", SH_TUNE_SUPPLY_FILE);
}

static int supply_store_locked(int strong)
{
    const char *k[1] = { SH_TUNE_KEY_SUPPLY }, *v[1] = { strong ? "strong" : "orig" };
    return mm_cfgstore_commit(SH_SECT, k, v, 1);
}

static int limit_store_locked(int w) /* ADR-0084 */
{
    char        t[8];
    const char *k[1] = { SH_TUNE_KEY_LIMIT }, *v[1] = { t };
    snprintf(t, sizeof t, "%d", w);
    return mm_cfgstore_commit(SH_SECT, k, v, 1);
}

/* no answer stored: the original supply. ADR-0096: before, a profile without a limit counted as the
 * answer (for a Nano from before 0.9.1) – but every manual profile is one, so on a Nano whose owner
 * never answered the first restart after saving it took the limit of 140 W away */
static void supply_load_locked(void)
{
    char buf[16];
    if (mm_cfgstore_get(SH_SECT, SH_TUNE_KEY_SUPPLY, buf, sizeof buf) == 0)
        g_strong = !strcmp(buf, "strong");
    else
        g_strong = 0;
    g_limit = SH_TUNE_LIMIT_MIN; /* ADR-0084 */
    if (g_strong && mm_cfgstore_get(SH_SECT, SH_TUNE_KEY_LIMIT, buf, sizeof buf) == 0 &&
            sh_tune_limit_ok(atoi(buf)))
        g_limit = atoi(buf);
    supply_write_locked();
    osif_log(OSIF_LOG_INFO, "SolarHash tune: supply %s",
            g_strong ? "over 140 W" : "original, 140 W");
}

static void prof_load_locked(void)
{
    char buf[SH_TUNE_PROFILE_TEXT_CAP], key[24];
    g_paid = paid_read(); /* 0.8.33 */
    if (mm_cfgstore_get(SH_SECT, SH_TUNE_KEY_PROFILE, buf, sizeof buf) != 0 ||
            sh_tune_profile_parse(buf, &g_prof) != 0)
        memset(&g_prof, 0, sizeof g_prof);
    g_prof_loaded = 1;
    g_boost       = sh_tune_boost_parse(
            mm_cfgstore_get(SH_SECT, SH_TUNE_KEY_BOOST, buf, sizeof buf) == 0 ? buf : NULL);
    for (int i = 0; i < SH_TUNE_SLOTS; i++) { /* 0.8.5 */
        slot_key(i + 1, key, sizeof key);
        if (mm_cfgstore_get(SH_SECT, key, buf, sizeof buf) != 0 ||
                sh_tune_profile_parse(buf, &g_slot[i]) != 0)
            memset(&g_slot[i], 0, sizeof g_slot[i]);
    }
    g_active = 0;
    if (mm_cfgstore_get(SH_SECT, SH_TUNE_KEY_ACTIVE, buf, sizeof buf) == 0 && buf[0] >= '1' &&
            buf[0] <= '0' + SH_TUNE_SLOTS && !buf[1] && g_prof.valid)
        g_active = buf[0] - '0';
    for (int k = 0; k < SH_TUNE_SET_BOOST; k++) { /* ADR-0046 */
        for (int i = 0; i < SH_TUNE_SLOTS; i++) {
            set_key(k, i + 1, key, sizeof key);
            sh_tune_profile *p = &g_set[k][i];
            if (mm_cfgstore_get(SH_SECT, key, buf, sizeof buf) != 0 ||
                    sh_tune_profile_parse(buf, p) != 0 || (p->valid && p->mode != k))
                memset(p, 0, sizeof *p);
        }
        act_key(k, key, sizeof key);
        g_sact[k] = 0;
        if (mm_cfgstore_get(SH_SECT, key, buf, sizeof buf) == 0 && buf[0] >= '1' &&
                buf[0] <= '0' + SH_TUNE_SLOTS && !buf[1] && g_set[k][buf[0] - '1'].valid)
            g_sact[k] = buf[0] - '0';
        if (g_sact[k]) {
            char d[SH_TUNE_PROFILE_TEXT_CAP];
            sh_tune_profile_log(&g_set[k][g_sact[k] - 1], d, sizeof d);
            osif_log(OSIF_LOG_INFO, "SolarHash tune: mode %d stored %s, slot %d", k, d, g_sact[k]);
        }
    }
    /* ADR-0052 (Libor 22. 12.): the Boost of the search is for the 140 W adapter, so it has its
     * power guard again, also one saved by an older version (krok 117 had taken it away) */
    if (g_prof.valid)
        g_prof.unguarded = g_active != 0;
    /* ADR-0096 (Libor 28. 12. 8:43): all places are the same, also one kept from the search: with a
     * stronger supply only 105 degC, with the original one 140 W (ung()) */
    for (int i = 0; i < SH_TUNE_SLOTS; i++) {
        g_slot[i].unguarded = g_slot[i].valid;
        for (int k = 0; k < SH_TUNE_SET_BOOST; k++)
            g_set[k][i].unguarded = g_set[k][i].valid;
    }
    if (g_prof.valid) {
        char d[SH_TUNE_PROFILE_TEXT_CAP];
        sh_tune_profile_log(&g_prof, d, sizeof d);
        osif_log(OSIF_LOG_INFO, "SolarHash tune: stored %s, boost %s, slot %d", d,
                g_boost ? "on" : "off", g_active);
    }
    for (int x = 0; x < SH_TUNE_SETS * (SH_TUNE_SLOTS + 1) * SH_TUNE_TUNED_MAX; x++) {
        int          j = x % SH_TUNE_TUNED_MAX, i = x / SH_TUNE_TUNED_MAX % (SH_TUNE_SLOTS + 1);
        int          k = x / SH_TUNE_TUNED_MAX / (SH_TUNE_SLOTS + 1);
        sh_tune_run *t = &g_tuned[k][i][j]; /* ADR-0051, 0067 */
        char         txt[SH_TUNE_RUN_TEXT_CAP];
        tuned_key(k, i, j, key, sizeof key);
        if (mm_cfgstore_get(SH_SECT, key, txt, sizeof txt) != 0 || sh_tune_run_parse(txt, t) != 0)
            memset(t, 0, sizeof *t);
        if (t->on && tuned_on(k, i) != j) /* one of them runs */
            t->on = 0;
    }
    supply_load_locked();
    g_run_line[0] = '\0';
    stamp_reverted_locked("mm_miner start");
    g_guard_line[0] = '\0';
    guard_write_locked(osif_now_ms());
    profiles_write_locked();
}

/* 0.8.5: slot n (NULL = delete), the Boost (NULL = keep it) and the active slot in one commit */
static int slots_commit_locked(int n, const sh_tune_profile *slot, const sh_tune_profile *boost,
        int active)
{
    char        sv[SH_TUNE_PROFILE_TEXT_CAP], bv[SH_TUNE_PROFILE_TEXT_CAP], key[24], av[4];
    const char *keys[3], *vals[3];
    size_t      k = 0;
    if (n) {
        slot_key(n, key, sizeof key);
        if (slot ? sh_tune_profile_format(slot, sv, sizeof sv) != 0 : (strcpy(sv, "off"), 0))
            return -1;
        keys[k]   = key;
        vals[k++] = sv;
    }
    if (boost) {
        if (sh_tune_profile_format(boost, bv, sizeof bv) != 0)
            return -1;
        keys[k]   = SH_TUNE_KEY_PROFILE;
        vals[k++] = bv;
    }
    snprintf(av, sizeof av, "%d", active);
    keys[k]   = SH_TUNE_KEY_ACTIVE;
    vals[k++] = av;
    return mm_cfgstore_commit(SH_SECT, keys, vals, k);
}

/* 0.7.11: frequency the profile runs at now: g_low under its own. ADR-0090 (Libor 27. 12. 19:11:
 * 144 W on the original supply): it was never under the factory start, and Canaan's calibration
 * may put that above the point – then a Boost of 426 MHz ran at 432 and the guard lowered nothing */
static int prof_base_now(const sh_tune_profile *p, int low)
{
    int b = p->base_mhz - low;
    return b < SH_TUNE_FREQ_MIN ? SH_TUNE_FREQ_MIN : b;
}

/* apply a profile like the commands would (volt, freq, offsets); 0 ok. 0.7.11 (ADR-0028): the
 * rail starts where it is (the factory regulation left it) and tick() raises it in steps; 10. 12.
 * 17:04 the jump 3632 -> 3730 mV at once ran over 150 W for 10 s. */
static int prof_apply_locked(const sh_tune_profile *p, uint8_t mode, uint64_t now, int low)
{
    int start = p->volt_mv, base = p->base_mhz ? prof_base_now(p, low) : 0;
    if (p->volt_mv) {
        mm_periph per;
        memset(&per, 0, sizeof per);
        mm_vf_snapshot(&per);
        if (per.rail_mv >= SH_TUNE_VOLT_MIN && per.rail_mv < p->volt_mv)
            start = per.rail_mv;
        mm_vf_set_volt_tune(0);
        if (mm_vf_set_volt((uint16_t)start) != 0) {
            mm_vf_set_volt_tune(1);
            return -1;
        }
    }
    /* 0.8.15: the base starts where it is (factory, or a tuning that runs) and tick() raises
     * it in steps; down goes at once */
    int fbase = base;
    if (base) {
        cali_param cp;
        mode_cali(mode, &cp);
        int from = g_ts.active && g_ts.base_mhz ? g_ts.base_mhz : cp.pll_start;
        /* 0.8.25 krok 112 (Libor 20. 12. 07:19/07:25: the Nano lost power when he switched the
         * Boost): when the rail has to go up, the PLL goes down to the factory start first, so the
         * rail never rises under full load – frequency down, rail up in steps, frequency up */
        if (p->volt_mv && start < p->volt_mv && cp.pll_start && from > cp.pll_start)
            from = cp.pll_start;
        if (from && from < cp.pll_start)
            from = cp.pll_start;
        if (from && base > from + SH_TUNE_FRAMP_MHZ)
            fbase = from;
    }
    int had_off = 0;
    for (int i = 0; i < SH_TUNE_CHIPS; i++)
        had_off |= g_ts.off[i] != 0;
    if (base && hold_base(mode, fbase) != 0) {
        revert_locked("profile: PLL hold refused");
        return -1;
    }
    int any = 0;
    for (int i = 0; i < SH_TUNE_CHIPS; i++)
        any |= p->off[i] != 0;
    if ((any || had_off) && send_offsets(p->off) != 0) { /* 0.8.15: a tuning's shifts go too */
        revert_locked("profile: chip offsets not sent");
        return -1;
    }
    memset(&g_ts, 0, sizeof g_ts);
    g_gl          = 0;
    g_ts.volt_mv  = start;
    g_ts.base_mhz = fbase;
    memcpy(g_ts.off, p->off, sizeof g_ts.off);
    g_ts.mode        = mode;
    g_ts.active      = 1;
    g_ts.persistent  = 1;
    g_ts.last_cmd_ms = now;
    g_ts.unguarded   = ung(p->unguarded); /* 0.8.5, ADR-0070 */
    g_ramp_to        = start < p->volt_mv ? p->volt_mv : 0;
    g_ramp_next      = now + SH_TUNE_RAMP_MS;
    g_framp          = fbase < base;
    g_framp_to       = base;
    g_framp_next     = now + SH_TUNE_FRAMP_MS;
    if (g_framp)
        osif_log(OSIF_LOG_OP, "SolarHash tune: PLL base from %d to %d MHz in %d MHz steps", fbase,
                base, SH_TUNE_FRAMP_MHZ);
    /* ADR-0046: the profile's own fan, else the stored settings */
    sh_fan_profile_set(p->fan, mode, p->fan_fixed, p->fan_target);
    memset(&g_guard, 0, sizeof g_guard);
    g_retry_at = 0;
    return 0;
}

/* 0.8.28 krok 122 (Libor 22. 12.: "zruš ty omezení"): a tuning that watches only 105 degC goes up to
 * its own point whatever the power, it is only not hurried near the top. 19. 12. 3808 mV at
 * 151-152 W ran ten hours; 22. 12. the supply cut out twice at 154-156 W while the profile went up:
 * right after a step the chips overshoot (101 degC) and the power with them, a minute or two later
 * it is 3 W less. So from SH_TUNE_SLOW_W a step waits for the one before to settle; the wait has an
 * end, the target is always reached. With the power guard: as before, it waits at the guard. */
/* ADR-0052: what runs is the stored Boost of the search */
static int is_search_boost(void)
{
    return g_ts.persistent && g_run_set == SH_TUNE_SET_BOOST && !g_active;
}

/* the marks of the 140 W adapter hold: that Boost, or any profile without a confirmed supply */
static int is_140w(void)
{
    return is_search_boost() || !g_strong;
}

/* ADR-0084: they move with the owner's limit. ADR-0092, ADR-0093 (Libor 27. 12. 19:46: "prostě víc
 * než 140 W nejde", 28. 12. 8:13: "říkal jsem, že má být 140 W"): at 140 W, the Boost of the search
 * too, 142 / 143 / 138 */
/* ADR-0095 (Libor 28. 12. 8:32: "mám neomezený zdroj, tak proč to zase nejde???"): "more TH/s" of
 * the Boost of the search takes the watts the owner picked, not his limit of the search; its tuned
 * one may go to the highest limit, a new search has the owner's */
static int boost_limit(void)
{
    sh_tune_profile t;
    int             tuned = active_slot(SH_TUNE_SET_BOOST) == 0 &&
            with_tuned(SH_TUNE_SET_BOOST, 0, &g_prof, &t) != &g_prof;
    return raise_ok() && !g_job_run && tuned ? SH_TUNE_LIMIT_MAX : search_limit();
}

/* krok 232, ADR-0099: the limit that holds now, W */
static int hold_w(void)
{
    int w = is_search_boost() ? boost_limit() : SH_TUNE_LIMIT_MIN;
    return w > SH_TUNE_LIMIT_MIN ? w : SH_TUNE_LIMIT_MIN;
}

/* krok 233, ADR-0100: a stronger supply keeps its marks (whole watts, "hi_w and more"); the
 * 0.8 W over the limit belong to the original one */
static int strong_w(void)
{
    int w = hold_w();
    return w > SH_TUNE_LIMIT_MIN ? w : SH_TUNE_STRONG_W;
}

static int over_x10(void)
{
    return g_strong ? (strong_w() + SH_TUNE_LIMIT_HI) * 10 - 6 : hold_w() * 10 + SH_TUNE_TOL_X10;
}

static int up_x10(void)
{
    return g_strong ? (strong_w() - SH_TUNE_LIMIT_UP) * 10 + 4 : hold_w() * 10 - SH_TUNE_UP_X10;
}

static int hot_x10(void)
{
    return g_strong ? (strong_w() + SH_TUNE_LIMIT_HOT) * 10 + 4 : SH_TUNE_ORIG_HOT;
}

/* the board power in 0.1 W from the same meter as the whole watts; those when the two do not fit */
static int pw_x10(const mm_periph *per, int pout_w)
{
    if (pout_w < 0)
        return -1;
    if (per->ps_valid && per->ps_vout_mv && per->ps_iout_ma) {
        int p = (int)(((long long)per->ps_vout_mv * per->ps_iout_ma + 50000) / 100000);
        if (p >= pout_w * 10 - 15 && p <= pout_w * 10 + 15)
            return p;
    }
    return pout_w * 10;
}

/* ADR-0084: the fuse of 150 W / 165 W and the restart over 155 W are in the way of a raised limit: a
 * search, Použít, its Boost and the tuning of its chips have 172 W / 174 W instead */
static int wide_now(uint64_t now)
{
    if (!raise_ok() || (boost_limit() <= SH_TUNE_LIMIT_MIN && now >= g_wide_until))
        return 0;
    return g_ts.persistent ? is_search_boost() : g_job_run || g_on_search;
}

static int up_ok(const mm_telem_t *t, uint64_t now, uint64_t since, uint64_t settle_ms)
{
    if (t->pout_w < 0)
        return 0; /* no reading: no step */
    if (!g_ts.unguarded) {
        /* ADR-0096: the trials of a search or of a tuning over 149 W (their fuse is the wide one):
         * the rail waited there forever */
        if (g_ts.wide && !g_ts.persistent)
            return t->pout_w < SH_TUNE_LIMIT_MAX + SH_TUNE_LIMIT_HI;
        return is_140w() ? g_w_x10 <= over_x10() : t->pout_w < SH_TUNE_GUARD_W;
    }
    return t->pout_w < SH_TUNE_SLOW_W || now - since >= settle_ms;
}

/* 0.7.11: one rail step of a ramp; 0.8.5 also for manual tuning; when it may go: up_ok() */
static void ramp_locked(const mm_telem_t *t, uint64_t now)
{
    if (g_ramp_to && now >= g_ramp_next) {
        g_ramp_next = now + SH_TUNE_RAMP_MS;
        if (up_ok(t, now, g_ramp_last, SH_TUNE_SLOW_RAMP_MS)) {
            int v = g_ts.volt_mv + SH_TUNE_RAMP_MV;
            if (v > g_ramp_to)
                v = g_ramp_to;
            if (mm_vf_set_volt((uint16_t)v) == 0) {
                g_ts.volt_mv = v;
                g_ramp_last  = now;
                if (v == g_ramp_to) {
                    g_ramp_to = 0;
                    g_framp_next =
                            now + SH_TUNE_FRAMP_MS; /* 0.8.15: the PLL after the rail settled */
                    osif_log(OSIF_LOG_OP, "SolarHash tune: rail %d mV reached (%d W)", v,
                            t->pout_w);
                    guard_write_locked(now);
                }
            }
        }
    }
}

/* 0.8.15: one PLL base step of a profile, once the rail is up (a higher PLL needs the rail first);
 * at the guard it waits like the rail does */
static void framp_locked(const mm_telem_t *t, uint8_t mode, uint64_t now)
{
    if (!g_framp || g_ramp_to || now < g_framp_next)
        return;
    g_framp_next = now + SH_TUNE_FRAMP_MS;
    if (t->pout_w < 0)
        return;
    if (!up_ok(t, now, g_framp_last, SH_TUNE_SLOW_FRAMP_MS)) {
        if (!g_ts.persistent || g_ts.unguarded)
            return; /* manual or unguarded tuning: wait */
        /* a guarded profile stops at the guard: the rest of the way stays under its point */
        g_low += g_framp_to - g_ts.base_mhz;
        g_framp = 0;
        osif_log(OSIF_LOG_OP,
                "SolarHash tune: PLL base stops at %d MHz at the guard (%d W), %d under",
                g_ts.base_mhz, t->pout_w, g_low);
        guard_write_locked(now);
        return;
    }
    (void)mode;
    int to = g_framp_to, b = g_ts.base_mhz + SH_TUNE_FRAMP_MHZ;
    if (b >= to)
        b = to;
    if (hold_base(mode, b) != 0)
        return; /* PLL not taken now: next tick */
    g_ts.base_mhz = b;
    g_framp_last  = now;
    if (b == to) {
        g_framp = 0;
        osif_log(OSIF_LOG_OP, "SolarHash tune: PLL base %d MHz reached (%d W)", b, t->pout_w);
    }
}

/* ADR-0092: a profile stored without its own frequency had only the 150 W fuse. On the original
 * supply it gets the one it runs at, the start of the calibration, so the guard can lower it */
static void prof_own_base(uint8_t mode)
{
    if (g_rprof.base_mhz || g_strong)
        return;
    cali_param cp;
    mode_cali(mode, &cp);
    if (cp.pll_start < SH_TUNE_FREQ_MIN)
        return;
    sh_tune_profile p = g_rprof;
    p.base_mhz        = cp.pll_start;
    int b             = prof_base_now(&p, g_low);
    if (hold_base(mode, b) != 0)
        return; /* PLL not taken now: next tick */
    g_rprof.base_mhz = p.base_mhz;
    g_ts.base_mhz    = b;
}

/* ADR-0092: manual tuning on the original supply: over 140 W it goes down by itself, never back up
 * (the owner sets that). A search, Použít and the chip tuning have their own limits */
static void manual_guard_locked(uint8_t mode, uint64_t now)
{
    if (g_strong || g_job_run || g_ct_run)
        return;
    g_guard.low_max = SH_TUNE_LOW_FAR;
    int d           = sh_tune_guard_step_at(&g_guard, g_w_x10, hot_x10(), 0, 1, now, over_x10(), 0);
    if (d <= 0)
        return;
    int b = g_ts.base_mhz;
    if (!b) {
        cali_param cp;
        mode_cali(mode, &cp);
        b = cp.pll_start;
    }
    if (b - d < SH_TUNE_FREQ_MIN || hold_base(mode, b - d) != 0)
        return;
    g_ts.base_mhz = b - d;
    g_framp       = 0; /* the way up ends here */
    osif_log(OSIF_LOG_OP,
            "SolarHash tune: power %d.%d W, original supply – manual tuning %d MHz lower, now %d "
            "MHz",
            g_w_x10 / 10, g_w_x10 % 10, d, b - d);
}

/* 0.7.11: one tick of a running profile: rail steps, then the power guard */
static void prof_run_locked(const mm_telem_t *t, uint8_t mode, uint64_t now)
{
    prof_own_base(mode);
    ramp_locked(t, now);
    framp_locked(t, mode, now);
    if (!g_rprof.base_mhz || ung(g_rprof.unguarded))
        return; /* no own frequency, stronger supply: only the fuse; 0.8.5: unguarded only 105 */
    int ramping     = g_ramp_to != 0 || g_framp;
    int lowered     = is_search_boost() && now < g_wide_until; /* ADR-0084 */
    g_guard.low_max = g_strong && !lowered && g_low <= SH_TUNE_LOW_MAX ? 0 : SH_TUNE_LOW_FAR;
    int d = is_140w() ? sh_tune_guard_step_at(&g_guard, g_w_x10, hot_x10(), g_low, ramping, now,
                                over_x10(), up_x10())
                      : sh_tune_guard_step(&g_guard, t->pout_w,
                                sh_tune_pout_limit(mm_power_budget()), g_low, ramping, now);
    if (!d)
        return;
    int was = g_low;
    g_low += d;
    int base = prof_base_now(&g_rprof, g_low);
    if (hold_base(mode, base) != 0) {
        g_low = was; /* PLL not taken now: the guard tries again */
        return;
    }
    g_ts.base_mhz = base;
    if (d > 0)
        osif_log(OSIF_LOG_OP,
                "SolarHash tune: power %d.%d W – Boost %d MHz lower, now %d MHz (%d under the "
                "profile)",
                g_w_x10 / 10, g_w_x10 % 10, d, base, g_low);
    else
        osif_log(OSIF_LOG_OP,
                "SolarHash tune: power %d.%d W – Boost %d MHz up again, now %d MHz (%d under the "
                "profile)",
                g_w_x10 / 10, g_w_x10 % 10, -d, base, g_low);
    guard_write_locked(now);
}

/* krok 114: the glide (see g_gl); 0 started, -1 refused */
static int glide_start_locked(const sh_tune_profile *p, uint8_t mode, uint64_t now)
{
    cali_param cp;
    mode_cali(mode, &cp);
    if (p->volt_mv && !g_ts.volt_mv) { /* krok 116: no rail of its own yet: from the real one */
        mm_periph per;
        memset(&per, 0, sizeof per);
        mm_vf_snapshot(&per);
        if (per.rail_mv < SH_TUNE_VOLT_MIN)
            return -1;
        mm_vf_set_volt_tune(0);
        if (mm_vf_set_volt(per.rail_mv) != 0) {
            mm_vf_set_volt_tune(1);
            return -1;
        }
        g_ts.volt_mv = per.rail_mv;
    }
    int to_base = p->base_mhz ? prof_base_now(p, 0) : cp.pll_start;
    int cur     = g_ts.base_mhz ? g_ts.base_mhz : cp.pll_start;
    g_gl_to     = *p;
    g_gl_base   = (p->volt_mv && p->volt_mv > g_ts.volt_mv) ? cp.pll_start : to_base;
    if (g_gl_base > to_base) /* ADR-0090 */
        g_gl_base = to_base;
    if (g_gl_base > cur)
        g_gl_base = cur;
    if (!g_ts.base_mhz) { /* a tuning without its own PLL: it runs the factory start */
        if (hold_base(mode, cur) != 0)
            return -1;
        g_ts.base_mhz = cur;
    }
    g_gl             = 1;
    g_gl_next        = now; /* the first step at the next tick */
    g_ramp_to        = 0;
    g_framp          = 0;
    g_ts.persistent  = 1;
    g_ts.unguarded   = ung(p->unguarded);
    g_ts.mode        = mode;
    g_ts.last_cmd_ms = now;
    sh_fan_profile_set(p->fan, mode, p->fan_fixed, p->fan_target);
    memset(&g_guard, 0, sizeof g_guard);
    osif_log(OSIF_LOG_OP,
            "SolarHash tune: profile \"%s\" glides from %d mV %d MHz: down to %d MHz, rail %d mV, "
            "up to %d MHz (%d MHz steps)",
            p->name, g_ts.volt_mv, cur, g_gl_base, p->volt_mv ? p->volt_mv : g_ts.volt_mv, to_base,
            SH_TUNE_FRAMP_MHZ);
    return 0;
}

/* shifts one step toward the target: dir -1 only those that go down, +1 only up; 1 sent */
static int glide_off_step(int dir)
{
    int16_t next[SH_TUNE_CHIPS];
    int     any = 0;
    for (int i = 0; i < SH_TUNE_CHIPS; i++) {
        int c = g_ts.off[i], t = g_gl_to.off[i], n = c;
        if (dir < 0 && t < c)
            n = c - SH_TUNE_FRAMP_MHZ < t ? t : c - SH_TUNE_FRAMP_MHZ;
        if (dir > 0 && t > c)
            n = c + SH_TUNE_FRAMP_MHZ > t ? t : c + SH_TUNE_FRAMP_MHZ;
        next[i] = (int16_t)n;
        any |= n != c;
    }
    if (!any)
        return 0;
    if (send_offsets(next) != 0)
        return -1;
    memcpy(g_ts.off, next, sizeof g_ts.off);
    return 1;
}

/* one glide step every SH_TUNE_FRAMP_MS; the rail by ramp_locked */
static void glide_locked(const mm_telem_t *t, uint8_t mode, uint64_t now)
{
    ramp_locked(t, now);
    if (now < g_gl_next)
        return;
    g_gl_next = now + SH_TUNE_FRAMP_MS;
    if (g_gl == 1) { /* down: the shifts first, then the PLL */
        int r = glide_off_step(-1);
        if (r)
            return; /* sent (or refused: again next time) */
        if (g_ts.base_mhz > g_gl_base) {
            int b = g_ts.base_mhz - SH_TUNE_FRAMP_MHZ < g_gl_base
                    ? g_gl_base
                    : g_ts.base_mhz - SH_TUNE_FRAMP_MHZ;
            if (hold_base(mode, b) == 0)
                g_ts.base_mhz = b;
            return;
        }
        g_gl  = 2;
        int v = g_gl_to.volt_mv;
        if (v && v < g_ts.volt_mv) { /* down at once (the frequency is already low) */
            if (mm_vf_set_volt((uint16_t)v) == 0)
                g_ts.volt_mv = v;
        } else if (v && v > g_ts.volt_mv) {
            g_ramp_to   = v; /* up in steps (ramp_locked) */
            g_ramp_next = now + SH_TUNE_RAMP_MS;
        } else if (!v && g_ts.volt_mv) { /* the target has no rail: Canaan regulates it again */
            mm_vf_set_volt_tune(1);
            g_ts.volt_mv = 0;
        }
        return;
    }
    if (g_gl == 2) {
        if (g_ramp_to)
            return;
        g_gl = 3;
        return;
    }
    /* up: the shifts first (the PLL is low), then the PLL; each step only with room */
    if (t->pout_w < 0)
        return;
    int to   = g_gl_to.base_mhz ? prof_base_now(&g_gl_to, 0) : g_ts.base_mhz;
    int full = !up_ok(t, now, g_framp_last, SH_TUNE_SLOW_FRAMP_MS);
    if (full && (g_ts.unguarded || !g_ts.persistent))
        return;
    if (!full && glide_off_step(+1)) {
        g_framp_last = now;
        return;
    }
    if (g_ts.base_mhz < to) {
        if (!full) {
            int b = g_ts.base_mhz + SH_TUNE_FRAMP_MHZ > to ? to : g_ts.base_mhz + SH_TUNE_FRAMP_MHZ;
            if (hold_base(mode, b) == 0) {
                g_ts.base_mhz = b;
                g_framp_last  = now;
            }
            return;
        }
        for (int i = 0; i < SH_TUNE_CHIPS; i++)
            if (g_ts.off[i] != g_gl_to.off[i])
                return;             /* guarded, the shifts not up yet: wait for room */
        g_low = to - g_ts.base_mhz; /* guarded: the rest stays under its point, as framp */
    }
    if (!g_gl_to.base_mhz)
        g_ts.base_mhz = 0; /* the factory PLL, not a setting of its own */
    g_gl = 0;
    osif_log(OSIF_LOG_OP, "SolarHash tune: profile \"%s\" reached in steps: %d mV, %d MHz (%d W)",
            g_gl_to.name, g_ts.volt_mv, g_ts.base_mhz, t->pout_w);
    guard_write_locked(now);
}

/* krok 116: what the tuning is meant to be – during a glide or a ramp its target, not the point it
 * passes now (21. 12.: a save during a switch stored 3730 mV instead of 3808) */
static void target_locked(sh_tune_profile *p)
{
    if (g_gl) {
        p->volt_mv  = g_gl_to.volt_mv;
        p->base_mhz = g_gl_to.base_mhz;
        memcpy(p->off, g_gl_to.off, sizeof p->off);
        return;
    }
    p->volt_mv  = g_ramp_to ? g_ramp_to : g_ts.volt_mv;
    p->base_mhz = g_framp ? g_framp_to : g_ts.base_mhz;
    memcpy(p->off, g_ts.off, sizeof p->off);
}

/* krok 116: a place as manual tuning: from what runs in steps, else from the factory */
static int edit_start_locked(const sh_tune_profile *sl, uint8_t mode, uint64_t now)
{
    sh_tune_profile p = *sl;
    if (g_ts.active && g_ts.mode != mode)
        revert_locked("slot edit");
    int bad = g_ts.active ? glide_start_locked(&p, mode, now) : prof_apply_locked(&p, mode, now, 0);
    if (bad) {
        if (g_ts.active)
            revert_locked("slot edit refused");
        return -1;
    }
    g_ts.persistent = 0; /* manual tuning: the watchdog applies until it is stored */
    return 0;
}

/* krok 116: a manual volt / freq / chip command during a glide changes where the glide goes; before,
 * the glide went on to the old target and the command was lost */
static mc_set_result glide_change_locked(const sh_tune_req *r, uint8_t mode, uint64_t now)
{
    sh_tune_profile p   = g_gl_to;
    sh_tune_state   nx  = g_ts;
    int             ung = g_ts.unguarded;
    nx.volt_mv          = p.volt_mv;
    nx.base_mhz         = p.base_mhz;
    memcpy(nx.off, p.off, sizeof nx.off);
    if (sh_tune_state_apply(&nx, r, mode, now) != 0)
        return refused_locked(r, MC_SET_ERR_ARG, "out of range for this work mode");
    if (r->kind == SH_TUNE_VOLT)
        p.volt_mv = r->a;
    if (r->kind == SH_TUNE_FREQ)
        p.base_mhz = r->a;
    memcpy(p.off, nx.off, sizeof p.off);
    if (glide_start_locked(&p, mode, now) != 0)
        return refused_locked(r, MC_SET_ERR_HW, "aging running or rail / PLL not controllable");
    g_ts.persistent = 0; /* the watchdog applies until it is stored */
    g_ts.unguarded  = ung;
    return MC_SET_OK;
}

/* ADR-0046: the slot commands of Low, Mid and High (set 0..2); n 0 = no profile (use-0) */
/* 0.8.15 (Libor 19. 12. 11:14: "dal jsem upravit profil a zase ho zrušil, a režim se přepnul"):
 * a profile chosen while a place of the same mode is being edited follows the edit at once, with
 * no factory in between (the rail and the PLL go from where they are); 1 done, 0 not editing,
 * -1 refused (the caller reverts as before) */
/* 0.8.25 krok 112: also from a running profile of the same mode to another – before, the switch
 * went through the factory and the new profile came 10 s later from the factory rail */
static int use_from_edit_locked(const sh_tune_profile *sl, int set, uint8_t mode, uint64_t now)
{
    int editing = !g_ts.persistent && g_edit && g_eset == set;
    int running = g_ts.persistent && g_run_set == set && g_ts.mode == mode;
    if (!sl || !sl->valid || !g_ts.active || !(editing || running) || sl->mode != mode)
        return 0;
    sh_tune_profile t, run = *with_tuned(set, active_slot(set), sl, &t); /* ADR-0051 */
    g_edit              = 0;
    g_eset              = -1;
    g_trips             = 0;
    g_prof_suspend      = 0;
    g_low               = 0;
    g_retry_at          = 0;
    if (glide_start_locked(&run, mode, now) != 0)
        return -1;
    g_rprof      = run;
    g_run_set    = set;
    g_state_set  = set;
    g_work_since = 0;
    osif_log(OSIF_LOG_OP, "SolarHash tune: %s, profile \"%s\" in steps from %d mV, %d MHz",
            editing ? "edit left" : "profile switched", run.name, g_ts.volt_mv, g_ts.base_mhz);
    guard_write_locked(now);
    profiles_write_locked();
    return 1;
}

static mc_set_result set_route_locked(const sh_tune_req *r, int set, int run, uint8_t mode,
        uint64_t now)
{
    int              n  = r->a;
    sh_tune_profile *sl = n ? &g_set[set][n - 1] : NULL;
    sh_tune_profile  t;
    char             d[SH_TUNE_PROFILE_TEXT_CAP];

    switch (r->kind) {
    case SH_TUNE_SLOT_STORE: {
        sh_tune_profile p;
        if (!g_ts.active || !sl)
            return MC_SET_ERR_STATE;
        memset(&p, 0, sizeof p);
        p.valid     = 1;
        p.mode      = mode;
        p.unguarded = !r->b;
        target_locked(&p); /* where it goes */
        snprintf(p.name, sizeof p.name, "%s", r->name);
        p.fan = 1; /* the fan as it runs now */
        sh_fan_profile_get(mode, &p.fan_fixed, &p.fan_target);
        if (set_commit_locked(set, n, &p, n) != 0)
            return MC_SET_ERR_HW;
        sh_fan_profile_set(1, mode, p.fan_fixed, p.fan_target);
        *sl             = p;
        g_sact[set]     = n;
        g_rprof         = p;
        g_run_set       = set;
        g_state_set     = set;
        g_edit          = 0;
        g_eset          = -1;
        g_trips         = 0;
        g_prof_suspend  = 0;
        g_low           = 0;
        g_retry_at      = 0;
        g_ts.persistent = 1;
        g_ts.unguarded  = ung(p.unguarded);
        g_ts.mode       = mode;
        memset(&g_guard, 0, sizeof g_guard);
        sh_tune_profile_log(&p, d, sizeof d);
        osif_log(OSIF_LOG_OP, "SolarHash tune: mode %d slot %d \"%s\" saved and running %s", set, n,
                p.name, d);
        return MC_SET_OK;
    }
    case SH_TUNE_SLOT_USE:
        if (sl && !sl->valid)
            return MC_SET_ERR_ARG;
        if (set_commit_locked(set, 0, NULL, n) != 0)
            return MC_SET_ERR_HW;
        g_sact[set] = n;
        if (set == run && n && use_from_edit_locked(sl, set, mode, now) == 1) {
            osif_log(OSIF_LOG_OP, "SolarHash tune: mode %d slot %d \"%s\" is its profile", set, n,
                    sl->name);
            return MC_SET_OK;
        }
        if (set == run) {
            if (g_ts.active)
                revert_locked(n ? "another profile of this mode" : "profile of this mode off");
            g_trips        = 0;
            g_prof_suspend = 0;
            g_low          = 0;
            g_retry_at     = 0;
            g_state_set    = set;
            if (n) /* applied by tick() in 10 s, from the rail it finds, in steps */
                g_work_since = now - (SH_TUNE_APPLY_DELAY_MS - SH_TUNE_BOOST_SOON_MS);
        }
        if (n)
            osif_log(OSIF_LOG_OP, "SolarHash tune: mode %d slot %d \"%s\" is its profile", set, n,
                    sl->name);
        else
            osif_log(OSIF_LOG_OP, "SolarHash tune: mode %d runs factory", set);
        return MC_SET_OK;
    case SH_TUNE_SLOT_EDIT:
        if (!sl || !sl->valid)
            return MC_SET_ERR_ARG;
        if (sl->mode != mode)
            return MC_SET_ERR_STATE;
        if (now < g_cool_until)
            return MC_SET_ERR_STATE;
        /* 0.8.15: from what runs (the rail and the PLL where they are), no factory in between.
         * 0.8.43: with its tuned chips – Libor raises the rail after the tuning and keeps them */
        if (edit_start_locked(with_tuned(set, n, sl, &t), mode, now) != 0)
            return MC_SET_ERR_HW;
        g_edit = n;
        g_eset = set;
        osif_log(OSIF_LOG_OP,
                "SolarHash tune: mode %d slot %d \"%s\" as manual tuning, rail %d -> %d mV", set, n,
                sl->name, g_ts.volt_mv, sl->volt_mv);
        return MC_SET_OK;
    case SH_TUNE_SLOT_NAME: {
        if (!sl || !sl->valid)
            return MC_SET_ERR_ARG;
        sh_tune_profile p = *sl;
        snprintf(p.name, sizeof p.name, "%s", r->name);
        if (set_commit_locked(set, n, &p, g_sact[set]) != 0)
            return MC_SET_ERR_HW;
        *sl = p;
        if (g_run_set == set && g_sact[set] == n)
            snprintf(g_rprof.name, sizeof g_rprof.name, "%s", p.name);
        osif_log(OSIF_LOG_OP, "SolarHash tune: mode %d slot %d renamed \"%s\"", set, n, p.name);
        return MC_SET_OK;
    }
    case SH_TUNE_SLOT_DROP: {
        if (!sl)
            return MC_SET_ERR_ARG;
        int was = g_sact[set] == n;
        if (set_commit_locked(set, n, NULL, was ? 0 : g_sact[set]) != 0)
            return MC_SET_ERR_HW;
        if (was) {
            g_sact[set] = 0;
            if (g_ts.active && g_ts.persistent && g_run_set == set)
                revert_locked("profile of this mode deleted");
        }
        memset(sl, 0, sizeof *sl);
        if (g_edit == n && g_eset == set) {
            g_edit = 0;
            g_eset = -1;
        }
        osif_log(OSIF_LOG_OP, "SolarHash tune: mode %d slot %d deleted", set, n);
        return MC_SET_OK;
    }
    default:
        return MC_SET_ERR_ARG;
    }
}

/* 0.8.5 (ADR-0034): the slot commands and guard-<0|1> */
static mc_set_result slot_route_locked(const sh_tune_req *r, uint8_t mode, uint64_t now)
{
    int              n = r->a;
    sh_tune_profile *sl, t;
    char             d[SH_TUNE_PROFILE_TEXT_CAP];

    if (r->kind == SH_TUNE_GUARD) {
        if (!g_ts.active || g_ts.persistent)
            return MC_SET_ERR_STATE; /* only manual tuning; a profile keeps its own */
        g_ts.unguarded    = ung(!r->a);
        g_ts.pout_over_ms = 0;
        g_ts.last_cmd_ms  = now;
        osif_log(OSIF_LOG_OP, "SolarHash tune: manual tuning %s",
                r->a ? "with the power guard" : "only 105 degC");
        return MC_SET_OK;
    }
    /* ADR-0046: a set of its own (Low, Mid, High) or the Boost; tuned and stored only in the
     * mode that runs */
    int run = set_now(mode), set = r->c ? r->c - 1 : run;
    if (set < 0)
        return MC_SET_ERR_STATE;
    if ((r->kind == SH_TUNE_SLOT_STORE || r->kind == SH_TUNE_SLOT_EDIT) && set != run)
        return MC_SET_ERR_STATE;
    /* ADR-0101: the mode has just changed, what runs is still the other mode's */
    if (r->kind == SH_TUNE_SLOT_STORE && g_ts.active && g_ts.mode != mode)
        return MC_SET_ERR_STATE;
    if (set != SH_TUNE_SET_BOOST) {
        mc_set_result res = set_route_locked(r, set, run, mode, now);
        if (res == MC_SET_OK) {
            guard_write_locked(now);
            profiles_write_locked();
        }
        return res;
    }
    if (n < 1 || n > SH_TUNE_SLOTS)
        return MC_SET_ERR_ARG; /* the Boost has no "use-0": boost-off or clear */
    sl = &g_slot[n - 1];
    switch (r->kind) {
    case SH_TUNE_SLOT_STORE: {
        /* the tuning exactly as it runs (Libor 11. 12.): the rail it ramps to, the frequency
         * and the offsets now; it becomes the Boost at once, without a new ramp */
        sh_tune_profile p;
        if (!g_ts.active)
            return MC_SET_ERR_STATE;
        memset(&p, 0, sizeof p);
        p.valid     = 1;
        p.mode      = mode;
        p.unguarded = !r->b;
        target_locked(&p); /* where it goes */
        snprintf(p.name, sizeof p.name, "%s", r->name);
        p.fan = 1; /* ADR-0046: the fan as it runs now */
        sh_fan_profile_get(mode, &p.fan_fixed, &p.fan_target);
        if (slots_commit_locked(n, &p, &p, n) != 0)
            return MC_SET_ERR_HW;
        sh_fan_profile_set(1, mode, p.fan_fixed, p.fan_target);
        if (!g_boost) {
            const char *bk[1] = { SH_TUNE_KEY_BOOST }, *bv[1] = { "on" };
            if (mm_cfgstore_commit(SH_SECT, bk, bv, 1) == 0)
                g_boost = 1;
        }
        *sl             = p;
        g_prof          = p;
        g_active        = n;
        g_edit          = 0;
        g_trips         = 0;
        g_prof_suspend  = 0;
        g_low           = 0;
        g_retry_at      = 0;
        g_ts.persistent = 1;
        g_ts.unguarded  = ung(p.unguarded);
        g_ts.mode       = mode;
        g_rprof         = p; /* ADR-0046 */
        g_run_set       = SH_TUNE_SET_BOOST;
        g_state_set     = SH_TUNE_SET_BOOST;
        g_eset          = -1;
        memset(&g_guard, 0, sizeof g_guard);
        sh_tune_profile_log(&p, d, sizeof d);
        osif_log(OSIF_LOG_OP, "SolarHash tune: slot %d \"%s\" saved and running %s", n, p.name, d);
        break;
    }
    case SH_TUNE_SLOT_USE:
        if (!sl->valid)
            return MC_SET_ERR_ARG;
        if (slots_commit_locked(0, NULL, sl, n) != 0)
            return MC_SET_ERR_HW;
        /* ADR-0046: the Boost's profile only; a switch to the Boost is the page's (boost-on) */
        g_prof   = *sl;
        g_active = n;
        if (run == SH_TUNE_SET_BOOST &&
                use_from_edit_locked(sl, SH_TUNE_SET_BOOST, mode, now) == 1) {
            osif_log(OSIF_LOG_OP, "SolarHash tune: slot %d \"%s\" is the Boost", n, sl->name);
            break;
        }
        if (run == SH_TUNE_SET_BOOST) {
            if (g_ts.active)
                revert_locked("another Boost profile");
            g_trips        = 0;
            g_prof_suspend = 0;
            g_low          = 0;
            g_retry_at     = 0;
            g_state_set    = SH_TUNE_SET_BOOST;
            /* applied by tick() in 10 s when the mode runs, from the rail it finds, in steps */
            g_work_since = now - (SH_TUNE_APPLY_DELAY_MS - SH_TUNE_BOOST_SOON_MS);
        }
        osif_log(OSIF_LOG_OP, "SolarHash tune: slot %d \"%s\" is the Boost", n, sl->name);
        break;
    case SH_TUNE_SLOT_EDIT:
        if (!sl->valid)
            return MC_SET_ERR_ARG;
        if (sl->mode != mode)
            return MC_SET_ERR_STATE; /* the work mode of the slot must run */
        if (now < g_cool_until)
            return MC_SET_ERR_STATE;
        /* 0.8.15: from what runs (the rail and the PLL where they are), no factory in between */
        if (edit_start_locked(with_tuned(SH_TUNE_SET_BOOST, n, sl, &t), mode, now) != 0)
            return MC_SET_ERR_HW;
        g_edit = n;
        g_eset = SH_TUNE_SET_BOOST;
        osif_log(OSIF_LOG_OP, "SolarHash tune: slot %d \"%s\" as manual tuning, rail %d -> %d mV",
                n, sl->name, g_ts.volt_mv, sl->volt_mv);
        break;
    case SH_TUNE_SLOT_NAME:
        if (!sl->valid)
            return MC_SET_ERR_ARG;
        {
            sh_tune_profile p = *sl;
            snprintf(p.name, sizeof p.name, "%s", r->name);
            if (slots_commit_locked(n, &p, NULL, g_active) != 0)
                return MC_SET_ERR_HW;
            *sl = p;
        }
        osif_log(OSIF_LOG_OP, "SolarHash tune: slot %d renamed \"%s\"", n, sl->name);
        break;
    case SH_TUNE_SLOT_DROP:
        if (g_active == n) { /* the running Boost is deleted with it */
            sh_tune_profile off;
            memset(&off, 0, sizeof off);
            if (slots_commit_locked(n, NULL, &off, 0) != 0)
                return MC_SET_ERR_HW;
            g_prof   = off;
            g_active = 0;
            if (g_ts.active && g_ts.persistent && g_run_set == SH_TUNE_SET_BOOST)
                revert_locked("Boost profile deleted");
            g_low      = 0;
            g_retry_at = 0;
            guard_write_locked(now);
        } else if (slots_commit_locked(n, NULL, NULL, g_active) != 0) {
            return MC_SET_ERR_HW;
        }
        memset(sl, 0, sizeof *sl);
        if (g_edit == n && g_eset == SH_TUNE_SET_BOOST) {
            g_edit = 0;
            g_eset = -1;
        }
        osif_log(OSIF_LOG_OP, "SolarHash tune: slot %d deleted", n);
        break;
    default:
        return MC_SET_ERR_ARG;
    }
    guard_write_locked(now);
    profiles_write_locked();
    return MC_SET_OK;
}

/* ADR-0051: one record to the flash ("none" = deleted) */
static int tuned_put_locked(int set, int slot, int nth, const sh_tune_run *r)
{
    char        txt[SH_TUNE_RUN_TEXT_CAP], key[24];
    const char *keys[1], *vals[1];
    if (sh_tune_run_format(r, txt, sizeof txt) != 0)
        return -1;
    tuned_key(set, slot, nth, key, sizeof key);
    keys[0] = key;
    vals[0] = txt;
    if (mm_cfgstore_commit(SH_SECT, keys, vals, 1) != 0)
        return -1;
    g_tuned[set][slot][nth] = *r;
    return 0;
}

/* ADR-0067: nth on and the others off, -1 all off. Off goes first: cut between the two, the
 * profile runs as it was saved */
static int tuned_select_locked(int set, int slot, int nth)
{
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < SH_TUNE_TUNED_MAX; i++) {
            sh_tune_run r = g_tuned[set][slot][i];
            if (!r.valid || (i == nth) != pass || (r.on != 0) == pass)
                continue;
            r.on = pass;
            if (tuned_put_locked(set, slot, i, &r) != 0)
                return -1;
        }
    return 0;
}

static int tuned_drop_locked(int set, int slot, int nth)
{
    sh_tune_run none;
    memset(&none, 0, sizeof none);
    return tuned_put_locked(set, slot, nth, &none);
}

/* a place for a new one, -1 all taken */
static int tuned_free(int set, int slot)
{
    for (int i = 0; i < SH_TUNE_TUNED_MAX; i++)
        if (!g_tuned[set][slot][i].valid)
            return i;
    return -1;
}

static int tuned_rail(const sh_tune_run *t)
{
    return t->rail ? t->rail : t->volt_mv;
}

/* ADR-0067: the tuning ended. Its new one that is the same as another one or as the profile itself
 * goes; what runs does not change by it */
static int tuned_done_locked(int set, int slot, const sh_tune_profile *p)
{
    int on = tuned_on(set, slot);
    if (on < 0)
        return 0;
    const sh_tune_run t = g_tuned[set][slot][on];
    for (int i = 0; i < SH_TUNE_TUNED_MAX; i++) {
        const sh_tune_run *o = &g_tuned[set][slot][i];
        if (i != on && tuned_fits(o, p) && tuned_rail(o) == tuned_rail(&t) &&
                !memcmp(o->off, t.off, sizeof t.off))
            return tuned_select_locked(set, slot, i) || tuned_drop_locked(set, slot, on) ? -1 : 0;
    }
    if (tuned_rail(&t) == p->volt_mv && !memcmp(t.off, p->off, sizeof t.off))
        return tuned_drop_locked(set, slot, on);
    return 0;
}

/* ADR-0053 (Libor 22. 12.: chip tuning on whatever is active): a factory mode has no profile to
 * hang the tuned chips on, so what runs now – its rail and the factory PLL – is kept in a free
 * place of the mode as "Tovární" and applied the same way as a chosen place */
static mc_set_result tuned_base_locked(int set, uint8_t mode, uint64_t now)
{
    if (parent_profile(set))
        return MC_SET_OK; /* a stored profile: it runs, or will */
    if (g_ts.active || now < g_cool_until)
        return MC_SET_ERR_STATE; /* manual tuning: the user's to save first */
    int                    boost  = set == SH_TUNE_SET_BOOST;
    const sh_tune_profile *places = boost ? g_slot : g_set[set];
    int                    n      = 0;
    for (int i = 0; i < SH_TUNE_SLOTS && !n; i++)
        if (!places[i].valid)
            n = i + 1;
    if (!n)
        return MC_SET_ERR_STATE; /* all five places taken */
    mm_periph  per;
    cali_param cp;
    memset(&per, 0, sizeof per);
    mm_vf_snapshot(&per);
    mode_cali(mode, &cp);
    if (per.rail_mv < SH_TUNE_VOLT_MIN || !cp.pll_start)
        return MC_SET_ERR_HW;

    sh_tune_profile p;
    memset(&p, 0, sizeof p);
    p.valid    = 1;
    p.mode     = mode;
    p.volt_mv  = per.rail_mv;
    p.base_mhz = cp.pll_start;
    snprintf(p.name, sizeof p.name, "%s", "Tovární");
    if (boost) {
        if (slots_commit_locked(n, &p, &p, n) != 0)
            return MC_SET_ERR_HW;
        g_slot[n - 1] = p;
        g_prof        = p;
        g_active      = n;
    } else {
        if (set_commit_locked(set, n, &p, n) != 0)
            return MC_SET_ERR_HW;
        g_set[set][n - 1] = p;
        g_sact[set]       = n;
    }
    g_trips        = 0;
    g_prof_suspend = 0;
    g_low          = 0;
    g_retry_at     = 0;
    g_state_set    = set;
    /* applied by tick() in 10 s, from the rail it finds */
    g_work_since = now - (SH_TUNE_APPLY_DELAY_MS - SH_TUNE_BOOST_SOON_MS);
    profiles_write_locked();
    osif_log(OSIF_LOG_OP, "SolarHash tune: factory of mode %d kept as slot %d (%d mV %d MHz)", mode,
            n, p.volt_mv, p.base_mhz);
    return MC_SET_OK;
}

/* 0.8.51 (Libor 23. 12. 23:56: "dal jsem vypnout … a nic"): on / off / drop of a named profile and
 * which of its tuned ones (ADR-0067); 1 = it changes what runs, the ordinary way does it (*nth) */
static int tuned_place_locked(const sh_tune_req *r, uint8_t mode, int *nth, mc_set_result *res)
{
    int set = r->c - 1, slot = r->b % SH_TUNE_TUNED_NTH, n = r->b / SH_TUNE_TUNED_NTH - 1;
    if (n < 0)
        n = tuned_cur(set, slot);
    const sh_tune_profile *p = !slot                     ? &g_prof
            : set == SH_TUNE_SET_BOOST ? &g_slot[slot - 1]
                                       : &g_set[set][slot - 1];
    *nth                     = n;
    *res                     = MC_SET_ERR_ARG;
    int fits                 = p->valid && tuned_fits(&g_tuned[set][slot][n], p);
    /* ADR-0082: one of the search's Boost can be deleted while another result is in its place */
    if (!fits && !(!slot && r->a == SH_TUNE_TUNED_DROP && g_tuned[set][slot][n].valid))
        return 0;
    if (fits && set == set_now(mode) && slot == active_slot(set) && !g_plain &&
            (r->a == SH_TUNE_TUNED_ON || g_tuned[set][slot][n].on))
        return 1;
    int rc = 0;
    if (r->a == SH_TUNE_TUNED_DROP)
        rc = tuned_drop_locked(set, slot, n);
    else if (r->a == SH_TUNE_TUNED_ON)
        rc = tuned_select_locked(set, slot, n);
    else if (g_tuned[set][slot][n].on)
        rc = tuned_select_locked(set, slot, -1);
    *res = rc ? MC_SET_ERR_HW : MC_SET_OK;
    osif_log(OSIF_LOG_OP, "SolarHash tune: tuned chips %d of set %d slot %d %s, not what runs",
            n + 1, set, slot,
            r->a == SH_TUNE_TUNED_DROP         ? "deleted"
                    : g_tuned[set][slot][n].on ? "on"
                                               : "off");
    profiles_write_locked();
    return 0;
}

/* ADR-0051: tuned-on / off / keep / back / drop – always the profile of the mode that runs */
/* nth: which of its tuned ones, -1 the current one (ADR-0067) */
static mc_set_result tuned_route_locked(int what, int nth, uint8_t mode, uint64_t now)
{
    int set = set_now(mode);
    if (what == SH_TUNE_TUNED_BASE)
        return set >= 0 ? tuned_base_locked(set, mode, now) : MC_SET_ERR_STATE;
    const sh_tune_profile *p = set >= 0 ? parent_profile(set) : NULL;
    if (!p)
        return MC_SET_ERR_STATE;
    int         slot = active_slot(set);
    sh_tune_run nt;

    if (what == SH_TUNE_TUNED_DONE) {
        if (tuned_done_locked(set, slot, p) != 0)
            return MC_SET_ERR_HW;
        profiles_write_locked();
        return MC_SET_OK;
    }
    if (what == SH_TUNE_TUNED_KEEP || what == SH_TUNE_TUNED_NEW) {
        /* ADR-0067: into the one that is on; a new one has its own place, the others stay */
        int to = what == SH_TUNE_TUNED_KEEP ? tuned_on(set, slot) : -1;
        if (to >= 0 && !tuned_fits(&g_tuned[set][slot][to], p))
            to = -1; /* ADR-0082: it belongs to another automatic result: not overwritten */
        if (to < 0)
            to = tuned_free(set, slot);
        if (to < 0 || (what == SH_TUNE_TUNED_NEW && (g_edit || g_low)))
            return MC_SET_ERR_STATE;
        /* the offsets as they run: only on top of this very profile. 0.8.48: the user's edit of the
         * tuned one is saved like a profile, where it goes, not the step it passes now */
        int             ed = g_edit != 0;
        sh_tune_profile at = *p;
        target_locked(&at);
        if (!g_ts.active || (!ed && (g_gl || g_ramp_to || g_framp)) || g_run_set != set ||
                g_ts.mode != mode || at.volt_mv <= 0 ||
                (ed && (g_edit != slot || at.base_mhz != p->base_mhz)))
            return MC_SET_ERR_STATE;
        memset(&nt, 0, sizeof nt);
        nt.valid    = 1;
        nt.set      = set;
        nt.slot     = slot;
        nt.on       = 1;
        nt.volt_mv  = p->volt_mv;
        nt.rail     = (int16_t)at.volt_mv; /* ADR-0064 */
        nt.base_mhz = p->base_mhz;
        memcpy(nt.parent, p->off, sizeof nt.parent);
        memcpy(nt.off, at.off, sizeof nt.off);
        if (tuned_select_locked(set, slot, tuned_on(set, slot) == to ? to : -1) != 0 ||
                tuned_put_locked(set, slot, to, &nt) != 0)
            return MC_SET_ERR_HW;
        g_rprof = *p;
        memcpy(g_rprof.off, nt.off, sizeof g_rprof.off);
        g_rprof.volt_mv = nt.rail;
        if (ed) { /* the edit ran without the guard of the profile and may have changed the fan */
            g_ts.unguarded = ung(p->unguarded);
            memset(&g_guard, 0, sizeof g_guard);
            sh_fan_profile_set(p->fan, mode, p->fan_fixed, p->fan_target);
        }
        g_ts.persistent = 1;
        g_edit          = 0;
        g_eset          = -1;
        profiles_write_locked();
        guard_write_locked(now);
        osif_log(OSIF_LOG_OP, "SolarHash tune: tuned chips %d of set %d slot %d kept", to + 1, set,
                slot);
        return MC_SET_OK;
    }
    if (nth < 0)
        nth = tuned_cur(set, slot);
    if ((what == SH_TUNE_TUNED_ON || what == SH_TUNE_TUNED_OFF) &&
            !tuned_fits(&g_tuned[set][slot][nth], p))
        return MC_SET_ERR_ARG;
    if (what != SH_TUNE_TUNED_BACK) {
        if (what == SH_TUNE_TUNED_DROP
                        ? tuned_drop_locked(set, slot, nth) != 0
                        : tuned_select_locked(set, slot, what == SH_TUNE_TUNED_ON ? nth : -1) != 0)
            return MC_SET_ERR_HW;
        osif_log(OSIF_LOG_OP, "SolarHash tune: tuned chips %d of set %d slot %d %s", nth + 1, set,
                slot,
                what == SH_TUNE_TUNED_DROP         ? "deleted"
                        : what == SH_TUNE_TUNED_ON ? "on"
                                                   : "off");
    }
    /* what is stored now, in steps from what runs; after a safety the tick applies it */
    if (g_ts.active && g_ts.mode == mode && !g_prof_suspend) {
        sh_tune_profile t, run = *set_profile(set, &t);
        g_edit              = 0;
        g_eset              = -1;
        g_low               = 0;
        if (glide_start_locked(&run, mode, now) != 0)
            revert_locked("tuned chips: rail not controllable");
        else {
            g_rprof     = run;
            g_run_set   = set;
            g_state_set = set;
        }
    }
    profiles_write_locked();
    guard_write_locked(now);
    return MC_SET_OK;
}

/* ADR-0084: the owner's limit for the search and its Boost. Higher: the next search uses it, the Boost
 * that runs stays at its point. Lower: the guard brings the running one down in steps */
static mc_set_result limit_route_locked(int w, uint64_t now)
{
    if (w > SH_TUNE_LIMIT_MIN && !raise_ok())
        return MC_SET_ERR_STATE;
    if (limit_store_locked(w) != 0)
        return MC_SET_ERR_HW;
    if (w < g_limit)
        g_wide_until = now + SH_TUNE_WIDE_DOWN_MS;
    g_limit = w;
    memset(&g_guard, 0, sizeof g_guard);
    supply_write_locked();
    profiles_write_locked();
    osif_log(OSIF_LOG_OP, "SolarHash tune: limit of the search %d W, set by the owner", w);
    return MC_SET_OK;
}

/* ADR-0070: the owner's answer about the supply; what runs follows at once */
static mc_set_result supply_route_locked(int strong, uint8_t mode, uint64_t now)
{
    if (supply_store_locked(strong) != 0)
        return MC_SET_ERR_HW;
    g_strong = strong;
    if (!strong && g_limit != SH_TUNE_LIMIT_MIN) { /* ADR-0084: a new confirmation starts low */
        if (limit_store_locked(SH_TUNE_LIMIT_MIN) != 0)
            osif_log(OSIF_LOG_WARN, "SolarHash tune: the limit not stored");
        g_limit = SH_TUNE_LIMIT_MIN;
    }
    supply_write_locked();
    osif_log(OSIF_LOG_OP, "SolarHash tune: supply %s, confirmed by the owner",
            strong ? "over 140 W" : "original, 140 W");
    memset(&g_guard, 0, sizeof g_guard);
    sh_tune_profile        t;
    const sh_tune_profile *p = set_profile(set_now(mode), &t);
    if (g_ts.active && !g_ts.persistent)
        g_ts.unguarded = 0; /* a manual tuning asks again (guard-0) */
    else if (g_ts.active && p && !strong)
        g_ts.unguarded = 0; /* the guard brings it down in steps */
    else if (g_ts.active && p && g_ts.mode == mode && !g_prof_suspend && p->unguarded) {
        sh_tune_profile run = *p;
        g_low               = 0;
        if (glide_start_locked(&run, mode, now) != 0)
            revert_locked("supply: rail not controllable");
        else
            g_rprof = run;
    }
    guard_write_locked(now);
    profiles_write_locked();
    return MC_SET_OK;
}

mc_set_result sh_tune_route(uint16_t op, const struct mc_ctrl_cmd *c)
{
    const sh_tune_req *r    = &c->v.sh_tune;
    uint8_t            mode = mm_workmode_running();
    uint64_t           now  = osif_now_ms();
    mc_set_result      res  = MC_SET_OK;
    char               d[SH_TUNE_PROFILE_TEXT_CAP];

    (void)op;
    pthread_mutex_lock(&g_tl);
    if (!g_prof_loaded)
        prof_load_locked();
    paid_refresh_locked(now);
    source_refresh_locked();
    if (g_plain && raises_power(r->kind) && !(r->kind == SH_TUNE_TUNED && r->c)) {
        res = refused_locked(r, MC_SET_ERR_STATE, "supply without PD: not proven strong enough");
        pthread_mutex_unlock(&g_tl);
        return res;
    }
    if (r->kind == SH_TUNE_SRC_TEST) { /* ADR-0056 */
        pthread_mutex_unlock(&g_tl);
        if (!g_no_pd)
            return MC_SET_ERR_STATE;
        sh_src_again();
        return MC_SET_OK;
    }
    if (r->kind == SH_TUNE_SUPPLY) { /* ADR-0070 */
        res = supply_route_locked(r->a != 0, mode, now);
        pthread_mutex_unlock(&g_tl);
        return res;
    }
    if (r->kind == SH_TUNE_LIMIT) { /* ADR-0084 */
        res = limit_route_locked(r->a, now);
        pthread_mutex_unlock(&g_tl);
        return res;
    }
    if (r->kind == SH_TUNE_MARK) {
        g_stamp.mark = r->a;
        g_job_until  = g_ts.active && g_ts.persistent ? 0 : now + SH_TUNE_JOB_HOLD_MS;
        g_job_run    = g_job_until != 0; /* ADR-0084 */
        stamp_write_locked();
        pthread_mutex_unlock(&g_tl);
        return MC_SET_OK;
    }
    if (r->kind != SH_TUNE_PING && r->kind != SH_TUNE_VOLT && r->kind != SH_TUNE_FREQ &&
            r->kind != SH_TUNE_CHIP) {
        g_job_until = g_job_run = 0; /* the job's end, or the user asks for something else */
        g_ct_run    = r->kind == SH_TUNE_TUNED &&
                (r->a == SH_TUNE_TUNED_BASE || r->a == SH_TUNE_TUNED_NEW ||
                        r->a == SH_TUNE_TUNED_KEEP);
    }
    if (r->kind == SH_TUNE_TUNED) {  /* ADR-0051 */
        int nth = -1;
        if (!r->c || tuned_place_locked(r, mode, &nth, &res))
            res = tuned_route_locked(r->a, nth, mode, now);
        pthread_mutex_unlock(&g_tl);
        return res;
    }
    if (r->kind == SH_TUNE_SAVE) {
        sh_tune_profile p;
        memset(&p, 0, sizeof p);
        if (!g_ts.active) {
            pthread_mutex_unlock(&g_tl);
            return MC_SET_ERR_ARG; /* nothing tuned: use "clear" to delete the profile */
        }
        p.valid = 1;
        p.mode  = mode;
        target_locked(&p);
        p.unguarded = 0; /* ADR-0052: the Boost of the search, from no slot, with its guard */
        if (slots_commit_locked(0, NULL, &p, 0) != 0) {
            pthread_mutex_unlock(&g_tl);
            return MC_SET_ERR_HW;
        }
        if (!g_boost) {
            const char *bk[1] = { SH_TUNE_KEY_BOOST }, *bv[1] = { "on" };
            if (mm_cfgstore_commit(SH_SECT, bk, bv, 1) == 0)
                g_boost = 1; /* a profile just saved is meant to run */
        }
        g_prof          = p;
        g_rprof         = p; /* ADR-0046: the Boost runs it (save puts the Boost on) */
        g_run_set       = SH_TUNE_SET_BOOST;
        g_state_set     = SH_TUNE_SET_BOOST;
        g_active        = 0;
        g_edit          = 0;
        g_eset          = -1;
        g_trips         = 0;
        g_prof_suspend  = 0;
        g_ts.persistent = 1;
        g_ts.unguarded  = 0;
        g_low           = 0; /* 0.7.11: a new point, checked by whoever saved it */
        g_retry_at      = 0;
        memset(&g_guard, 0, sizeof g_guard);
        guard_write_locked(now);
        profiles_write_locked();
        sh_tune_profile_log(&g_prof, d, sizeof d);
        osif_log(OSIF_LOG_OP, "SolarHash tune: profile saved %s", d);
        pthread_mutex_unlock(&g_tl);
        return MC_SET_OK;
    }
    if (r->kind == SH_TUNE_CLEAR) {
        sh_tune_profile off;
        memset(&off, 0, sizeof off);
        if (slots_commit_locked(0, NULL, &off, 0) != 0) {
            pthread_mutex_unlock(&g_tl);
            return MC_SET_ERR_HW;
        }
        g_prof   = off;
        g_active = 0; /* 0.8.5: the slots stay */
        if (g_ts.active)
            revert_locked("profile cleared");
        g_low          = 0;
        g_retry_at     = 0;
        g_prof_suspend = 0;
        guard_write_locked(now);
        profiles_write_locked();
        osif_log(OSIF_LOG_OP, "SolarHash tune: profile cleared");
        pthread_mutex_unlock(&g_tl);
        return MC_SET_OK;
    }
    if (r->kind == SH_TUNE_BOOST_ON || r->kind == SH_TUNE_BOOST_OFF) {
        int         on    = r->kind == SH_TUNE_BOOST_ON;
        const char *bk[1] = { SH_TUNE_KEY_BOOST }, *bv[1] = { on ? "on" : "off" };
        if (mm_cfgstore_commit(SH_SECT, bk, bv, 1) != 0) {
            pthread_mutex_unlock(&g_tl);
            return MC_SET_ERR_HW;
        }
        /* ADR-0046: High <-> Boost in work mode 2 is a switch of the mode – any tuning goes,
         * the new one's own profile follows (a boost-on that changes nothing keeps it) */
        if (mode == 2 && on != g_boost && g_ts.active)
            revert_locked(on ? "boost on" : "boost off");
        else if (!on && g_ts.active && g_ts.persistent && g_run_set == SH_TUNE_SET_BOOST)
            revert_locked("boost off");
        if (mode == 2 && on != g_boost) { /* the guard and the trips were the other mode's */
            g_low       = 0;
            g_trips     = 0;
            g_state_set = on ? SH_TUNE_SET_BOOST : 2;
        }
        g_boost = on;
        if (on) {
            g_prof_suspend = 0;
            g_trips        = 0;
            g_retry_at     = 0; /* 0.7.11: the user wants it now (g_low is kept) */
            /* already mining in the profile's mode: apply in 10 s, not after 2 min */
            g_work_since = now - (SH_TUNE_APPLY_DELAY_MS - SH_TUNE_BOOST_SOON_MS);
        } else if (mode == 2) { /* High's own profile (if any) in 10 s */
            g_prof_suspend = 0;
            g_retry_at     = 0;
            g_work_since   = now - (SH_TUNE_APPLY_DELAY_MS - SH_TUNE_BOOST_SOON_MS);
        }
        profiles_write_locked(); /* ADR-0046: "run" changed */
        osif_log(OSIF_LOG_OP, "SolarHash tune: boost %s", on ? "on" : "off");
        guard_write_locked(now);
        pthread_mutex_unlock(&g_tl);
        return MC_SET_OK;
    }
    if (r->kind >= SH_TUNE_SLOT_STORE && r->kind <= SH_TUNE_GUARD) {
        res = slot_route_locked(r, mode, now);
        pthread_mutex_unlock(&g_tl);
        return res;
    }
    if (r->kind == SH_TUNE_OFF) {
        if (g_ts.active)
            revert_locked("sh-tune off");
        pthread_mutex_unlock(&g_tl);
        return MC_SET_OK;
    }
    if (r->kind == SH_TUNE_PING) {
        sh_tune_state_apply(&g_ts, r, mode, now);
        pthread_mutex_unlock(&g_tl);
        return MC_SET_OK;
    }
    if (now < g_cool_until &&
            (r->kind == SH_TUNE_VOLT || r->kind == SH_TUNE_FREQ || r->kind == SH_TUNE_CHIP)) {
        res = refused_locked(r, MC_SET_ERR_STATE, "factory behaviour came back just now");
        pthread_mutex_unlock(&g_tl);
        return res;
    }
    if (g_gl && (r->kind == SH_TUNE_VOLT || r->kind == SH_TUNE_FREQ || r->kind == SH_TUNE_CHIP)) {
        res = glide_change_locked(r, mode, now);
        pthread_mutex_unlock(&g_tl);
        return res;
    }
    sh_tune_state next  = g_ts;
    int           vramp = -1; /* 0.8.5: rail to ramp to after a volt command, -1 no change */
    if (sh_tune_state_apply(&next, r, mode, now) != 0) {
        res = refused_locked(r, MC_SET_ERR_ARG, "out of range for this work mode");
        pthread_mutex_unlock(&g_tl);
        return res;
    }
    switch (r->kind) {
    case SH_TUNE_VOLT: {
        /* 0.8.5 (ADR-0034): more than a step up goes in rail steps 10 s apart (as a profile),
         * down at once; the search sends single steps, so it is as before */
        int from = g_ts.volt_mv, first = r->a;
        if (!from) {
            mm_periph per;
            memset(&per, 0, sizeof per);
            mm_vf_snapshot(&per);
            from = per.rail_mv;
        }
        if (from >= SH_TUNE_VOLT_MIN && r->a > from + SH_TUNE_RAMP_MV + SH_TUNE_RAMP_MV / 2)
            first = from + SH_TUNE_RAMP_MV;
        mm_vf_set_volt_tune(0);
        if (mm_vf_set_volt((uint16_t)first) != 0) {
            if (!g_ts.volt_mv)
                mm_vf_set_volt_tune(1);
            res = MC_SET_ERR_HW; /* aging running or rail not controllable */
        } else {
            next.volt_mv = first;
            vramp        = first < r->a ? r->a : 0;
        }
        break;
    }
    case SH_TUNE_FREQ:
        if (hold_base(mode, r->a) != 0)
            res = MC_SET_ERR_HW;
        break;
    case SH_TUNE_CHIP:
        if (send_offsets(next.off) != 0)
            res = MC_SET_ERR_HW;
        break;
    default:
        break;
    }
    if (res != MC_SET_OK)
        refused_locked(r, res, "aging running or rail / PLL not controllable");
    if (res == MC_SET_OK) {
        next.persistent = 0; /* a manual change: the watchdog applies until "save" */
        g_ts            = next;
        if (vramp >= 0) { /* 0.8.5: a volt command sets the ramp; freq / chip leave it going */
            g_ramp_to   = vramp;
            g_ramp_next = now + SH_TUNE_RAMP_MS;
            g_ramp_last = now; /* the first step went with the command */
        }
        sh_tune_describe_state(&g_ts, d, sizeof d);
        osif_log(OSIF_LOG_OP, "SolarHash tune: %s%s", d, g_ts.unguarded ? " only-105C" : "");
        if (g_ramp_to && vramp > 0)
            osif_log(OSIF_LOG_OP, "SolarHash tune: rail to %d mV in %d mV steps", g_ramp_to,
                    SH_TUNE_RAMP_MV);
    }
    pthread_mutex_unlock(&g_tl);
    return res;
}

/* krok 84: tune_tick fills the black box sample (bb) under the lock, sh_tune_tick writes it */
static void tune_tick(sh_bbox_rec *bb)
{
    mm_telem_t  t;
    const char *why;
    char        trip[80] = ""; /* 0.7.3: a power or temperature trip for the health record */

    pthread_mutex_lock(&g_tl);
    if (!g_prof_loaded)
        prof_load_locked();
    uint8_t  mode = mm_workmode_running();
    uint64_t now  = osif_now_ms();
    paid_refresh_locked(now);
    source_refresh_locked();
    if (g_plain && g_ts.active)
        revert_locked("supply without PD");
    int set = set_now(mode); /* ADR-0046 */
    mm_telem_get(&t);
    {
        mm_periph per;
        memset(&per, 0, sizeof per);
        mm_vf_snapshot(&per);
        memset(bb, 0, sizeof *bb);
        bb->t       = (long long)time(NULL);
        bb->w       = t.pout_w;
        g_w_x10     = pw_x10(&per, t.pout_w);
        bb->vin_mv  = per.ps_vout_mv ? per.ps_vout_mv : t.ps_vout_mv;
        bb->iin_ma  = per.ps_iout_ma; /* raw count, 1/PS_IOUT_PER_A A */
        bb->rail_mv = per.rail_mv;
        bb->pll     = g_ts.active ? g_ts.base_mhz : 0;
        bb->tmax    = t.tmax;
        bb->fan     = per.fan_pct > 0 || !sh_fan_duty_pct ? per.fan_pct : sh_fan_duty_pct();
        bb->state   = !g_ts.active   ? SH_BBOX_FACTORY
                  : !g_ts.persistent ? SH_BBOX_MANUAL
                  : g_ramp_to        ? SH_BBOX_RAMP
                  : g_framp || g_gl  ? SH_BBOX_FRAMP
                                     : SH_BBOX_PROF;
    }
    /* ADR-0046: a profile of another mode never runs on (the work mode change trips it below;
     * High <-> Boost is the same work mode) */
    if (g_ts.active && g_ts.persistent && g_run_set != set)
        revert_locked("another mode runs");
    if (!g_ts.active && set != g_state_set) { /* the guard and the trips were the other mode's */
        if (g_state_set >= 0) {
            g_low          = 0;
            g_retry_at     = 0;
            g_prof_suspend = 0;
            g_trips        = 0;
            g_work_since   = 0;
            guard_write_locked(now);
        }
        g_state_set = set;
        profiles_write_locked(); /* "run" for the page */
    }
    sh_tune_profile        own; /* ADR-0101 */
    const sh_tune_profile *cur = set_profile(set, &own);
    if (!g_ts.active)
        g_on_search = 0;
    guard_write_locked(now); /* written only on a change */
    /* krok 77 (Libor 18. 12. 20:02): editing a stored profile of the running mode never runs out */
    g_ts.editing = g_edit > 0 && g_eset == set && !g_ts.persistent;
    if (g_ts.active) {
        if (g_ts.persistent) /* ADR-0084 */
            g_on_search = is_search_boost();
        g_ts.wide = wide_now(now);
        why = sh_tune_safety(&g_ts, t.tmax, t.pout_w, sh_tune_pout_limit(mm_power_budget()), mode,
                now);
        if (why) {
            int was_profile = g_ts.persistent, mode_change = mode != g_ts.mode;
            if (strstr(why, "power") || strstr(why, "hottest"))
                snprintf(trip, sizeof trip, "%s (%d W, %d degC)", why, t.pout_w, t.tmax);
            revert_locked(why);
            g_cool_until = now + SH_TUNE_COOLDOWN_MS;
            if (was_profile && !mode_change) { /* a mode switch is the user's: re-apply later */
                /* 0.8.5 (ADR-0034): unguarded – only a temperature trip; unchanged in 10 min */
                if (trip[0] && ung(g_rprof.unguarded) && ++g_trips < SH_TUNE_UNGUARDED_TRIPS) {
                    g_retry_at = now + SH_TUNE_RETRY_MS;
                    osif_log(OSIF_LOG_OP,
                            "SolarHash tune: Boost (only 105 degC) again in %d min, trip %d of %d",
                            SH_TUNE_RETRY_MS / 60000, g_trips, SH_TUNE_UNGUARDED_TRIPS);
                } else if (trip[0] && ung(g_rprof.unguarded)) {
                    g_prof_suspend = 1;
                    osif_log(OSIF_LOG_OP,
                            "SolarHash tune: profile suspended after %d temperature trips until "
                            "restart, save or boost-on",
                            g_trips);
                }
                /* 0.7.11 (ADR-0028): a power or temperature trip – again in 10 min, lower */
                else if (trip[0]) { /* krok 117: always, never "off until a restart" */
                    if (g_rprof.base_mhz && g_low < SH_TUNE_LOW_MAX)
                        g_low += SH_TUNE_LOW_MAX - g_low < SH_TUNE_TRIP_STEP
                                ? SH_TUNE_LOW_MAX - g_low
                                : SH_TUNE_TRIP_STEP;
                    g_retry_at = now + SH_TUNE_RETRY_MS;
                    osif_log(OSIF_LOG_OP,
                            "SolarHash tune: Boost again in %d min, %d MHz under the profile",
                            SH_TUNE_RETRY_MS / 60000, g_low);
                } else {
                    g_prof_suspend = 1;
                    osif_log(OSIF_LOG_OP,
                            "SolarHash tune: profile suspended until restart, save or boost-on");
                }
                guard_write_locked(now);
            }
        } else if (g_gl) { /* krok 114: a profile switch in steps */
            glide_locked(&t, mode, now);
            pthread_mutex_unlock(&g_tl);
            return;
        } else if (g_ts.persistent) {
            prof_run_locked(&t, mode, now);
            pthread_mutex_unlock(&g_tl);
            return;
        } else {
            ramp_locked(&t, now);        /* 0.8.5: manual tuning ramps too */
            framp_locked(&t, mode, now); /* 0.8.15: an edited profile's PLL as well */
            manual_guard_locked(mode, now);
        }
        g_work_since = 0;
    } else if (cur && now >= g_job_until && !g_prof_suspend && t.in_work && t.ghs_spd > 0.0) {
        if (!g_work_since)
            g_work_since = now;
        else if (now - g_work_since >= SH_TUNE_APPLY_DELAY_MS &&
                (!g_retry_at || now >= g_retry_at)) {
            char d[SH_TUNE_PROFILE_TEXT_CAP];
            sh_tune_profile_log(cur, d, sizeof d);
            sh_tune_profile run = *cur; /* prof_apply may revert, which writes the list */
            if (prof_apply_locked(&run, mode, now, g_low) == 0) {
                g_rprof   = run; /* ADR-0046 */
                g_run_set = set;
                osif_log(OSIF_LOG_OP, "SolarHash tune: profile applied %s", d);
                osif_log(OSIF_LOG_OP,
                        "SolarHash tune: profile from %d mV in %d mV steps, %d MHz (%d under it)",
                        g_ts.volt_mv, SH_TUNE_RAMP_MV, g_ts.base_mhz, g_low);
                guard_write_locked(now);
            } else
                g_work_since = now; /* aging or rail not ready: try again later */
        }
    } else {
        g_work_since = 0;
    }
    pthread_mutex_unlock(&g_tl);
    if (trip[0]) /* outside the lock: the record is written to the flash (fsync) */
        sh_health_event(SH_H_SAFETY, trip);
}

int sh_tune_paid(void)
{
    pthread_mutex_lock(&g_tl);
    int r = g_paid;
    pthread_mutex_unlock(&g_tl);
    return r;
}

/* krok 122: "jen 105 °C" runs: the 155 W restart (ADR-0045) is not for it */
int sh_tune_only_temp(void)
{
    pthread_mutex_lock(&g_tl);
    int r = g_ts.active && (g_ts.unguarded || g_ts.wide); /* ADR-0084 */
    pthread_mutex_unlock(&g_tl);
    return r;
}

void sh_tune_tick(void)
{
    sh_bbox_rec bb;
    tune_tick(&bb);
    sh_bbox_sample(&bb, osif_now_ms()); /* outside the lock: the flash write may take a while */
}

void sh_tune_respawn(void)
{
    pthread_mutex_lock(&g_tl);
    if (g_ts.active) {
        revert_locked("asic_miner restarted"); /* a stored profile is applied again */
        g_cool_until = osif_now_ms() + SH_TUNE_COOLDOWN_MS;
    }
    g_work_since = 0;
    pthread_mutex_unlock(&g_tl);
}

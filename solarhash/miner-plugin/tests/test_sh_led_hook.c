// SPDX-License-Identifier: Elastic-2.0
/*
 * SolarHash firmware plugin – test of the status light hook in Canaan's LED thread (mm_led.c,
 * 0.8.14, ADR-0047). Copyright (c) 2026, Libor Šaněk / SolarHash.
 * CZ: Test háčku v mm_led.c se skutečnými efekty Canaanu: stav kreslí plugin, pak se vrátí barva
 *     uživatele, stálý snímek se nepíše dokola, háček dostane Tmu.
 */
#include "ctrl_args.h"
#include "ctrl_cmds.h"
#include "mm_cfgstore.h"
#include "mm_led.h"
#include "ws2812.h"

#include "osif.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int g_fail;
#define CHECK(cond, ...) \
    do { \
        int ok_ = !!(cond); \
        printf(ok_ ? "  ok: " : "  FAIL: "); \
        if (!ok_) \
            g_fail++; \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } while (0)

static pthread_mutex_t  g_m = PTHREAD_MUTEX_INITIALIZER;
static uint32_t         g_last[LED_NUM];
static int              g_sets;
static _Atomic uint32_t g_draw;  /* the plugin's colour, 0 = draws nothing */
static _Atomic int      g_mode;  /* ledmode the hook got */
static _Atomic int      g_calls; /* hook calls */

/* the plugin side of the hook */
int sh_light_frame(uint64_t now_ms, uint8_t ledmode, uint32_t *frame, int n)
{
    (void)now_ms;
    atomic_store(&g_mode, ledmode);
    atomic_fetch_add(&g_calls, 1);
    uint32_t c = atomic_load(&g_draw);
    if (!c || ledmode)
        return 0;
    for (int i = 0; i < n; i++)
        frame[i] = c;
    return 1;
}

/* ---- Canaan's surroundings ---- */
int w2812_init(void)
{
    return 0;
}
int w2812_close(void)
{
    return 0;
}
int w2812_set(uint32_t *led_rgb)
{
    pthread_mutex_lock(&g_m);
    memcpy(g_last, led_rgb, sizeof g_last);
    g_sets++;
    pthread_mutex_unlock(&g_m);
    return 0;
}
int mm_cfgstore_get(const char *section, const char *key, char *buf, size_t cap)
{
    (void)section;
    (void)key;
    (void)buf;
    (void)cap;
    return -1; /* defaults: day, effect 1 (steady), colour 255 */
}
int mm_cfgstore_set_n(const char *const *sections, const char *const *keys,
        const char *const *values, size_t n)
{
    (void)sections;
    (void)keys;
    (void)values;
    (void)n;
    return 0;
}
int mm_cfgstore_frozen(void)
{
    return 0;
}
int cfg_u32_parse(const char *s, uint32_t max, uint32_t *out)
{
    (void)s;
    (void)max;
    (void)out;
    return -1;
}
int ctrl_parse_ledmode(const char *args, uint8_t *mode)
{
    *mode = (uint8_t)(args && args[0] == '1');
    return 0;
}
int ctrl_parse_ledset(const char *args, uint8_t *effect, uint8_t *bright, uint32_t *temper,
        uint32_t *rgb)
{
    (void)args;
    (void)effect;
    (void)bright;
    (void)temper;
    (void)rgb;
    return -1;
}
int ctrl_parse_nightlamp(const char *args, uint8_t *mode, uint32_t *duration_s)
{
    (void)args;
    (void)mode;
    (void)duration_s;
    return -1;
}
uint64_t osif_now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}
void osif_sleep_ms(uint32_t ms)
{
    usleep(ms * 1000u);
}
void osif_log(osif_loglvl_t lvl, const char *fmt, ...)
{
    (void)lvl;
    (void)fmt;
}

static uint32_t last(int *sets)
{
    pthread_mutex_lock(&g_m);
    uint32_t c = g_last[0];
    for (int i = 1; i < LED_NUM; i++)
        if (g_last[i] != c)
            c = 0xDEAD;
    if (sets)
        *sets = g_sets;
    pthread_mutex_unlock(&g_m);
    return c;
}

int main(void)
{
    int a, b;
    mm_led_start();
    usleep(200000);
    CHECK(atomic_load(&g_calls) > 3, "the LED thread asks the hook every tick (%d)",
            atomic_load(&g_calls));
    CHECK(last(NULL) == 0x0000FF, "nothing to show: the user's colour (%06X)", last(NULL));
    atomic_store(&g_draw, 0xFF4000);
    usleep(200000);
    CHECK(last(&a) == 0xFF4000, "the plugin draws: amber (%06X)", last(NULL));
    usleep(300000);
    last(&b);
    CHECK(b == a, "a steady frame is not written again (%d -> %d writes)", a, b);
    atomic_store(&g_draw, 0xFF0000);
    usleep(200000);
    CHECK(last(NULL) == 0xFF0000, "a new frame: red");
    atomic_store(&g_draw, 0);
    usleep(200000);
    CHECK(last(NULL) == 0x0000FF, "gone: the user's colour is drawn again (%06X)", last(NULL));
    atomic_store(&g_draw, 0xFF4000);
    CHECK(mm_led_apply(CTRL_OP_LEDMODE, "1") == MC_SET_OK, "dark mode");
    usleep(200000);
    CHECK(atomic_load(&g_mode) == 1 && last(NULL) == 0,
            "the hook gets dark mode, the strip is dark "
            "(%06X)",
            last(NULL));
    CHECK(mm_led_apply(CTRL_OP_LEDMODE, "0") == MC_SET_OK, "day");
    usleep(200000);
    CHECK(atomic_load(&g_mode) == 0 && last(NULL) == 0xFF4000, "day: amber again");
    mm_led_stop();

    printf(g_fail ? "test_sh_led_hook: %d FAIL\n" : "test_sh_led_hook: OK\n", g_fail);
    return g_fail ? 1 : 0;
}

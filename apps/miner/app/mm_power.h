/* SPDX-License-Identifier: MIT */
/*
 * Copyright (c) 2026, Canaan Creative Co., Ltd.
 *
 * For the licensing terms, see the LICENSE file (MIT License).
 *
 * NO WARRANTY. The Software is provided "AS IS", without warranty of any kind, express or
 * implied, including but not limited to the warranties of merchantability, fitness for a
 * particular purpose and non-infringement. In no event shall the authors or copyright
 * holders be liable for any claim, damages or other liability arising from, out of or in
 * connection with the Software or the use or other dealings in the Software.
 */

#ifndef MM_POWER_H
#define MM_POWER_H

int mm_workmode_button_cycle(void);

/* SolarHash (ADR-0056): test of a supply without PD */
#include <stdint.h>
void mm_power_sh_budget(uint16_t watts); /* budget of a tested supply, 0 = the driver's own */
void mm_power_sh_mode(int mode);         /* run this mode, the selection is kept; -1 = off */

#endif /* MM_POWER_H */

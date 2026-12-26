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

#ifndef OSIF_LOGPATH_H
#define OSIF_LOGPATH_H

/*
 * SolarHash (ADR-0020): the full logs live in RAM (/tmp is tmpfs, nano3s-image-full.bb), so the
 * SPI NAND is not written ~3 MB a day; they are cleared by a restart. miner_op.log stays on the
 * data partition and also takes the warnings and errors (osif_log_linux.c): the lines worth
 * keeping over a restart or a power cut.
 */
#define MINER_LOG_PATH     "/tmp/log/miner.log"
#define MINER_WEB_LOG_PATH "/tmp/log/web.log"
#define MINER_OP_LOG_PATH  "/data/userdata/log/miner_op.log"

#endif /* OSIF_LOGPATH_H */

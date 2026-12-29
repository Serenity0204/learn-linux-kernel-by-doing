/* SPDX-License-Identifier: GPL-2.0 */
/* Registers of the temperature sensor (8 bits each). */
#ifndef LKDTEMP_H
#define LKDTEMP_H

#define LKDTEMP_INT	0x00	/* whole degrees Celsius */
#define LKDTEMP_FRAC	0x01	/* bits 7..0: 1/256 degree */
#define LKDTEMP_ID	0x0f	/* always LKDTEMP_ID_VALUE */

#define LKDTEMP_ID_VALUE	0x5a

#endif

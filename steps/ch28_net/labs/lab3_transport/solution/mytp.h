/* SPDX-License-Identifier: GPL-2.0 */
/* MYTP, a "mini transport protocol": shared by the module and the test program. */
#ifndef MYTP_H
#define MYTP_H

#include <linux/types.h>

#define IPPROTO_MYTP	253	/* reserved for experiments (RFC 3692) */

/* all fields in network byte order */
struct mytp_hdr {
	__be16 source;		/* port */
	__be16 dest;		/* port */
	__be16 len;		/* header and data, in bytes */
	__sum16 check;		/* like UDP: over pseudo header, header and data */
};

#endif

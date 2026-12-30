/* SPDX-License-Identifier: GPL-2.0 */
/* Shared by spawnwatch.bpf.c (kernel side) and spawnwatch.c (user side). */
#ifndef SPAWNWATCH_H
#define SPAWNWATCH_H

#define NAME_LEN 16

struct event {
	int pid;
	int ppid;
	char comm[NAME_LEN];
};

#endif

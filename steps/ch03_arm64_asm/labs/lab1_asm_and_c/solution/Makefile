# Built by env/lab: a static arm64 program.
CC = $(CROSS_COMPILE)gcc
CFLAGS = -static -g -O2 -Wall -fno-omit-frame-pointer -fno-optimize-sibling-calls

lab1: main.c funcs.S check.S lab.h
	$(CC) $(CFLAGS) -o $@ main.c funcs.S check.S

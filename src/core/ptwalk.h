/* SPDX-License-Identifier: GPL-3.0-only
 * DMAP physical write, ported from ps5debug-NG (see ptwalk.c). */
#pragma once
#include <stdint.h>

#define PTWALK_OK              0
#define PTWALK_RESOLVE_FAILED  1
#define PTWALK_COPY_FAILED     2
#define PTWALK_VERIFY_FAILED   3
#define PTWALK_NOT_WRITABLE    4

/* Write len bytes of src into process pid at virtual address va, through the
 * kernel direct map. Returns PTWALK_OK on success (bytes verified in physical
 * memory), or one of the PTWALK_* error codes. */
int ptwalk_write(uint32_t pid, uint64_t va, const void *src, uint64_t len);

/* Only reads: the entries of the page table on the way to va (4 at most), where they lead, and the 8 bytes that are there. va: 8 bytes in one page, of data. */
struct ptwalk_page { uint64_t e[4], phys, val; int level; };
int ptwalk_see(uint32_t pid, uint64_t va, struct ptwalk_page *out);

/* The same, but only into pages that the process itself may write (PTE_RW and PTE_USER at every level): never code,
 * never read-only data, never a page that is still shared because the process has not written it yet. */
int ptwalk_write_rw_only(uint32_t pid, uint64_t va, const void *src, uint64_t len);

/* ps5_sys.h -- PS5 OS integration: logging, notifications, single-instance lock,
 * process enumeration and target memory I/O. */
#ifndef PS5_SYS_H
#define PS5_SYS_H

#include <stdint.h>

#define MAX_EBOOTS 16

struct eboot_proc {
    uint32_t pid;
    char titleid[16];
};

void ps5_sys_init_clock(void);
unsigned long elapsed_ms(void);
void ps5_log_open(const char *log_dir, const char *log_path);
void ps5_log_flush(void);
void ps5_sys_cleanup(void);
void notify(const char *fmt, ...);
void notify_raw(const char *fmt, ...);
void notify_cost(uint32_t c[3]);        /* what the notices cost so far: how many calls, us in all, the longest */
int notify_light(const char *text);     /* not forced to the disk in the log; 0 = the console took it */

int  proc_write_rw(uint32_t pid, uint64_t addr, const uint8_t *data, uint32_t len);
int  proc_is_rw_va(uint32_t pid, uint64_t va, uint32_t len);
int  lock_instance(const char *proc_name, uint16_t lock_port, int *replaced);
int  eboot_base(uint32_t pid, uint64_t *base);
int  check_eboot_text_xom(uint32_t pid, uint64_t base, uint32_t *out_prot);
int  verify_rw_scratch_page(uint32_t pid, uint64_t base, uint32_t rva, uint32_t size);
int  verify_ro_data_range(uint32_t pid, uint64_t base, uint32_t rva, uint32_t size);
void log_eboot_vmas(uint32_t pid, uint64_t base);
int  list_eboot_procs(struct eboot_proc out[MAX_EBOOTS], unsigned *count);

/* The memory map of a process: {lo, hi, prot, 0} in order, up to cap. Returns how many, or -1. */
struct proc_map_entry { uint64_t lo, hi; uint32_t prot, pad; };
int  proc_map(uint32_t pid, struct proc_map_entry *out, int cap);

#endif /* PS5_SYS_H */

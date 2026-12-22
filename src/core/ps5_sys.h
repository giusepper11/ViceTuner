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

void ps5_log_flush(void);
void ps5_sys_cleanup(void);
void notify(const char *fmt, ...);
void notify_raw(const char *fmt, ...);

enum instance_result { INSTANCE_OK, INSTANCE_BUSY, INSTANCE_ERROR };
enum instance_result ps5_start_instance(const char *log_dir, uint16_t lock_port);
int  eboot_base(uint32_t pid, uint64_t *base);
int  verify_rw_scratch_page(uint32_t pid, uint64_t base, uint32_t rva, uint32_t size);
int  list_eboot_procs(struct eboot_proc out[MAX_EBOOTS], unsigned *count);

#endif /* PS5_SYS_H */

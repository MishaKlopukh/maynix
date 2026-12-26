#ifndef MAYNIX_DRV_SMP_H
#define MAYNIX_DRV_SMP_H

#define SMP_JOB_BASE (SHRAM_BASE + 0x100)

int  drv_core_is_halted(int cid);
void drv_core_send_ipi(int cid, int mask);
void drv_core_boot_program(int cid, int *code, int n_words, int entry_addr, int irq_vec, int irq_en);
void drv_smp_boot_all(void);
int  drv_smp_run(int slot, int op, int a, int b, int *out_wid);
int  drv_smp_parallel_map(int n_jobs, int op, int *out_cores_used);

#endif

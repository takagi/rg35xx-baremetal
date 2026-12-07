#ifndef SMP_H
#define SMP_H

#define SMP_MAX_CORES 4

struct smp_status {
    long psci_version;              /* PSCI_VERSION result, major << 16 | minor */
    long cpu_on[SMP_MAX_CORES];     /* CPU_ON result per core: 0 = accepted, negative = PSCI error */
    int entry_el[SMP_MAX_CORES];    /* the EL core n started at; 0 if it never reported in */
};

/* Starts cores 1..want-1 through PSCI, one by one, stopping at the first that does not report in.
   Call after enable_cache(). Returns how many cores are now running (1..want); smp_run uses them all. */
int smp_start(int want, struct smp_status *st);

/* Runs job(part, nparts) for every part in 0..nparts-1, one part per running core, and returns when all have
   finished. With one core it is just job(0, 1). */
void smp_run(void (*job)(int part, int nparts));

#endif

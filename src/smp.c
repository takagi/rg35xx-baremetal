#include "smp.h"
#include "cache.h"

typedef unsigned long uint64_t;

#define MRS(reg) ({ uint64_t _v; __asm__ volatile("mrs %0, " #reg : "=r"(_v)); _v; })

#define PSCI_VERSION 0x84000000UL
#define PSCI_CPU_ON  0xC4000003UL

#define SMP_STACK_SIZE 0x4000   /* must match smp_entry.S */
/* stacks for cores 1..3; core 0 keeps the one start_fp_ftz.S set up */
unsigned char smp_stacks[(SMP_MAX_CORES - 1) * SMP_STACK_SIZE] __attribute__((aligned(64)));

void secondary_entry(void);

static volatile int alive[SMP_MAX_CORES];
static int ncores = 1;

/* fork/join: core 0 publishes a job by bumping job_gen, the others run their part and count up job_done */
static void (*volatile job_fn)(int part, int nparts);
static volatile unsigned int job_gen;
static volatile unsigned int job_done;

static long psci_call(uint64_t fn, uint64_t a1, uint64_t a2, uint64_t a3) {
    register uint64_t x0 __asm__("x0") = fn;
    register uint64_t x1 __asm__("x1") = a1;
    register uint64_t x2 __asm__("x2") = a2;
    register uint64_t x3 __asm__("x3") = a3;
    __asm__ volatile("smc #0"
                     : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3)
                     :
                     : "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17",
                       "memory");
    return (long)x0;
}

void smp_secondary_main(uint64_t core, uint64_t entry_el) {
    enable_cache_secondary();
    unsigned int seen = __atomic_load_n(&job_gen, __ATOMIC_ACQUIRE);
    __atomic_store_n(&alive[core], (int)entry_el, __ATOMIC_RELEASE);
    while (1) {
        unsigned int gen;
        while ((gen = __atomic_load_n(&job_gen, __ATOMIC_ACQUIRE)) == seen)
            __asm__ volatile("wfe");
        seen = gen;
        /* the job may be in an app the first core has just copied in: fetch its instructions afresh */
        __asm__ volatile("isb" ::: "memory");
        job_fn((int)core, ncores);
        __atomic_fetch_add(&job_done, 1, __ATOMIC_RELEASE);
    }
}

int smp_start(int want, struct smp_status *st) {
    st->psci_version = psci_call(PSCI_VERSION, 0, 0, 0);
    for (int n = 0; n < SMP_MAX_CORES; n++) {
        st->cpu_on[n] = 0;
        st->entry_el[n] = n == 0 ? (int)((MRS(CurrentEL) >> 2) & 3) : 0;
        alive[n] = 0;
    }
    job_gen = 0;
    job_done = 0;
    /* the new core runs with its MMU off until it has turned it on, so make sure memory itself is current */
    dcache_clean_invalidate_range(smp_stacks, sizeof smp_stacks);
    dcache_clean_invalidate_range((const void *)alive, sizeof alive);

    uint64_t freq = MRS(cntfrq_el0);
    if (freq == 0) freq = 24000000UL;
    int n = 1;
    for (; n < want && n < SMP_MAX_CORES; n++) {
        /* MPIDR of core n is n (one cluster, Aff0 = n) */
        st->cpu_on[n] = psci_call(PSCI_CPU_ON, (uint64_t)n, (uint64_t)secondary_entry, (uint64_t)n);
        if (st->cpu_on[n] != 0) break;
        uint64_t t0 = MRS(cntvct_el0);
        while (!__atomic_load_n(&alive[n], __ATOMIC_ACQUIRE) && MRS(cntvct_el0) - t0 < freq / 10) { }
        st->entry_el[n] = __atomic_load_n(&alive[n], __ATOMIC_ACQUIRE);
        if (!st->entry_el[n]) break;
    }
    ncores = n;
    return ncores;
}

void smp_run(void (*job)(int part, int nparts)) {
    if (ncores == 1) {
        job(0, 1);
        return;
    }
    job_fn = job;
    __atomic_store_n(&job_done, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&job_gen, job_gen + 1, __ATOMIC_RELEASE);
    __asm__ volatile("dsb ish\n\tsev" ::: "memory");
    job(0, ncores);
    while (__atomic_load_n(&job_done, __ATOMIC_ACQUIRE) != (unsigned int)(ncores - 1)) { }
}

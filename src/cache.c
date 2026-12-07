#include "cache.h"

typedef unsigned long uint64_t;

#define MRS(reg) ({ uint64_t _v; __asm__ volatile("mrs %0, " #reg : "=r"(_v)); _v; })
#define MSR(reg, v) __asm__ volatile("msr " #reg ", %0" :: "r"((uint64_t)(v)) : "memory")
#define ISB() __asm__ volatile("isb" ::: "memory")
#define DSB() __asm__ volatile("dsb sy" ::: "memory")

static uint64_t fb_lo, fb_hi;

static uint64_t l1_table[512] __attribute__((aligned(4096)));
static uint64_t l2_table[512] __attribute__((aligned(4096)));

#define ATTR_DEVICE 0
#define ATTR_WB     1
#define ATTR_NC     2
#define MAIR_VALUE  ((0x00UL << (8 * ATTR_DEVICE)) | (0xFFUL << (8 * ATTR_WB)) | (0x44UL << (8 * ATTR_NC)))

#define DESC_BLOCK  1UL
#define DESC_TABLE  3UL
#define DESC_AF     (1UL << 10)
#define DESC_ISH    (3UL << 8)
#define DESC_XN     ((1UL << 54) | (1UL << 53))
#define ATTRIDX(n)  ((uint64_t)(n) << 2)

/* T0SZ=32 (4GB VA, start at level 1), WBWA walks, inner shareable, 4KB granule, EPD1 */
#define TCR_VALUE   (32UL | (1UL << 8) | (1UL << 10) | (3UL << 12) | (1UL << 23))

#define SCTLR_M   (1UL << 0)
#define SCTLR_A   (1UL << 1)
#define SCTLR_C   (1UL << 2)
#define SCTLR_I   (1UL << 12)
#define SCTLR_WXN (1UL << 19)

/* Invalidate (not clean) so stale lines can't overwrite what was written with caches off. */
static void dcache_invalidate_all(void) {
    uint64_t clidr = MRS(clidr_el1);
    unsigned int loc = (clidr >> 24) & 7;
    for (unsigned int level = 0; level < loc; level++) {
        unsigned int ctype = (clidr >> (level * 3)) & 7;
        if (ctype < 2) continue;
        MSR(csselr_el1, level << 1);
        ISB();
        uint64_t ccsidr = MRS(ccsidr_el1);
        unsigned int line_shift = (ccsidr & 7) + 4;
        unsigned int ways = ((ccsidr >> 3) & 0x3FF) + 1;
        unsigned int sets = ((ccsidr >> 13) & 0x7FFF) + 1;
        unsigned int way_shift = (ways > 1) ? (unsigned int)__builtin_clz(ways - 1) : 0;
        for (unsigned int w = 0; w < ways; w++)
            for (unsigned int s = 0; s < sets; s++) {
                uint64_t val = ((uint64_t)w << way_shift) | ((uint64_t)s << line_shift) | (level << 1);
                __asm__ volatile("dc isw, %0" :: "r"(val) : "memory");
            }
    }
    DSB();
    ISB();
}

/* Identity map: 0-1GB MMIO as Device, 1-2GB DRAM as write-back, the 4MB around the framebuffer as non-cacheable. */
static void build_tables(void) {
    for (int i = 0; i < 512; i++) {
        l1_table[i] = 0;
        uint64_t pa = 0x40000000UL + (uint64_t)i * 0x200000UL;
        int fb = (pa < fb_hi) && (pa + 0x200000UL > fb_lo);
        l2_table[i] = pa | DESC_BLOCK | ATTRIDX(fb ? ATTR_NC : ATTR_WB) | DESC_AF | DESC_ISH;
    }
    l1_table[0] = 0x00000000UL | DESC_BLOCK | ATTRIDX(ATTR_DEVICE) | DESC_AF | DESC_XN;
    l1_table[1] = (uint64_t)l2_table | DESC_TABLE;
    DSB();
}

static void enable_mmu(void) {
    MSR(mair_el1, MAIR_VALUE);
    MSR(tcr_el1, TCR_VALUE);
    MSR(ttbr0_el1, (uint64_t)l1_table);
    ISB();
    __asm__ volatile("tlbi vmalle1" ::: "memory");
    DSB();
    __asm__ volatile("ic iallu" ::: "memory");
    DSB();
    ISB();
    uint64_t sctlr = MRS(sctlr_el1);
    sctlr = (sctlr | SCTLR_M | SCTLR_C | SCTLR_I) & ~(SCTLR_A | SCTLR_WXN);
    MSR(sctlr_el1, sctlr);
    ISB();
}

int enable_cache(unsigned long fb_base, unsigned long fb_len) {
    if (((MRS(CurrentEL) >> 2) & 3) != 1) return 0;
    if (MRS(sctlr_el1) & SCTLR_M) return 0;

    fb_lo = fb_base;
    fb_hi = fb_base + fb_len;
    dcache_invalidate_all();
    build_tables();
    enable_mmu();
    return 1;
}

void enable_cache_secondary(void) {
    enable_mmu();
}

void sync_code(const void *start, unsigned long len) {
    uint64_t ctr = MRS(ctr_el0);
    uint64_t dline = 4UL << (ctr >> 16 & 0xF), iline = 4UL << (ctr & 0xF);
    uint64_t a0 = (uint64_t)start, a1 = a0 + len;
    for (uint64_t a = a0 & ~(dline - 1); a < a1; a += dline)
        __asm__ volatile("dc cvau, %0" :: "r"(a) : "memory");
    __asm__ volatile("dsb ish" ::: "memory");
    /* broadcast to the inner shareable domain, so the other cores drop the old instructions too */
    for (uint64_t a = a0 & ~(iline - 1); a < a1; a += iline)
        __asm__ volatile("ic ivau, %0" :: "r"(a) : "memory");
    __asm__ volatile("dsb ish" ::: "memory");
    ISB();
}

void dcache_clean_invalidate_range(const void *start, unsigned long len) {
    uint64_t line = 4UL << (MRS(ctr_el0) >> 16 & 0xF);
    for (uint64_t a = (uint64_t)start & ~(line - 1); a < (uint64_t)start + len; a += line)
        __asm__ volatile("dc civac, %0" :: "r"(a) : "memory");
    DSB();
}

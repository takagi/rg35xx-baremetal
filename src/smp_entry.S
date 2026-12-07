/* Where PSCI CPU_ON starts the other cores, with the MMU and caches off.
   x0 = context id = core number (1..3). The firmware may start us at EL2 or EL1; we run at EL1 like core 0. */
#define SMP_STACK_SIZE 0x4000

.section .text
.global secondary_entry
secondary_entry:
    mrs x19, CurrentEL
    lsr x19, x19, #2
    cmp x19, #2
    b.ne 1f

    /* EL2: let EL1 run AArch64 with the counter, timer and FP/SIMD untrapped, then drop to EL1 */
    mov x2, #(1 << 31)
    msr hcr_el2, x2
    mrs x2, cnthctl_el2
    orr x2, x2, #3
    msr cnthctl_el2, x2
    msr cntvoff_el2, xzr
    mov x2, #0x33ff
    msr cptr_el2, x2
    msr hstr_el2, xzr
    mrs x2, midr_el1
    msr vpidr_el2, x2
    mrs x2, mpidr_el1
    msr vmpidr_el2, x2
    /* SCTLR_EL1 with only its RES1 bits: MMU and caches off */
    mov x2, #0x0800
    movk x2, #0x30d0, lsl #16
    msr sctlr_el1, x2
    /* EL1h with interrupts masked */
    mov x2, #0x3c5
    msr spsr_el2, x2
    adr x2, 1f
    msr elr_el2, x2
    eret

1:
    /* core n's stack is the n-th SMP_STACK_SIZE block of smp_stacks, used from its top down */
    adrp x1, smp_stacks
    add x1, x1, :lo12:smp_stacks
    mov x2, #SMP_STACK_SIZE
    madd x1, x0, x2, x1
    mov sp, x1

    mrs x1, cpacr_el1
    orr x1, x1, #(3 << 20)
    msr cpacr_el1, x1
    isb
    mrs x2, fpcr
    orr x2, x2, #(1 << 24)
    msr fpcr, x2

    /* smp_secondary_main(core, entry_el) never returns */
    mov x1, x19
    bl smp_secondary_main
2:
    wfe
    b 2b

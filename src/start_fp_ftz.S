.section .text.boot, "ax"   /* placed first by linker_boot.ld: the image starts here */
.global _start
_start:
    /* x0 is the device tree U-Boot hands to a kernel; keep it for main() */
    mov x20, x0
    mov x0, #0x0
    movk x0, #0x4601, lsl #16
    mov sp, x0
    mrs x1, CPACR_EL1
    orr x1, x1, #(3 << 20)
    msr CPACR_EL1, x1
    isb
    mrs x2, FPCR
    orr x2, x2, #(1 << 24)
    msr FPCR, x2
    /* zero .bss: the loader does not, and C expects it */
    adrp x0, __bss_start
    add x0, x0, :lo12:__bss_start
    adrp x1, __bss_end
    add x1, x1, :lo12:__bss_end
1:
    cmp x0, x1
    b.hs 2f
    stp xzr, xzr, [x0], #16
    b 1b
2:
    mov x0, x20
    bl main
hang:
    b hang

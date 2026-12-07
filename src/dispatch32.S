/* Boot dispatcher, run by the vendor U-Boot's `go`. That U-Boot is AArch32, so this is A32 code.
   bootcmd: sunxi_flash read 45000000 boot 3000000; go 46400000; bootm 45000000
   MENU released: copy the core (AArch64, stored 64KB after this) over the kernel slot of the Android
   image at 0x45000000, so bootm starts the core; the apps stay where bootcmd read them, for the core to
   find. MENU held (PE3 low): leave the image alone, so bootm starts Linux. Only r0-r3 are touched, and
   PE_CFG0 is put back as U-Boot left it.
   Build with --defsym CORE_LEN=<size of the core, a multiple of 4>. */
    .syntax unified
    .arm
    .text
    .global _start
_start:
    ldr r0, =0x0300B090         @ PE_CFG0
    ldr r1, [r0]
    bic r2, r1, #0x0000F000     @ PE3 (MENU) -> input
    str r2, [r0]
    mov r3, #2000               @ let the pin settle
1:
    subs r3, r3, #1
    bne 1b
    ldr r2, [r0, #0x10]         @ PE_DAT
    str r1, [r0]
    tst r2, #(1 << 3)
    beq done
    ldr r0, =0x46410000         @ the core, right after this stub in the boot partition
    ldr r1, =0x45000800         @ kernel slot: Android header is one 2KB page
    ldr r2, =CORE_LEN
2:
    ldr r3, [r0], #4
    str r3, [r1], #4
    subs r2, r2, #4
    bgt 2b
done:
    mov r0, #0
    bx lr
    .ltorg

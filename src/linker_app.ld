/* An app image: linked to run at APP_BASE (core.h), its header first so the core finds it at the image's start.
   objcopy -O binary keeps everything up to .data; the core clears .bss, which is not in the image. */
ENTRY(app_header)
SECTIONS
{
    . = 0x41000000;
    .header : { KEEP(*(.app_header)) }
    .text : { *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) }
    .bss (NOLOAD) : { . = ALIGN(16); __bss_start = .; *(.bss .bss.*) *(COMMON); . = ALIGN(16); __bss_end = .; }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}

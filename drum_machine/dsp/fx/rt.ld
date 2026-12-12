/* DSP effects runtime: loaded by dsp_own's second-stage loader at DSP
 * 0x70B000.  Everything (zeroed data too) is in the image: nothing clears
 * memory.  Stack 0x70D000..0x70E000, pool A from 0x70E000 (rt.c). */
OUTPUT_FORMAT("elf32-m68k")
ENTRY(_start)
SECTIONS
{
    .text 0x70B000 : {
        KEEP(*(.text.start))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
        *(.data .data.*)
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        _end = .;
    }
    ASSERT(_end <= 0x70D000, "DSP FX runtime too large (0x70B000..0x70D000)")
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}

/* DSP probe: loaded by dsp_own's second-stage loader at DSP 0x70B000.
 * Everything (zeroed data too) is in the image: nothing clears memory. */
OUTPUT_FORMAT("elf32-m68k")
ENTRY(_start)
SECTIONS
{
    .text 0x70B000 : {
        KEEP(*(.text))
        *(.text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
        *(.data .data.*)
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        _end = .;
    }
    ASSERT(_end <= 0x70F000, "DSP probe too large (0x70B000..0x70F000)")
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}

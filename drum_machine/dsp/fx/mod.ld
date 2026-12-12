/* DSP effect module: linked at FX_SLOT (fxapi.h), header first.  Only
 * .text (code, constants, data) is sent; the runtime zeroes the bss. */
OUTPUT_FORMAT("elf32-m68k")
ENTRY(fx_module)
SECTIONS
{
    .text 0x700400 : {
        KEEP(*(.fxhdr))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
        *(.data .data.*)
        . = ALIGN(4);
        _image_end = .;
    }
    .bss (NOLOAD) : {
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        _bss_end = .;
    }
    ASSERT(_bss_end <= 0x703C00, "FX module too large (FX_SLOT..FX_SLOT_END)")
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}

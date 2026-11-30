/* DP-008EX kernel: runs from SDRAM at 0x00600000 (copied there by kboot).
 * 0x200000-0x230000 holds the stock SD driver state that sd.c relies on. */
OUTPUT_FORMAT("elf32-m68k")
OUTPUT_ARCH(m68k)
ENTRY(_start)

MEMORY
{
    RAM (rwx) : ORIGIN = 0x00600000, LENGTH = 0x00200000   /* up to the 8 MB top */
}

SECTIONS
{
    .vectors 0x00600000 : { KEEP(*(.vectors)) } > RAM
    .header : { KEEP(*(.header)) } > RAM
    .text : {
        *(.text.start)
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > RAM
    .data : {
        *(.data .data.*)
        . = ALIGN(4);
    } > RAM
    _image_end = .;
    _image_size = _image_end - ADDR(.vectors);

    .bss (NOLOAD) : {
        _bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
        _bss_end = .;
    } > RAM
    .stack (NOLOAD) : {
        . = ALIGN(16);
        _stack_bottom = .;
        . += 0x2000;
        _stack_top = .;
    } > RAM
    _end = .;

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.debug*) }
}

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
    .data : SUBALIGN(4) {
        *(.data .data.*)
        . = ALIGN(4);
    } > RAM
    /* Hot audio code + data run from the on-chip SRAM0 (RAMBAR0 = 0xA0000021:
     * 32 KB at 0xA0000000, single cycle, no DMA; the SDRAM is a 16-bit bus and
     * the 5249 has no data cache).  SRAM1 (RAMBAR1 = 0xA0010221: 64 KB at
     * 0xA0010000, DMA allowed) is left for DMA buffers.  Loaded after .data,
     * copied by _start. */
    .sram 0xA0000000 : AT(LOADADDR(.data) + SIZEOF(.data)) SUBALIGN(4) {
        _sram_start = .;
        *(.sram.text .sram.text.*)
        *(.sram.data .sram.data.*)
        . = ALIGN(4);
        _sram_end = .;
    }
    _sram_load = LOADADDR(.sram);
    ASSERT(_sram_end <= 0xA0008000, "SRAM0 (32 KB) overflow")
    _image_end = _sram_load + SIZEOF(.sram);
    _image_size = _image_end - ADDR(.vectors);

    /* SUBALIGN(4): every object (one input section each, -fdata-sections)
     * starts on a long word.  Without it char arrays packed on odd half
     * words and a code change moved the heap, pools and SD/DMA buffers off
     * long-word alignment (1.0 NOLOG: slow boot, hang on restart). */
    .bss ALIGN(_image_end, 16) (NOLOAD) : SUBALIGN(4) {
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

    /* DMA buffers in SRAM1 (UM 6.1: SRAM0 cannot be reached by the DMA).
     * Not part of the image and not cleared: the owner initialises them.
     * The flash loader leaves a trace word at 0xA0017FFC and the soft reset
     * to the stock firmware puts its stack at 0xA0018000: stay below. */
    .sram1 0xA0010000 (NOLOAD) : {
        _sram1_start = .;
        *(.sram1.bss .sram1.bss.*)
        . = ALIGN(16);
        _sram1_end = .;
    }
    ASSERT(_sram1_end <= 0xA0017000, "SRAM1 DMA area overflow")

    /* SRAM1 above the reset stack (0xA0018000, used only while leaving to
     * the stock firmware): voice prefetch buffers.  Below the stock SD
     * driver area (0xA001D530), which only the stock firmware uses. */
    .sram1hi 0xA0018000 (NOLOAD) : {
        *(.sram1hi.bss .sram1hi.bss.*)
        . = ALIGN(16);
        _sram1hi_end = .;
    }
    ASSERT(_sram1hi_end <= 0xA001D000, "SRAM1 high area overflow")

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.debug*) }
}

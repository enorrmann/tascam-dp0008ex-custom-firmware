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
        *(EXCLUDE_FILE(*eng/acid.o *eng/acid2.o *eng/wavetable.o *eng/soundbox.o) .text EXCLUDE_FILE(*eng/acid.o *eng/acid2.o *eng/wavetable.o *eng/soundbox.o) .text.*)
        *eng/acid.o(.text.*_draw .text.*_event .text.*_status .text.*_key .text.*_preset .text.*_fx .text.*_stop .text.*_init .text.*_busy .text.*_load .text.*_save .text.*_reset .text.*_pad_leds .text.show_* .text.toggle .text.value .text.line_*)
        *eng/acid2.o(.text.*_draw .text.*_event .text.*_status .text.*_key .text.*_preset .text.*_fx .text.*_stop .text.*_init .text.*_busy .text.*_load .text.*_save .text.*_reset .text.*_pad_leds .text.show_* .text.toggle .text.value .text.line_*)
        *eng/wavetable.o(.text.*_draw .text.*_event .text.*_status .text.*_key .text.*_preset .text.*_fx .text.*_stop .text.*_init .text.*_busy .text.*_load .text.*_save .text.*_reset .text.*_pad_leds .text.show_* .text.toggle .text.value .text.line_*)
        *eng/soundbox.o(.text.*_draw .text.*_event .text.*_status .text.*_key .text.*_preset .text.*_fx .text.*_stop .text.*_init .text.*_busy .text.*_load .text.*_save .text.*_reset .text.*_pad_leds .text.show_* .text.toggle .text.value .text.line_*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > RAM
    .data : SUBALIGN(4) {
        *(EXCLUDE_FILE(*eng/acid.o *eng/acid2.o *eng/wavetable.o *eng/soundbox.o *eng/trance.o *eng/xdsp.o *eng/xhost.o) .data EXCLUDE_FILE(*eng/acid.o *eng/acid2.o *eng/wavetable.o *eng/soundbox.o *eng/trance.o *eng/xdsp.o *eng/xhost.o) .data.*)
        . = ALIGN(4);
    } > RAM
    /* Hot audio code + data run from the on-chip SRAM0 (RAMBAR0 = 0xA0000021:
     * 32 KB at 0xA0000000, single cycle, no DMA; the SDRAM is a 16-bit bus and
     * the 5249 has no data cache).  SRAM1 (RAMBAR1 = 0xA0010221: 64 KB at
     * 0xA0010000, DMA allowed) is left for DMA buffers.  Loaded after .data,
     * copied by _start. */
    .sram 0xA0000000 : AT(LOADADDR(.data) + SIZEOF(.data)) SUBALIGN(4) {
        _sram_start = .;
        *(.sram.vbr)                    /* (1.61) first, at 0xA0000000 (VBR: 1 MB aligned): the vector table's copy,
                                         * when tools/rtsram.py moved start.S's vbr_sram here */
        *(.sram.text .sram.text.*)
        *(.sram.data .sram.data.*)
        *eng/xdsp.o(.data .data.*)
        *eng/xhost.o(.data .data.*)
        . = ALIGN(4);
        _sram_end = .;
    }
    _sram_load = LOADADDR(.sram);
    /* ---- tools/mkld.py: the playing engine's code in SRAM0 ---- */
    OVERLAY ALIGN(ADDR(.sram) + SIZEOF(.sram), 16) : AT (LOADADDR(.sram) + SIZEOF(.sram))
    {
        .oc_jt { *core/synth.o(.ovl.text .ovl.text.* .ovl.data .ovl.data.*) . = ALIGN(4); }
        .oc_trance { *eng/trance*.o(.ovl.text .ovl.text.* .ovl.data .ovl.data.* .data .data.*) . = ALIGN(4); }
        .oc_acid { *eng/acid.o(.text .text.* .ovl.text .ovl.text.* .ovl.data .ovl.data.* .data .data.*) . = ALIGN(4); }
        .oc_acid2 { *eng/acid2.o(.text .text.* .ovl.text .ovl.text.* .ovl.data .ovl.data.* .data .data.*) . = ALIGN(4); }
        .oc_wavetable { *eng/wavetable.o(.text .text.* .ovl.text .ovl.text.* .ovl.data .ovl.data.* .data .data.*) . = ALIGN(4); }
        .oc_soundbox { *eng/soundbox.o(.text .text.* .ovl.text .ovl.text.* .ovl.data .ovl.data.* .data .data.*) . = ALIGN(4); }
    }
    _ovlc_start = ADDR(.oc_jt);
    _ovlc_end = _ovlc_start + MAX(MAX(MAX(MAX(MAX(SIZEOF(.oc_jt), SIZEOF(.oc_trance)), SIZEOF(.oc_acid)), SIZEOF(.oc_acid2)), SIZEOF(.oc_wavetable)), SIZEOF(.oc_soundbox));
    ASSERT(_ovlc_end <= 0xA0008000, "SRAM0 engine code overlay overflow")
    _ovlc_load_end = LOADADDR(.oc_soundbox) + SIZEOF(.oc_soundbox);

    ASSERT(_sram_end <= 0xA0008000, "SRAM0 (32 KB) overflow")

    _sram_lma_end = _ovlc_load_end;              /* the overlay's load images, then .sram1x */   /* the next loaded block: .sram1x (jt4000 mkld.py: after its overlay) */
    _image_end = _sram_lma_end + SIZEOF(.sram1x);
    _image_size = _image_end - ADDR(.vectors);

    /* SUBALIGN(4): every object (one input section each, -fdata-sections)
     * starts on a long word.  Without it char arrays packed on odd half
     * words and a code change moved the heap, pools and SD/DMA buffers off
     * long-word alignment (1.0 NOLOG: slow boot, hang on restart). */
    /* ---- tools/mkld.py: JT-4000 SRAM1 areas ---- */
    .ov_acid2 0xA0012200 (NOLOAD) : SUBALIGN(4) { *eng/acid2.o(.bss .bss.* COMMON) . = ALIGN(4); }
    .ov_soundbox 0xA0012200 (NOLOAD) : SUBALIGN(4) { *eng/soundbox.o(.bss .bss.* COMMON) . = ALIGN(4); }
    .ov_wavetable 0xA0012200 (NOLOAD) : SUBALIGN(4) { *eng/wavetable.o(.bss .bss.* COMMON) . = ALIGN(4); }
    _ovl_start = 0xA0012200;
    _ovl_end = _ovl_start + MAX(MAX(SIZEOF(.ov_acid2), SIZEOF(.ov_soundbox)), SIZEOF(.ov_wavetable));
    ASSERT(_ovl_end <= 0xA0017000, "SRAM1 engine overlay overflow")
    .xsram 0xA001A200 (NOLOAD) : SUBALIGN(4) {
        _xsram_start = .;
        *eng/xdsp.o(.bss .bss.* COMMON)
        *eng/xhost.o(.bss .bss.* COMMON)
        . = ALIGN(4);
        _xsram_end = .;
    }
    ASSERT(_xsram_end <= 0xA001D000, "SRAM1 shared DSP area overflow")

    .bss ALIGN(_image_end, 16) (NOLOAD) : SUBALIGN(4) {
        _bss_start = .;
        *(.bss.a16 .bss.a16.*)  /* first, at the 16-aligned start: SUBALIGN would undo their own alignment (16-byte multiples:
                             * movem bursts a 16-byte SDRAM line, KBSS16) */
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
        . = ALIGN(4);
        _rtz_sram1_start = .;           /* (1.61) tools/rtsram.py: the kernel's data moved here, cleared by _start */
        *(.rtz.sram1 .rtz.sram1.*)
        . = ALIGN(4);
        _rtz_sram1_end = .;
        . = ALIGN(16);
        _sram1_end = .;
    }
    ASSERT(_sram1_end <= 0xA0017000, "SRAM1 DMA area overflow")

    /* SRAM1 0xA0017000..0xA0017FEF (4 KB): under the reset stack (0xA0018000, only while leaving to the stock
     * firmware) and the flash loader's trace word (0xA0017FFC, at boot, before this firmware): free while it runs.
     * NOLOAD, not cleared: the owner initialises it.  (PORTING.md rule 19) */
    .sram1m 0xA0017000 (NOLOAD) : {
        *(.sram1m.bss .sram1m.bss.*)
        . = ALIGN(4);
        _rtz_sram1m_start = .;          /* (1.61) tools/rtsram.py */
        *(.rtz.sram1m .rtz.sram1m.*)
        . = ALIGN(4);
        _rtz_sram1m_end = .;
        _sram1m_end = .;
    }
    ASSERT(_sram1m_end <= 0xA0017FF0, "SRAM1 middle area (4 KB) overflow")

    /* SRAM1 above the reset stack (0xA0018000, used only while leaving to
     * the stock firmware): voice prefetch buffers.  Below the stock SD
     * driver area (0xA001D530), which only the stock firmware uses. */
    .sram1hi 0xA0018000 (NOLOAD) : {
        *(.sram1hi.bss .sram1hi.bss.*)
        . = ALIGN(4);
        _rtz_sram1hi_start = .;         /* (1.61) tools/rtsram.py */
        *(.rtz.sram1hi .rtz.sram1hi.*)
        . = ALIGN(4);
        _rtz_sram1hi_end = .;
        . = ALIGN(16);
        _sram1hi_end = .;
    }
    ASSERT(_sram1hi_end <= 0xA001D000, "SRAM1 high area overflow")

    /* SRAM1's top 12 KB (0xA001D000..0xA001FFFF): hot code and initialised data, loaded after .sram (its LMA) and copied by
     * _start, like SRAM0.  Nothing of this firmware used it before: the stock firmware keeps its SD driver there
     * (0xA001D530) only while it runs itself, and the flash loader / the reset to the stock firmware touch only
     * 0xA0017FFC and the stack under 0xA0018000.  Code runs from it as from SRAM0 (RAMBAR1 0x...221: fetches allowed),
     * one cycle, outside the 8 KB I-cache.  (PORTING.md rule 19) */
    .sram1x 0xA001D000 : AT(_sram_lma_end) SUBALIGN(4) {
        _sram1x_start = .;
        *(.sram1.text .sram1.text.*)
        *(.sram1.data .sram1.data.*)
        . = ALIGN(4);
        _sram1x_end = .;
    }
    _sram1x_load = LOADADDR(.sram1x);
    ASSERT(_sram1x_end <= 0xA0020000, "SRAM1 top (12 KB) overflow")

    ASSERT(_sram1_end <= _ovl_start, "SRAM1 DMA area runs into the engine overlay")
    ASSERT(_sram1hi_end <= _xsram_start, "SRAM1 high area runs into the shared DSP area")

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.debug*) }
}

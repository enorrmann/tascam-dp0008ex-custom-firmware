| End marker of the extension: hooks only call extension code when it loaded.
        .section .ext.last,"a"
        .balign 4
        .globl  ext_end_magic, ext_end
ext_end_magic:
        .long   0x41554453, 0x54415445, ext_end_magic   | "AUDS" "TATE" + own address
ext_end:

| ext_probe: data loaded by the flash loader into the app extension.
|
| Canary pattern, 96 blocks of 1 KB: the first word of each block is its own
| address, the other 255 words are 0x5aa53cc3.  Any write by anyone to this
| RAM changes it; the probe re-reads it all the time (read-only test).

        .section .ext.pattern,"a"
        .balign 1024
        .globl  probe_pat_start, probe_pat_end
probe_pat_start:
        .rept   96
        .long   .
        .rept   255
        .long   0x5aa53cc3
        .endr
        .endr
probe_pat_end:

| End marker: the very last bytes of the extension.  The LZSS loader writes
| the section in order, so a correct marker means everything before it was
| loaded.  The hooks (in caves) only call extension code when it is present.
        .section .ext.last,"a"
        .balign 4
        .globl  ext_end_magic, ext_end
ext_end_magic:
        .long   0x45585450, 0x524f4245, ext_end_magic   | "EXTP" "ROBE" + own address
ext_end:

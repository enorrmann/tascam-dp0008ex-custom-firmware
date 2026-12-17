#!/usr/bin/env python3
"""mkld.py kernel.ld out.ld: the kernel's linker script, plus the JT-4000's
SRAM1 areas (the 5249 has no data cache: a variable in the SDRAM costs a
16-bit bus access each time; in SRAM1 one cycle).

 - the overlay: every engine below keeps its variables (.bss) at the same
   SRAM1 address, one engine at a time.  xeng_ui clears it when an engine
   starts (its init then sets it up, as at power on).
 - the shared DSP's variables (xdsp, xhost), cleared once at start; their
   initialised data (.data) in SRAM0's fixed part (copied at boot).

ACID and TRANCE keep theirs where they were (their hot state is in SRAM0).

And the code: the I-cache is 8 KB, direct mapped, filled from that slow
SDRAM; two hot routines on the same lines evict each other every sample,
and which do depends on the link.  So the playing engine's code runs from
SRAM0 (no cache, one cycle): an overlay after SRAM0's fixed part, loaded
by xeng_ui when the engine starts (the JT engine's own when it is back).
 - CODE_ALL: the engine's whole .text (and its .ovl.data)
 - CODE_HOT: only what it marks XO_CODE / XO_DATA (TRANCE: TR_CODE and
   trance_cf.S, the JT engine: JT_FAST_CODE): their .text is larger than the room.
Every engine's initialised data (.data: P, seq, flags read each sample)
goes with its code into the SRAM0 overlay, back to its initial values when
the engine starts (as at power on); the JT engine's stays in the SDRAM."""
import sys

OVL = ["acid2", "bioswarm", "choir", "drone", "gatehouse", "groove", "override", "rungler",
       "soundbox", "speak", "spore", "strum", "zapbox", "wavetable"]
SHARED = ["xdsp", "xhost"]
OVL_AT, OVL_TOP = 0xA0012200, 0xA0017000      # above the DMA buffers, below the loader's trace word
SH_AT, SH_TOP = 0xA001A200, 0xA001D000        # above the voice prefetch buffers (.sram1hi)

CODE_ALL = ["acid", "acid2", "wavetable", "drone", "soundbox", "gatehouse", "choir", "speak", "groove",
            "strum", "rungler", "spore"]
CODE_HOT = {"jt": "*core/synth.o", "trance": "*eng/trance*.o", "zapbox": "*eng/zapbox.o",
            "bioswarm": "*eng/bioswarm.o", "override": "*eng/override.o"}

# only hot code in SRAM (PORTING.md rule 19): a CODE_ALL engine's UI and event functions (the page drawing, keys,
# presets, load / save, start / stop) stay in the SDRAM's .text, before the overlay takes the rest of its .text
# (-ffunction-sections: a section per function; the engines name them <prefix>_draw, ...). One the audio calls after
# all would only run slower, from the SDRAM.
COLD = ["*_draw", "*_event", "*_status", "*_key", "*_preset", "*_fx", "*_stop", "*_init", "*_busy", "*_load",
        "*_save", "*_reset", "*_pad_leds", "show_*", "toggle", "value", "line_*"]

src, dst = sys.argv[1], sys.argv[2]
if len(sys.argv) > 3:                           # the engines in the build (Makefile ENGINES)
    on = set(sys.argv[3:]) | {"jt"}
    OVL = [e for e in OVL if e in on]
    CODE_ALL = [e for e in CODE_ALL if e in on]
    CODE_HOT = {e: f for e, f in CODE_HOT.items() if e in on}
s = open(src).read()

DATA_OVL = CODE_ALL + [e for e in CODE_HOT if e != "jt"]

# their .text out of the common rule, into their overlay member
rule = "        *(.text .text.*)\n"
assert s.count(rule) == 1, "kernel.ld changed: no .text rule"
ex = "EXCLUDE_FILE(%s)" % " ".join("*eng/%s.o" % e for e in CODE_ALL)
s = s.replace(rule, "        *(%s .text %s .text.*)\n" % (ex, ex) +
              "".join("        *eng/%s.o(%s)\n" % (e, " ".join(".text." + c for c in COLD)) for e in CODE_ALL))

# the engines' and xhost / xdsp's .data out of the common rule
rule = "        *(.data .data.*)\n"
assert s.count(rule) == 1, "kernel.ld changed: no .data rule"
ex = "EXCLUDE_FILE(%s)" % " ".join(["*eng/%s.o" % e for e in DATA_OVL + SHARED])
s = s.replace(rule, "        *(%s .data %s .data.*)\n" % (ex, ex))
rule = "        *(.sram.data .sram.data.*)\n"
assert s.count(rule) == 1, "kernel.ld changed: no .sram.data rule"
s = s.replace(rule, rule + "".join("        *eng/%s.o(.data .data.*)\n" % e for e in SHARED))

mark = "    _sram_load = LOADADDR(.sram);\n"
assert s.count(mark) == 1, "kernel.ld changed: no _sram_load"
names = ["jt"] + (["trance"] if "trance" in CODE_HOT else []) + [e for e in CODE_ALL] + \
        [e for e in CODE_HOT if e not in ("jt", "trance")]
oc = ["    /* ---- tools/mkld.py: the playing engine's code in SRAM0 ---- */",
      "    OVERLAY ALIGN(ADDR(.sram) + SIZEOF(.sram), 16) : AT (LOADADDR(.sram) + SIZEOF(.sram))",
      "    {"]
for n in names:
    if n in CODE_HOT:
        oc.append("        .oc_%s { %s(.ovl.text .ovl.text.* .ovl.data .ovl.data.*%s) . = ALIGN(4); }"
                  % (n, CODE_HOT[n], "" if n == "jt" else " .data .data.*"))
    else:
        oc.append("        .oc_%s { *eng/%s.o(.text .text.* .ovl.text .ovl.text.* .ovl.data .ovl.data.* .data .data.*) . = ALIGN(4); }" % (n, n))
oc.append("    }")
mxs = "SIZEOF(.oc_%s)" % names[0]
for n in names[1:]:
    mxs = "MAX(%s, SIZEOF(.oc_%s))" % (mxs, n)
oc += ["    _ovlc_start = ADDR(.oc_%s);" % names[0],
       "    _ovlc_end = _ovlc_start + %s;" % mxs,
       '    ASSERT(_ovlc_end <= 0xA0008000, "SRAM0 engine code overlay overflow")',
       "    _ovlc_load_end = LOADADDR(.oc_%s) + SIZEOF(.oc_%s);" % (names[-1], names[-1]), ""]
s = s.replace(mark, mark + "\n".join(oc) + "\n")
old = "    _sram_lma_end = _sram_load + SIZEOF(.sram);"
assert s.count(old) == 1, "kernel.ld changed: no _sram_lma_end"
s = s.replace(old, "    _sram_lma_end = _ovlc_load_end;              /* the overlay's load images, then .sram1x */")
mark = "    .bss ALIGN(_image_end, 16)"
assert s.count(mark) == 1, "kernel.ld changed: no .bss line"
ins = ["    /* ---- tools/mkld.py: JT-4000 SRAM1 areas ---- */"]
for e in OVL:
    ins.append("    .ov_%s 0x%08X (NOLOAD) : SUBALIGN(4) { *eng/%s.o(.bss .bss.* COMMON) . = ALIGN(4); }" % (e, OVL_AT, e))
mx = "SIZEOF(.ov_%s)" % OVL[0] if OVL else "0"
for e in OVL[1:]:
    mx = "MAX(%s, SIZEOF(.ov_%s))" % (mx, e)
ins += ["    _ovl_start = 0x%08X;" % OVL_AT,
        "    _ovl_end = _ovl_start + %s;" % mx,
        '    ASSERT(_ovl_end <= 0x%08X, "SRAM1 engine overlay overflow")' % OVL_TOP,
        "    .xsram 0x%08X (NOLOAD) : SUBALIGN(4) {" % SH_AT,
        "        _xsram_start = .;"]
ins += ["        *eng/%s.o(.bss .bss.* COMMON)" % e for e in SHARED]
ins += ["        . = ALIGN(4);",
        "        _xsram_end = .;",
        "    }",
        '    ASSERT(_xsram_end <= 0x%08X, "SRAM1 shared DSP area overflow")' % SH_TOP, ""]
s = s.replace(mark, "\n".join(ins) + "\n" + mark)
tail = "    /DISCARD/"
assert s.count(tail) == 1
s = s.replace(tail, '    ASSERT(_sram1_end <= _ovl_start, "SRAM1 DMA area runs into the engine overlay")\n'
                    '    ASSERT(_sram1hi_end <= _xsram_start, "SRAM1 high area runs into the shared DSP area")\n\n' + tail)
open(dst, "w").write(s)

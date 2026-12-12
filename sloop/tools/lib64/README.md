# lib64 check

`port/lib64.c` holds the 64-bit arithmetic gcc calls on the unit: `__muldi3`,
`__udivmoddi4`, `__divdi3` and friends. The distribution's libgcc is 68020
code.

`./check.sh` builds `lib64.c` on the PC under other names and compares it
with the PC's own 64-bit C over 5 million random and edge operands. It
covers every path of `__udivmoddi4`: 32 / 32, 64 / 32 by the kernel's `cf_udiv64` (`dsplib/cfint.h`: two
hardware divides, Hacker's Delight `divlu2`) and the 64 / 64
shift-subtract. It also covers the signed ones. Run it after you touch
`lib64.c`. Expected output: `differ 0`.

`__muldi3` is not covered here: its union is big-endian (the unit's byte
order) and the PC is little-endian. The bench and the golden renders cover
it.

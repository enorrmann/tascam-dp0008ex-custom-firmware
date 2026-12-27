; drum machine pattern (TRACK EDIT)
[pattern]
format = dmtrk 1
length = 32
bpm = 97
spb = 3
swing = 61
mute = 2 5

[events]
; step track = note inst vel gate [chord phrase]  (hex; gate 06 = 1 step, 00 = until
;   the track's next event; chord = set 01..64, phrase = style 1-9 + variation 1-C;
;   a phrase runs until the track's next event, gate = each hit, 00 = to the next hit)
00 T1 = C-4 01 64 06
05 T4 = C#5 4A 7F FF
08 T3 = D-4 02 70 00 0C 2A
31 T8 = C-0 80 01 01

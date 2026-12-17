#!/bin/sh
# drumseq host check, checked itself: each line below changes the module a little (a copy of ../dseq.c, in out/mut/),
# builds the check with it and runs it; every change must be caught (the check fails).  A change not caught: the
# check does not reach that code.   ./mutate.sh  (after make)
set -e
cd "$(dirname "$0")"
CC=${CC:-cc}
mkdir -p out/mut
total=0; caught=0
while IFS='|' read -r name from to; do
    [ -z "$name" ] && continue
    case "$name" in \#*) continue ;; esac
    total=$((total + 1))
    sed "s|$from|$to|" ../dseq.c > out/mut/dseq.c
    if cmp -s ../dseq.c out/mut/dseq.c; then
        echo "  $name: the line is not in dseq.c (update mutate.sh)"; continue
    fi
    cp ../dseq.h out/mut/dseq.h
    $CC -O2 -w -c -o out/mut/dseq.o out/mut/dseq.c
    $CC -O2 -w -o out/mut/dseqtest dseqtest.c out/mut/dseq.o out/ref_sloop.o -lm
    if out/mut/dseqtest 4 100000 > out/mut/log 2>&1; then
        echo "  $name: NOT caught"
    else
        caught=$((caught + 1))
        echo "  $name: caught ($(grep -m1 DIFFER out/mut/log | sed 's/^DIFFER //'))"
    fi
done <<'EOF'
swing|u / 200u|u / 199u
swing on triplets|return div < 4u;|return div < 5u;
rec latency|#define REC_LAT 512u|#define REC_LAT 500u
click accent|beat % 4u == 0u|beat % 4u == 1u
ghost threshold|vel < 56u|vel < 57u
take tempo kept|e <= 1030u|e <= 1040u
DIV change|d->seq_abs = abs;                        /\* DIV|d->seq_abs = abs + 1u;                   /* DIV
micro clamp|m < DSEQ_MICRO_MIN ? DSEQ_MICRO_MIN|m < DSEQ_MICRO_MIN + 1 ? DSEQ_MICRO_MIN + 1
soft velocity|{0, 42, 72, 127}|{0, 42, 73, 127}
roll ratchet|hits > 1u ? hits - 1u|hits > 2u ? hits - 1u
lock let go|        } else if (pget(d, p) == d->lk_set\[i\]) {|        } else if (pget(d, p) != d->lk_set[i]) {
lock base|            d->lk_base\[i\] = (int16_t)pget(d, p);       /\* turned|            d->lk_base[i] = 0;       /* turned
fill condition|return c == DSEQ_FC_FILL ? d->fill_now|return c == DSEQ_FC_FILL ? 1u
fill bar|        d->fill_bar_on = d->fill_arm;|        d->fill_bar_on = 1;
erase one undo|    if (!d->er_lanes)|    if (1)
count-in beat|            } else if (b != d->ci_beat) {|            } else if (b != d->ci_beat + 1u) {
EOF
echo "caught $caught of $total"
[ "$caught" -eq "$total" ]

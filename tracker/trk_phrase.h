/* tracker: phrase definitions, internal to the library (trk_phrase.c). */
#ifndef TRK_PHRASE_H
#define TRK_PHRASE_H

#include "tracker.h"

#define TRK_PT_BEAT 48             /* beat grid: 1/48 beat (16th = 12, 8th triplet = 16, 16th triplet = 8) */

enum { TRK_PK_ARP, TRK_PK_RATE, TRK_PK_PAT };
enum { TRK_ARP_UP1, TRK_ARP_UPDN1, TRK_ARP_DN1, TRK_ARP_DN2, TRK_ARP_UPDN2, TRK_ARP_UP2 };

struct trk_phr_def {
    uint8_t  kind;                 /* TRK_PK_* */
    uint8_t  mode;                 /* arpeggio: TRK_ARP_* */
    uint16_t rate;                 /* ARP / RATE: a hit every rate (grid units) */
    const char *pat;               /* PAT: one char per slot (see trk_phrase.c) */
    uint8_t  plen;                 /* PAT: slots in the cycle */
    uint16_t slot;                 /* PAT: grid units per slot */
};

/* 0 = phr is no phrase */
int trk_phr_def(uint8_t phr, struct trk_phr_def *d);
/* cycle length in grid units */
uint32_t trk_phr_cycle(const struct trk_phr_def *d);
/* the first hit at or after grid position pt (absolute): its position,
 * length (grid units) and what it plays (pattern char; 'A' arpeggio) */
uint32_t trk_phr_next(const struct trk_phr_def *d, uint32_t pt, uint32_t *len, char *what);
/* arpeggio note number i of the chord (n notes, ascending), in semitones */
int trk_arp_note(const uint8_t *note, int n, int mode, uint32_t i);

#endif

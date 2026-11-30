/* Okumura LZSS encoder matching the TASCAM DP-008/EX decoder:
 * N=4096, F=18, THRESHOLD=2, ring init r=N-F (0xFEE), s=0, zero pre-fill,
 * flag byte LSB-first (1=literal, 0=match), pos=b0|((b1&0xF0)<<4), len=(b1&0xF)+3.
 * Usage: lzss_encode IN OUT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define N 4096
#define F 18
#define THRESHOLD 2
#define NIL N

static unsigned char text_buf[N + F - 1];
static int dad[N + 1], lson[N + 1], rson[N + 256 + 1];
static int match_position, match_length;

static void InitTree(void)
{
    int i;
    for (i = N + 1; i <= N + 256; i++) rson[i] = NIL;
    for (i = 0; i < N; i++) dad[i] = NIL;
}

static void InsertNode(int r)
{
    int i, p, cmp;
    unsigned char *key;

    cmp = 1; key = &text_buf[r]; p = N + 1 + key[0];
    lson[r] = rson[r] = NIL; match_length = 0;
    for (;;) {
        if (cmp >= 0) {
            if (rson[p] != NIL) p = rson[p];
            else { rson[p] = r; dad[r] = p; return; }
        } else {
            if (lson[p] != NIL) p = lson[p];
            else { lson[p] = r; dad[r] = p; return; }
        }
        for (i = 1; i < F; i++)
            if ((cmp = key[i] - text_buf[p + i]) != 0) break;
        if (i > match_length) {
            match_position = p;
            if ((match_length = i) >= F) break;
        }
    }
    dad[r] = dad[p]; lson[r] = lson[p]; rson[r] = rson[p];
    dad[lson[p]] = r; dad[rson[p]] = r;
    if (rson[dad[p]] == p) rson[dad[p]] = r;
    else lson[dad[p]] = r;
    dad[p] = NIL;
}

static void DeleteNode(int p)
{
    int q;

    if (dad[p] == NIL) return;
    if (rson[p] == NIL) q = lson[p];
    else if (lson[p] == NIL) q = rson[p];
    else {
        q = lson[p];
        if (rson[q] != NIL) {
            do { q = rson[q]; } while (rson[q] != NIL);
            rson[dad[q]] = lson[q]; dad[lson[q]] = dad[q];
            lson[q] = lson[p]; dad[lson[p]] = q;
        }
        rson[q] = rson[p]; dad[rson[p]] = q;
    }
    dad[q] = dad[p];
    if (rson[dad[p]] == p) rson[dad[p]] = q;
    else lson[dad[p]] = q;
    dad[p] = NIL;
}

int main(int argc, char **argv)
{
    int i, c, len, r, s, last_match_length, code_buf_ptr;
    unsigned char code_buf[17], mask;
    FILE *in, *out;
    unsigned char *data;
    long n, pos;

    if (argc != 3) { fprintf(stderr, "usage: %s IN OUT\n", argv[0]); return 2; }
    in = fopen(argv[1], "rb");
    if (!in) { perror(argv[1]); return 1; }
    fseek(in, 0, SEEK_END); n = ftell(in); fseek(in, 0, SEEK_SET);
    data = malloc(n ? n : 1);
    if (fread(data, 1, n, in) != (size_t)n) { fprintf(stderr, "read error\n"); return 1; }
    fclose(in);
    out = fopen(argv[2], "wb");
    if (!out) { perror(argv[2]); return 1; }
    pos = 0;
#define GETC() (pos < n ? data[pos++] : EOF)

    memset(text_buf, 0, sizeof text_buf);
    InitTree();
    code_buf[0] = 0; code_buf_ptr = mask = 1;
    s = 0; r = N - F;
    for (len = 0; len < F && (c = GETC()) != EOF; len++)
        text_buf[r + len] = c;
    if (len == 0) { fclose(out); return 0; }
    for (i = 1; i <= F; i++) InsertNode(r - i);
    InsertNode(r);
    do {
        if (match_length > len) match_length = len;
        if (match_length <= THRESHOLD) {
            match_length = 1; code_buf[0] |= mask; code_buf[code_buf_ptr++] = text_buf[r];
        } else {
            code_buf[code_buf_ptr++] = (unsigned char)match_position;
            code_buf[code_buf_ptr++] = (unsigned char)
                (((match_position >> 4) & 0xf0) | (match_length - (THRESHOLD + 1)));
        }
        if ((mask <<= 1) == 0) {
            for (i = 0; i < code_buf_ptr; i++) putc(code_buf[i], out);
            code_buf[0] = 0; code_buf_ptr = mask = 1;
        }
        last_match_length = match_length;
        for (i = 0; i < last_match_length && (c = GETC()) != EOF; i++) {
            DeleteNode(s); text_buf[s] = c;
            if (s < F - 1) text_buf[s + N] = c;
            s = (s + 1) & (N - 1); r = (r + 1) & (N - 1);
            InsertNode(r);
        }
        while (i++ < last_match_length) {
            DeleteNode(s);
            s = (s + 1) & (N - 1); r = (r + 1) & (N - 1);
            if (--len) InsertNode(r);
        }
    } while (len > 0);
    if (code_buf_ptr > 1)
        for (i = 0; i < code_buf_ptr; i++) putc(code_buf[i], out);
    fclose(out);
    free(data);
    return 0;
}
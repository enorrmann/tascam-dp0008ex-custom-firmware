/*
 * kboot_unlz: LZ4 block (no frame) -> dst, until dst_end; the JT-4000's
 * kernel payload as jt4000/tools/mkpayload_lz.py packs it.  Byte loops
 * only: no library calls (checked by the image build: kboot links alone).
 */
typedef unsigned char u8;

__attribute__((optimize("no-tree-loop-distribute-patterns")))
void kboot_unlz(const u8 *src, u8 *dst, u8 *dst_end)
{
    while (dst < dst_end) {
        unsigned tok = *src++, n = tok >> 4, b;
        const u8 *m;
        if (n == 15)
            do { b = *src++; n += b; } while (b == 255);
        while (n--)
            *dst++ = *src++;
        if (dst >= dst_end)
            break;
        m = dst - (src[0] | src[1] << 8);
        src += 2;
        n = tok & 15;
        if (n == 15)
            do { b = *src++; n += b; } while (b == 255);
        n += 4;
        while (n--)
            *dst++ = *m++;
    }
}

#define SHIM_DC_R (1.0f - 20.0f * TWOPI / HSR)   /* the shimmer loop's DC blocker, ~20 Hz at the half rate */
INL void half_rate(float il, float ir, float *out, float fb, float dmix, int ping, float dlp, float rev_wet,
                      const float *g, float damp_a, float shimmer)
{
    float dsamp, drp, dfr, el, er, fbl, fbr, rin, y[NFDN], sum = 0.0f, wl, wr;
    uint32_t d0, d1, a, q;
    /* DELAY: smoothed time, filtered and saturated feedback, ping-pong */
    fx.dly_time_smooth += (sm[P_DLY_TIME] - fx.dly_time_smooth) * 0.0008f;
    dsamp = clampf(fx.dly_time_smooth * 0.001f * HSR, 1.0f, (float)(DLY_LEN - 4u));
    drp = (float)fx.dly_w - dsamp;
    if (drp < 0.0f)
        drp += (float)DLY_LEN;
    d0 = (uint32_t)drp;
    dfr = drp - (float)d0;
    if (d0 >= DLY_LEN)
        d0 -= DLY_LEN;
    d1 = d0 + 1u >= DLY_LEN ? 0u : d0 + 1u;
    el = ((float)dly[0][d0] + (float)(dly[0][d1] - dly[0][d0]) * dfr) * (1.0f / 16384.0f);
    er = ((float)dly[1][d0] + (float)(dly[1][d1] - dly[1][d0]) * dfr) * (1.0f / 16384.0f);
    fx.dly_lp[0] += dlp * (el - fx.dly_lp[0]);
    fx.dly_lp[1] += dlp * (er - fx.dly_lp[1]);
    fbl = tanh_fast(fx.dly_lp[0] * fb);
    fbr = tanh_fast(fx.dly_lp[1] * fb);
    {
        float wl0 = ping ? (il + ir) * 0.5f + fbr : il + fbl, wr0 = ping ? fbl : ir + fbr;
        dly[0][fx.dly_w] = (int16_t)clampf(wl0 * 16384.0f, -32767.0f, 32767.0f);
        dly[1][fx.dly_w] = (int16_t)clampf(wr0 * 16384.0f, -32767.0f, 32767.0f);
    }
    if (++fx.dly_w >= DLY_LEN)
        fx.dly_w = 0;
    out[0] = el * dmix;
    out[1] = er * dmix;

    /* REVERB: four diffusers, an 8-line FDN (Householder) with damping, an optional +12 st shimmer */
    rin = (il + ir + out[0] + out[1]) * 0.5f + fx.shim_fb * shimmer * 0.16f;
    for (a = 0; a < 4u; a++) {
        float *buf = ap[a], dd = buf[fx.ap_w[a]], v = rin + 0.6f * dd;
        buf[fx.ap_w[a]] = v;
        rin = dd - 0.6f * v;
        if (++fx.ap_w[a] >= fx.ap_len[a])
            fx.ap_w[a] = 0;
    }
    fx.rev_ph1 += 0.31f / HSR;
    if (fx.rev_ph1 > 1.0f)
        fx.rev_ph1 -= 1.0f;
    fx.rev_ph2 += 0.47f / HSR;
    if (fx.rev_ph2 > 1.0f)
        fx.rev_ph2 -= 1.0f;
    if ((fx.mod_k++ & 15u) == 0) {       /* the two modulated lines' offsets, every 16 samples */
        fx.mod1 = 6.0f * (1.0f + fm_sin_turns(fx.rev_ph1));
        fx.mod5 = 6.0f * (1.0f + fm_sin_turns(fx.rev_ph2));
    }
    for (q = 0; q < NFDN; q++) {
        float mod = q == 1u ? fx.mod1 : q == 5u ? fx.mod5 : 0.0f;
        float *line = fdn_mem + fx.fdn_off[q], rpos = (float)fx.fdn_w[q] - (float)fx.fdn_len[q] - mod, rf, v;
        uint32_t r0, r1, cap = fx.fdn_cap[q];
        while (rpos < 0.0f)
            rpos += (float)cap;
        r0 = (uint32_t)rpos;
        rf = rpos - (float)r0;
        if (r0 >= cap)
            r0 -= cap;
        r1 = r0 + 1u >= cap ? 0u : r0 + 1u;
        v = line[r0] + (line[r1] - line[r0]) * rf;
        fx.fdn_lp[q] += damp_a * (v - fx.fdn_lp[q]);
        y[q] = fx.fdn_lp[q] * g[q];
        sum += y[q];
    }
    sum *= 0.25f;
    for (q = 0; q < NFDN; q++) {
        float inj = (q & 1u) ? ((q & 2u) ? -rin : rin) : ((q & 2u) ? rin : -rin);
        fdn_mem[fx.fdn_off[q] + fx.fdn_w[q]] = fm_flush(y[q] - sum + inj * 0.5f);
        if (++fx.fdn_w[q] >= fx.fdn_cap[q])
            fx.fdn_w[q] = 0;
    }
    wl = (y[2] - y[0] + y[6] - y[4]) * 0.6f;
    wr = (y[1] - y[3] + y[5] - y[7]) * 0.6f;
    if (shimmer > 0.001f) {
        float o = 0.0f;
        uint32_t t;
        shim[fx.shim_w] = (wl + wr) * 0.25f;
        fx.shim_ph += 1.0f / SHIM_W;
        if (fx.shim_ph >= 1.0f)
            fx.shim_ph -= 1.0f;
        for (t = 0; t < 2u; t++) {
            float ph = fx.shim_ph + (float)t * 0.5f, dd, rp2, sf;
            uint32_t s0, s1;
            if (ph >= 1.0f)
                ph -= 1.0f;
            dd = (1.0f - ph) * SHIM_W + 2.0f;
            rp2 = (float)fx.shim_w - dd;
            while (rp2 < 0.0f)
                rp2 += (float)SHIM_LEN;
            s0 = (uint32_t)rp2 & (SHIM_LEN - 1u);
            sf = rp2 - fm_floorf(rp2);
            s1 = (s0 + 1u) & (SHIM_LEN - 1u);
            o += (shim[s0] + (shim[s1] - shim[s0]) * sf) * (1.0f - fm_fabsf(2.0f * ph - 1.0f));   /* a triangle crossfade */
        }
        fx.shim_w = (fx.shim_w + 1u) & (SHIM_LEN - 1u);
        fx.shim_lp += 0.4f * (o - fx.shim_lp);
        /* no DC round the loop: an octave up of 0 Hz is 0 Hz, and the reverb's own gain at DC (its long lines add
         * up) made the loop's gain over 1 at long sizes: a DC that grew until the limiter held it (~20 Hz high-pass) */
        o = fx.shim_lp - fx.shim_dx + SHIM_DC_R * fx.shim_dy;
        fx.shim_dx = fx.shim_lp;
        fx.shim_dy = fm_flush(o);
        fx.shim_fb = tanh_fast(fx.shim_dy * 0.9f);
    } else
        fx.shim_fb = 0.0f;
    out[2] = wl * rev_wet;
    out[3] = wr * rev_wet;
}

/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 the DICE contributors; the punch-in effects after Felucca's perform.c (Leo Kuroshita
 * (@kurogedelic), Hügelton Instruments, GPL-3.0-only), made mono for DICE */
/* DICE's effects, on the mix (mono, Q15-ish: a voice peaks at 28000). Part of app.c (the unity build).
 *
 * The buses: a DELAY in time with the tempo (eight times, 1/32 to 1/4; KNOB 4 its send, ALGORITHM its time), dark
 * like a tape's: it runs at 11.025 kHz (a quarter of the rate, its line 8192 samples: 0.74 s; a time longer than
 * that at a slow tempo takes the next shorter one), its feedback through a low-pass. A simple REVERB (KNOB 3 its
 * send; 0.5 to 0.9.9 a distortion stood there): Freeverb's four combs and two all-passes at full rate, mono, short
 * (feedback 0.72) and damped.
 *
 * PUNCH-IN (FX held: Felucca's PERFORM, the FX hold layer). The 16 white keys hold an effect while held:
 *   REPEAT 1/8 1/16 1/32, REVERSE, LPF, HPF, TAPE STOP, FREEZE, OCT UP, OCT DN, FLANGER, PHASER, REV THROW, ECHO
 *   THROW, and the last two nothing; black keys 1..8 mute their lane while held. With FX held the four knobs are
 *   macros: FILTER (left LPF, right HPF), CRUSH, THROW (the mix into both buses), DEPTH (the buffer effects', FLANGER's
 *   and PHASER's level; with OCT UP / DN: the shimmer). Let FX go and the macros go back to rest.
 * As Felucca: REPEAT and REVERSE start on the next 1/16 (at once while stopped), the others at once, every one ends
 * when let go with a 2.9 ms ramp; of the buffer effects (REPEAT, REVERSE, TAPE STOP, FREEZE, OCT) the last pressed
 * plays. The buffer is DICE's own: 8192 samples at 22.05 kHz (16 KB, 371 ms, as Felucca's stereo one), so a REPEAT
 * 1/8 or REVERSE needs 81 BPM or more (below, the key does nothing). Idle (no key, no macro, nothing fading), the
 * effects are skipped.
 *
 * The buffers (delay, reverb, punch-in) come from the heap at the start, before WiFi takes it (fx_init); without
 * them the effects are off and the screen says so. No 64-bit arithmetic (felucca-bsp docs/CPU.md). */

/* ---- helpers: Q15 gains on samples kept within +-2^17 (no 32-bit overflow, no 64-bit multiply) */
static inline int32_t fx_clip(int32_t x, int32_t m) { return x < -m ? -m : x > m ? m : x; }
/* ---- the master's compressor (the last thing before the DAC). The FM-1's headphone stage distorts well under the
 * DAC's full scale (0.9.7: MASTER past half; 0.9.8, 12 dB lower, peaked at about -15 dBFS clean), and drums are short peaks over little
 * energy, so a mix kept under that by its peaks sounds weak. The compressor holds the peaks down instead: an
 * envelope that follows a peak at once and lets go in about 45 ms; above CMP_T it lets an eighth of what is over
 * through (8:1); then a soft ceiling, CMP_K bending towards CMP_C, catches what is left (an attack's first
 * samples). The mix goes in 12 dB louder than 0.9.8's: what comes out is louder, its peaks no higher. 32-bit
 * integers throughout; a division a sample only while over the threshold. (No constant whose negative lies in
 * -4194304 .. -3145729: the build takes those for ROM addresses.) */
#define CMP_T 300000                     /* the threshold, about -29 dBFS */
#define CMP_K 1100000                    /* the ceiling's knee, about -17.6 dBFS */
#define CMP_C 1450000                    /* the ceiling, about -15.2 dBFS (0.9.8 peaked up to -14.5, clean): never passed */
static int32_t cmp_env;                  /* the peak envelope, in the output's units */
static int32_t cmp_g = 4096;             /* the gain now, Q12 (the make-up in it) */
#define CMP_UP 10240                     /* the make-up, Q12: x 2.5 (+8 dB), after the peaks are held down */
static inline int32_t fx_ceiling(int32_t x)    /* y = K + R e / (e + R) past K, e in 256ths */
{
    const uint32_t K = CMP_K, RS = (CMP_C - CMP_K) >> 8;
    uint32_t a = x < 0 ? (uint32_t)-x : (uint32_t)x, es;
    if (a <= K)
        return x;
    es = (a - K) >> 8;
    if (es > 262143u)
        es = 262143u;
    a = K + ((RS * es / (es + RS)) << 8);
    return x < 0 ? -(int32_t)a : (int32_t)a;
}
static inline int32_t fx_master(int32_t x)
{
    int32_t a = x < 0 ? -x : x, y;
    if (a > cmp_env)
        cmp_env = a;                                            /* a peak: at once */
    else
        cmp_env -= (cmp_env - a) >> 11;                         /* let go: about 45 ms */
    if (cmp_env > CMP_T) {                                      /* 8:1 over the threshold */
        int32_t want = CMP_T + ((cmp_env - CMP_T) >> 3);
        cmp_g = (int32_t)((uint32_t)(want >> 8) * (uint32_t)CMP_UP / (uint32_t)(cmp_env >> 8));
    } else {
        cmp_g = CMP_UP;
    }
    y = ((x >> 8) * cmp_g >> 4) + (((x & 255) * cmp_g) >> 12); /* x * g / 4096, without 64 bits */
    return fx_ceiling(y);
}
static inline int32_t gq15(int32_t x, int32_t g)                 /* x * g / 32768, g 0..32768 */
{
    return (fx_clip(x, 131071) >> 2) * g >> 13;
}
static inline int32_t fx_mix(int32_t x, int32_t y, int32_t w)    /* x towards y by w (Q15) */
{
    return w >= 32768 ? y : x + gq15(y - x, w);
}
static inline int32_t softclip(int32_t x)                        /* gentle above 16384, never past 32767 */
{
    int32_t a = x < 0 ? -x : x;
    if (a <= 16384)
        return x;
    a = 16384 + (a - 16384) / 2;
    a = a > 32767 ? 32767 : a;
    return x < 0 ? -a : a;
}
static uint32_t fx_rng_s = 0x2545F491u;
static inline uint32_t fx_rng(void)
{
    fx_rng_s ^= fx_rng_s << 13;
    fx_rng_s ^= fx_rng_s >> 17;
    fx_rng_s ^= fx_rng_s << 5;
    return fx_rng_s;
}
static int16_t fx_sine[257];                                   /* a sine's turn, Q15, 256 steps (+1 to read past) */
static inline int32_t fx_sin(uint32_t ph)                       /* the sine of a 32-bit phase, Q15 */
{
    uint32_t i = ph >> 24, f = (ph >> 16) & 255u;
    return fx_sine[i] + (((fx_sine[i + 1u] - fx_sine[i]) * (int32_t)f) >> 8);
}

#define FX_RAMP_LOG2 7
#define FX_RAMP (1 << FX_RAMP_LOG2)                             /* 128 samples, 2.9 ms */
#define FX_SLOPE (32768 / FX_RAMP)

static uint32_t beat_samples(void) { return 44100u * 60u / (bpm ? bpm : 120u); }

/* ---- the delay */
#define DL_N 8192u                                              /* samples at 11.025 kHz: 0.74 s */
#define DL_NDIV 8u                                              /* the delay's times, shortest first, in 24ths of a beat */
static const uint8_t DL_DIV[DL_NDIV] = {3, 4, 6, 8, 12, 16, 18, 24};
static const char *const DL_NAME[DL_NDIV] = {"1/32", "1/16T", "1/16", "1/8T", "1/8", "1/4T", "1/8.", "1/4"};
static struct {
    int16_t *buf;
    uint32_t wp, n4;
    int32_t acc, y0, y1, lp;                                    /* the 4 inputs summed; the last two outs; the tone */
    int32_t fb;                                                 /* feedback, Q15 */
} dl;
static volatile uint8_t dl_div = 4, dl_send;                    /* the main loop's: time (DL_DIV), send 0..127 */

static uint32_t dl_len(void)                                    /* the time in samples at 11.025 kHz, in the line */
{
    int d = dl_div;
    for (; d >= 0; d--) {
        uint32_t n = 11025u * 60u / (bpm ? bpm : 120u) * DL_DIV[d] / 24u;
        if (n < DL_N - 1u)
            return n;
    }
    return DL_N - 2u;
}
/* one sample in (the send), one out (the echoes) */
static inline int32_t dl_tick(int32_t x, uint32_t len)
{
    int32_t out;
    dl.acc += x;
    if (++dl.n4 >= 4u) {                                        /* a quarter of the rate */
        int32_t in = dl.acc >> 2, y = dl.buf[(dl.wp + DL_N - len) & (DL_N - 1u)] << 1;
        dl.acc = 0;
        dl.n4 = 0;
        dl.lp += (y - dl.lp) >> 1;                              /* the tape's darkness, again at each pass */
        dl.buf[dl.wp] = (int16_t)fx_clip((in + gq15(dl.lp, dl.fb)) >> 1, 32767);
        dl.wp = (dl.wp + 1u) & (DL_N - 1u);
        dl.y0 = dl.y1;
        dl.y1 = y;
    }
    out = dl.y0 + (((dl.y1 - dl.y0) * (int32_t)dl.n4) >> 2);   /* (between the last two: no steps) */
    return out;
}

/* ---- the reverb: Freeverb's tunings (44.1 kHz), mono, short */
static volatile uint8_t rv_send;                                /* the main loop's: 0..127 */
static const uint16_t RV_COMB[4] = {1116, 1188, 1277, 1356};
static const uint16_t RV_AP[2] = {556, 441};
#define RV_TOTAL (1116u + 1188u + 1277u + 1356u + 556u + 441u)
static struct {
    int16_t *c[4], *a[2];
    uint16_t ci[4], ai[2];
    int32_t cl[4];                                              /* each comb's damping state */
} rv;
#define RV_FB 23593                                             /* feedback, Q15: 0.72 (a short room) */
#define RV_DAMP 13107                                           /* damping, Q15: 0.4 */
static inline int32_t rv_tick(int32_t x)
{
    int32_t in = x >> 2, out = 0, k;                            /* (x / 4: 0.5's was x / 8, too faint) */
    for (k = 0; k < 4; k++) {
        int32_t y = rv.c[k][rv.ci[k]];
        rv.cl[k] = y + gq15(rv.cl[k] - y, RV_DAMP);
        rv.c[k][rv.ci[k]] = (int16_t)fx_clip(in + gq15(rv.cl[k], RV_FB), 32767);
        if (++rv.ci[k] >= RV_COMB[k])
            rv.ci[k] = 0;
        out += y;
    }
    for (k = 0; k < 2; k++) {
        int32_t b = rv.a[k][rv.ai[k]];
        rv.a[k][rv.ai[k]] = (int16_t)fx_clip(out + (b >> 1), 32767);
        out = b - out;
        if (++rv.ai[k] >= RV_AP[k])
            rv.ai[k] = 0;
    }
    return out;                                                 /* (about twice the input's level at full send) */
}

/* ---- PUNCH-IN */
enum { PF_R8, PF_R16, PF_R32, PF_REV, PF_LPF, PF_HPF, PF_TAPE, PF_FRZ, PF_OUP, PF_ODN, PF_FLG, PF_PHS,
       PF_RTHR, PF_ETHR, PF_N };                                 /* (PF_RTHR: REV THROW; 0.5 to 0.9.9 DIST THROW) */
static const char *const PF_NAME[PF_N] = {"REPEAT 1/8", "REPEAT 1/16", "REPEAT 1/32", "REVERSE", "LPF", "HPF",
                                          "TAPE STOP", "FREEZE", "OCT UP", "OCT DN", "FLANGER", "PHASER",
                                          "REV THROW", "ECHO THROW"};
#define PF_KEYS 16u
static const uint8_t PF_MAP[PF_KEYS] = {PF_R8, PF_R16, PF_R32, PF_REV, PF_LPF, PF_HPF, PF_TAPE, PF_FRZ, PF_OUP, PF_ODN,
                                        PF_FLG, PF_PHS, PF_RTHR, PF_ETHR, PF_N, PF_N};
#define PF_BIT(e) (1u << (e))
#define PF_REPEAT 0x7u
#define PF_Q (PF_REPEAT | PF_BIT(PF_REV))                       /* they start on a 1/16 */
#define PF_HARM (PF_BIT(PF_OUP) | PF_BIT(PF_ODN))
#define PF_BUF (PF_REPEAT | PF_BIT(PF_REV) | PF_BIT(PF_TAPE) | PF_BIT(PF_FRZ) | PF_HARM)
#define PB_FRAMES 8192u                                         /* the buffer: 22.05 kHz frames (371 ms) */
#define PB_MAX (2u * PB_FRAMES)                                 /* the longest loop, 44.1 kHz samples */
#define PB_TAPE 32000u
#define PB_FREC 4096u
#define PB_GRAIN 2048u
#define HB_MASK 4095u
#define HB_BASE 128u
#define HB_FB 269
#define PF_TOP (63 << 8)
#define PF_LOW (14 << 8)
enum { BM_NONE, BM_LOOP, BM_TAPE, BM_FRZ, BM_HARM };
#define FL_LEN 356u
#define FL_MIN 22u
#define FL_MAX 353u
#define FL_FB 16384
#define PH_ST 4u
#define PH_FB 13107
#define THR_SLOPE 64

static volatile uint32_t perf_held;                             /* main: the effects held (PF_*) */
static volatile uint8_t perf_mute;                              /* main: lanes muted by their black key */
static volatile int8_t perf_k[4];                               /* main: FILTER -100..100, CRUSH, THROW, DEPTH 0..100 */
static uint32_t perf_ord[PF_N], perf_seq;

/* Felucca's ZDF state-variable filter table: cutoff index i (30 Hz * 2^(i / 7), 0..63), a1 a2 a3 in Q14 */
static const int16_t PF_SVF[64][3] = {
    {16349, 35, 0}, {16345, 39, 0}, {16341, 43, 0}, {16337, 47, 0}, {16332, 52, 0}, {16327, 57, 0}, {16321, 63, 0},
    {16314, 70, 0}, {16307, 77, 0}, {16299, 85, 0}, {16290, 94, 1}, {16280, 103, 1}, {16269, 114, 1},
    {16257, 126, 1}, {16244, 139, 1}, {16229, 153, 1}, {16213, 169, 2}, {16196, 186, 2}, {16176, 205, 3},
    {16154, 227, 3}, {16130, 250, 4}, {16104, 275, 5}, {16075, 303, 6}, {16043, 334, 7}, {16007, 368, 8},
    {15968, 406, 10}, {15925, 447, 13}, {15877, 492, 15}, {15824, 541, 19}, {15766, 596, 22}, {15702, 655, 27},
    {15631, 720, 33}, {15553, 791, 40}, {15467, 869, 49}, {15372, 953, 59}, {15267, 1046, 72}, {15151, 1146, 87},
    {15024, 1255, 105}, {14883, 1374, 127}, {14729, 1502, 153}, {14559, 1640, 185}, {14372, 1790, 223},
    {14166, 1950, 268}, {13940, 2121, 323}, {13692, 2304, 388}, {13420, 2499, 465}, {13122, 2704, 557},
    {12797, 2921, 667}, {12441, 3147, 796}, {12053, 3382, 949}, {11631, 3624, 1129}, {11173, 3870, 1341},
    {10677, 4119, 1589}, {10140, 4365, 1879}, {9562, 4605, 2218}, {8940, 4832, 2612}, {8274, 5040, 3070},
    {7563, 5219, 3602}, {6807, 5359, 4219}, {6006, 5444, 4934}, {5163, 5456, 5766}, {4282, 5369, 6733},
    {3372, 5149, 7863}, {2449, 4745, 9190},
};
/* PHASER's stage coefficient (Q14) for a break of 150 Hz * 2^(5 i / 32) */
static const int16_t PH_A[33] = {
    -16038, -15998, -15955, -15906, -15853, -15793, -15727, -15653, -15572, -15481, -15381, -15270, -15147, -15012,
    -14862, -14696, -14514, -14313, -14092, -13849, -13582, -13290, -12970, -12621, -12240, -11825, -11375, -10886,
    -10356, -9784, -9166, -8500, -7783,
};

static struct {
    uint32_t ph, P, split, act, act0;
    uint8_t busy, sync;
    uint8_t mode, src, next, rev, state, odd, xrev;
    uint32_t len, wr, rp, xrp, xlen, xn;
    uint32_t tv, dv, tpos;
    uint32_t gp[2], gs[2];
    uint32_t hph, hinc;
    int32_t hfb, w, tw, hl;
    int32_t lc, hc, la, ha, lz[2], hz[2];
    int16_t lk[3], hk[3];
    uint32_t lt, ht;
    int32_t cw, cc, ch;
    uint32_t cn;
    int32_t td, rw, ew, rw1, ew1;
    int32_t fw, pw;
    uint32_t fwp, fn;
    int32_t px[PH_ST], py[PH_ST], pfb;
} pf = {.src = PF_N, .next = PF_N, .lc = PF_TOP};
static int16_t *pb;                                             /* the buffer, PB_FRAMES (heap) */
static int16_t fl_buf[FL_LEN];                                   /* FLANGER's line, at half the level */

static const uint8_t PF_DEN[PF_REV + 1] = {2, 4, 8, 2};
static uint32_t perf_len(uint32_t e) { return e <= PF_REV ? beat_samples() / PF_DEN[e] : 0u; }
static uint32_t perf_avail(void)                                /* a REPEAT / REVERSE longer than the buffer cannot */
{
    uint32_t e, m = ~0u, b = beat_samples();
    if (!pb)
        m &= ~PF_BUF;
    for (e = PF_R8; e <= PF_REV; e++)
        if (b > PB_MAX * PF_DEN[e])
            m &= ~PF_BIT(e);
    return m;
}
static void perf_press(uint32_t e, int down)                    /* main loop: a white key with FX */
{
    if (e >= PF_N)
        return;
    if (down) {
        perf_ord[e] = ++perf_seq;
        perf_held |= PF_BIT(e);
    } else {
        perf_held &= ~PF_BIT(e);
    }
}
static void perf_start(void) { pf.ph = 0; pf.sync = 1; }

static uint32_t perf_pick(uint32_t a)                           /* the last pressed buffer effect of those on */
{
    uint32_t e, best = PF_N;
    a &= PF_BUF;
    for (e = 0; e < PF_N; e++)
        if (((a >> e) & 1u) && (best == PF_N || perf_ord[e] - perf_ord[best] < 0x80000000u))
            best = e;
    return best;
}
static void perf_buf_start(uint32_t e)
{
    pf.src = (uint8_t)e;
    pf.next = PF_N;
    pf.wr = pf.rp = 0;
    pf.odd = 0;
    pf.xn = 0;
    if (e == PF_TAPE) {
        uint32_t t = beat_samples();
        pf.mode = BM_TAPE;
        if (t > PB_TAPE)
            t = PB_TAPE;
        pf.tv = 65536;
        pf.dv = 65536u / t + 1u;
        pf.tpos = 0;
    } else if (e == PF_OUP || e == PF_ODN) {
        pf.mode = BM_HARM;
        pf.len = 0;
        pf.hph = 0;
        pf.hinc = e == PF_OUP ? 0u - (1u << 21) : 1u << 20;
        pf.hfb = 0;
    } else if (e == PF_FRZ) {
        pf.mode = BM_FRZ;
        pf.gp[0] = 0;
        pf.gp[1] = PB_GRAIN / 2u;
        pf.gs[0] = pf.gs[1] = 0;
    } else {
        pf.mode = BM_LOOP;
        pf.state = 0;
        pf.len = perf_len(e);
        pf.rev = e == PF_REV;
    }
}
static void perf_buf_select(uint32_t e)
{
    if (e == pf.src && pf.next == PF_N)
        return;
    if (e != PF_N && pf.mode == BM_LOOP && pf.state && e <= PF_REV && pf.src != PF_N && perf_len(e) <= 2u * pf.wr) {
        pf.xrp = pf.rp;                                         /* a shorter REPEAT of what is recorded: cross-fade */
        pf.xlen = pf.len;
        pf.xrev = pf.rev;
        pf.xn = FX_RAMP;
        pf.src = (uint8_t)e;
        pf.next = PF_N;
        pf.len = perf_len(e);
        pf.rev = e == PF_REV;
        pf.rp = 0;
        return;
    }
    if (pf.mode == BM_NONE || !pf.w) {
        if (e == PF_N)
            pf.src = pf.next = PF_N;
        else
            perf_buf_start(e);
        return;
    }
    pf.src = PF_N;                                              /* fade out, then the next */
    pf.next = (uint8_t)e;
}

/* each block: what runs, the 1/16, the filters, the throws; 1 = something to do */
static int perf_begin(uint32_t n)
{
    uint32_t held = perf_held & perf_avail(), q, k, ph0, bnd;
    int32_t m;
    if (!held && !pf.busy && !(perf_k[0] | perf_k[1] | perf_k[2])) {
        pf.ph += n;
        pf.sync = 0;
        return 0;
    }
    pf.P = beat_samples() >> 2;
    if (pf.sync) {
        pf.ph = 0;
        pf.sync = 0;
    }
    ph0 = pf.ph % pf.P;
    bnd = ph0 ? (pf.P - ph0 < n ? pf.P - ph0 : n) : 0u;
    pf.ph += n;
    pf.act &= held;
    pf.act |= held & ~PF_Q;
    pf.act0 = pf.act;
    q = held & PF_Q & ~pf.act;
    pf.split = n;
    if (q && (!playing || bnd < n)) {
        pf.split = playing ? bnd : 0u;
        pf.act |= q;
    }
    m = perf_k[0];
    {   /* LPF from open down over a bar while held, FILTER left; HPF up, FILTER right */
        uint32_t bar = 16u * pf.P, t;
        int32_t lt = PF_TOP, ht = 0;
        pf.lt = (pf.act & PF_BIT(PF_LPF)) ? pf.lt + n : 0u;
        pf.ht = (pf.act & PF_BIT(PF_HPF)) ? pf.ht + n : 0u;
        if (pf.lt) {
            t = pf.lt < bar ? pf.lt : bar;
            lt = PF_TOP - (int32_t)((uint32_t)(PF_TOP - PF_LOW) / 64u * (t / (bar / 64u + 1u)));
        }
        if (m < 0 && PF_TOP + m * (PF_TOP - PF_LOW) / 100 < lt)
            lt = PF_TOP + m * (PF_TOP - PF_LOW) / 100;
        if (pf.ht) {
            t = pf.ht < bar ? pf.ht : bar;
            ht = (int32_t)((uint32_t)(PF_TOP - PF_LOW) / 64u * (t / (bar / 64u + 1u)));
        }
        if (m > 0 && m * (PF_TOP - PF_LOW) / 100 > ht)
            ht = m * (PF_TOP - PF_LOW) / 100;
        pf.lc += clamp(lt - pf.lc, -192, 192);
        pf.hc += clamp(ht - pf.hc, -192, 192);
        pf.lc = clamp(pf.lc, 0, PF_TOP);
        pf.hc = clamp(pf.hc, 0, PF_TOP);
        for (k = 0; k < 3u; k++) {
            int32_t i = pf.lc >> 8, f = pf.lc & 255, j = pf.hc >> 8, g = pf.hc & 255;
            pf.lk[k] = (int16_t)(PF_SVF[i][k] + (((PF_SVF[i < 63 ? i + 1 : 63][k] - PF_SVF[i][k]) * f) >> 8));
            pf.hk[k] = (int16_t)(PF_SVF[j][k] + (((PF_SVF[j < 63 ? j + 1 : 63][k] - PF_SVF[j][k]) * g) >> 8));
        }
    }
    {   /* REV / ECHO THROW: their shares glide to full while held */
        int32_t s = THR_SLOPE * (int32_t)n;
        pf.rw = pf.rw1;
        pf.ew = pf.ew1;
        pf.rw1 += clamp((pf.act & PF_BIT(PF_RTHR) ? 32768 : 0) - pf.rw1, -s, s);
        pf.ew1 += clamp((pf.act & PF_BIT(PF_ETHR) ? 32768 : 0) - pf.ew1, -s, s);
    }
    pf.busy = 1;
    return 1;
}

static inline void pb_put(uint32_t f, int32_t x) { pb[f & (PB_FRAMES - 1u)] = (int16_t)fx_clip(x, 32767); }
static inline int32_t pb_at(uint32_t s, uint32_t n)             /* sample s of the n frames recorded */
{
    uint32_t f = s >> 1 < n ? s >> 1 : n - 1u;
    const int16_t *p = pb + (f & (PB_FRAMES - 1u)), *q;
    if (s & 1u)
        q = f + 1u < n ? pb + ((f + 1u) & (PB_FRAMES - 1u)) : p;
    else
        q = f ? pb + ((f - 1u) & (PB_FRAMES - 1u)) : p;
    return (3 * p[0] + q[0]) >> 1;
}
static inline int32_t pb_loop(uint32_t rp, uint32_t len, int rev, uint32_t n)
{
    uint32_t e = len - 1u - rp;
    int32_t x = pb_at(rev ? e : rp, n);
    if (rp < e)
        e = rp;
    if (e < (uint32_t)FX_RAMP)
        x = (x * (int32_t)e) >> FX_RAMP_LOG2;
    return x;
}
static inline uint32_t pb_rec(uint32_t f, int32_t x)            /* pairs into frames (the mean, >> 1: headroom) */
{
    if (!pf.odd) {
        pf.hl = x;
        pf.odd = 1;
        return f;
    }
    pf.odd = 0;
    pb_put(f, (pf.hl + x) >> 2);
    return f + 1u;
}
static inline int32_t perf_grain(uint32_t g)
{
    uint32_t p = pf.gp[g], tri = p < PB_GRAIN / 2u ? p : PB_GRAIN - p;
    int32_t a;
    if (!p)
        pf.gs[g] = ((fx_rng() >> 16) * (pf.wr - PB_GRAIN / 2u + 1u)) >> 16;
    a = pb_at(2u * pf.gs[g] + p, pf.wr);
    pf.gp[g] = p + 1u < PB_GRAIN ? p + 1u : 0u;
    return a * (int32_t)tri;
}
static inline int32_t hb_tap(uint32_t ph)
{
    uint32_t d = (HB_BASE << 16) + (ph >> 5), di = d >> 16;
    int32_t f = (int32_t)((d >> 1) & 0x7FFFu), a, b;
    if (di + 1u > pf.len)
        return 0;
    a = pb[(pf.wr - di) & HB_MASK];
    b = pb[(pf.wr - di - 1u) & HB_MASK];
    return a + (((b - a) * f) >> 15);
}
static int32_t perf_harm(int32_t x)
{
    int32_t wa = (32768 - fx_sin(pf.hph + 0x40000000u)) >> 1, a = hb_tap(pf.hph), b = hb_tap(pf.hph + 0x80000000u), s, xin;
    s = (a * (wa >> 1) + b * ((32768 - wa) >> 1)) >> 14;
    x >>= 1;
    xin = x;
    if (pf.hfb)
        xin += softclip(gq15(s, pf.hfb));
    if (pf.len < (uint32_t)FX_RAMP)
        xin = (xin * (int32_t)pf.len) >> FX_RAMP_LOG2;
    pb[pf.wr & HB_MASK] = (int16_t)fx_clip(xin, 32767);
    pf.wr++;
    if (pf.len <= HB_MASK)
        pf.len++;
    pf.hph += pf.hinc;
    return x + (x >> 3) + gq15(s, 45875 >> 1) * 2;               /* 0.56 live + 0.7 shifted (x2: stored at half) */
}
static void perf_buf_done(void)
{
    if (pf.next != PF_N)
        perf_buf_start(pf.next);
    else
        pf.mode = BM_NONE;
}
static inline int32_t perf_buf(int32_t x)
{
    int32_t y = 0, on = 0;
    if (pf.mode == BM_LOOP) {
        if (!pf.state) {
            pf.wr = pb_rec(pf.wr, x);
            if (++pf.rp >= pf.len) {
                pf.state = 1;
                pf.rp = 0;
            }
        } else {
            y = pb_loop(pf.rp, pf.len, pf.rev, pf.wr);
            if (pf.xn) {
                y += (pb_loop(pf.xrp, pf.xlen, pf.xrev, pf.wr) * (int32_t)pf.xn) >> FX_RAMP_LOG2;
                pf.xn--;
                if (++pf.xrp >= pf.xlen)
                    pf.xrp = 0;
            }
            if (++pf.rp >= pf.len)
                pf.rp = 0;
            on = 1;
        }
    } else if (pf.mode == BM_TAPE) {
        pf.wr = pb_rec(pf.wr, x);
        if (pf.wr >= 2u) {
            uint32_t f = pf.tpos >> 16;
            int32_t fr = (int32_t)((pf.tpos >> 1) & 0x7FFFu), a = pb[f & (PB_FRAMES - 1u)],
                    b = pb[(f + 1u) & (PB_FRAMES - 1u)], env;
            y = (a + (((b - a) * fr) >> 15)) << 1;
            env = pf.tv >= 8192u ? 32768 : (int32_t)(pf.tv << 2);
            y = gq15(y, env);
            pf.tpos += pf.tv >> 1;
            pf.tv = pf.tv > pf.dv ? pf.tv - pf.dv : 0u;
            on = 1;
        }
    } else if (pf.mode == BM_FRZ) {
        if (pf.wr < PB_FREC)
            pf.wr = pb_rec(pf.wr, x);
        if (pf.wr >= PB_GRAIN / 2u) {
            y = (perf_grain(0) + perf_grain(1)) >> 10;
            on = 1;
        }
    } else if (pf.mode == BM_HARM) {
        y = perf_harm(x);
        on = 2;
    }
    pf.tw = on && pf.src != PF_N ? on == 2 ? 32768 : 32768 - perf_k[3] * 327 : 0;
    pf.w += clamp(pf.tw - pf.w, -FX_SLOPE, FX_SLOPE);
    if (pf.w)
        return fx_mix(x, y, pf.w);
    if (pf.src == PF_N)
        perf_buf_done();
    return x;
}
static inline int32_t pf_svf(int32_t x, int32_t *z, const int16_t *c, int hp)   /* x: Q15 >> 2 */
{
    int32_t v3 = x - z[1], v1 = (c[0] * z[0] + c[1] * v3) >> 14, v2 = z[1] + ((c[1] * z[0] + c[2] * v3) >> 14);
    z[0] = 2 * v1 - z[0];
    z[1] = 2 * v2 - z[1];
    return hp ? x - v1 - v2 : v2;
}
static uint32_t perf_lfo(uint32_t s, uint32_t n, uint32_t *inc)  /* a cycle every s sixteenths, in time */
{
    uint32_t per = s * pf.P;
    *inc = 0xFFFFFFFFu / per;
    return ((pf.ph - n) % per) * *inc;
}
static inline uint32_t pf_tri(uint32_t q)
{
    uint32_t t = q >> 16;
    return t < 32768u ? t << 1 : (65535u - t) << 1;
}
static int32_t perf_mod_depth(void) { return (PF_HARM >> perf_pick(pf.act)) & 1u ? 32768 : 32768 - perf_k[3] * 327; }
static void perf_flanger(int32_t *b, uint32_t n)
{
    uint32_t i, inc, q = perf_lfo(16u, n, &inc);
    int32_t tw = pf.act & PF_BIT(PF_FLG) ? perf_mod_depth() : 0;
    if (!pf.fw && !(pf.act & PF_BIT(PF_FLG))) {
        pf.fn = 0;
        return;
    }
    if (!pf.fn)
        memset(fl_buf, 0, sizeof fl_buf);
    for (i = 0; i < n; i++, q += inc) {
        uint32_t t = pf_tri(q), d = (FL_MIN << 16) + (FL_MAX - FL_MIN) * ((t >> 8) * (t >> 8));
        int32_t r0 = (int32_t)pf.fwp - (int32_t)(d >> 16), r1, a, v, fr = (int32_t)((d >> 1) & 0x7FFFu), x = b[i];
        if (r0 < 0)
            r0 += (int32_t)FL_LEN;
        r1 = r0 ? r0 - 1 : (int32_t)FL_LEN - 1;
        a = fl_buf[r0];
        v = a + (((fl_buf[r1] - a) * fr) >> 15);
        fl_buf[pf.fwp] = (int16_t)fx_clip((x >> 1) + softclip(gq15(v, FL_FB)), 32767);
        pf.fw += clamp((pf.fn > FL_MAX + 1u ? tw : 0) - pf.fw, -FX_SLOPE, FX_SLOPE);
        b[i] = fx_mix(x, gq15((x >> 1) + v, 27853) * 2, pf.fw);   /* (x + delayed) / 2 * 0.85 */
        if (++pf.fwp >= FL_LEN)
            pf.fwp = 0;
        if (pf.fn <= FL_MAX + 1u)
            pf.fn++;
    }
}
static int32_t ph_coef(uint32_t q)
{
    uint32_t t = pf_tri(q), i = t >> 11;
    return PH_A[i] + (((PH_A[i + 1u] - PH_A[i]) * (int32_t)(t & 2047u)) >> 11);
}
static void perf_phaser(int32_t *b, uint32_t n)
{
    uint32_t i, s, inc, q = perf_lfo(8u, n, &inc) + (n >> 1) * inc;
    int32_t tw = pf.act & PF_BIT(PF_PHS) ? perf_mod_depth() : 0, a = ph_coef(q);
    if (!pf.pw) {
        memset(pf.px, 0, sizeof pf.px);
        memset(pf.py, 0, sizeof pf.py);
        pf.pfb = 0;
    }
    for (i = 0; i < n; i++) {
        int32_t x = b[i], xs = clamp((x + 2) >> 2, -16383, 16383), u = xs + ((pf.pfb * PH_FB + 16384) >> 15), y = u;
        pf.pw += clamp(tw - pf.pw, -FX_SLOPE, FX_SLOPE);
        for (s = 0; s < PH_ST; s++) {
            y = clamp(pf.px[s] + ((a * (u - pf.py[s]) + 8192) >> 14), -65535, 65535);
            pf.px[s] = u;
            pf.py[s] = y;
            u = y;
        }
        pf.pfb = clamp(y, -32767, 32767);
        u = xs + y;
        b[i] = fx_mix(x, u + gq15(u, 26214) * 2, pf.pw);        /* (x + y) * 1.8 */
    }
}

/* after the buses: the buffer effect, LPF, HPF, CRUSH, FLANGER, PHASER on b (mono) */
static void perf_block(int32_t *b, uint32_t n)
{
    uint32_t i, a = pf.act0, sh, hold;
    int32_t c = perf_k[1], lt, ht, ct;
    if (c)
        pf.cc = c;
    ct = c ? 32768 : 0;
    sh = 4u + (uint32_t)pf.cc * 7u / 100u;
    hold = sh - 3u;
    if (pf.split)
        perf_buf_select(perf_pick(a));
    pf.hfb += clamp(perf_k[3] * HB_FB - pf.hfb, -512, 512);
    for (i = 0; i < n; i++) {
        int32_t x = b[i];
        if (i == pf.split) {
            a = pf.act;
            perf_buf_select(perf_pick(a));
        }
        if (pf.mode != BM_NONE)
            x = perf_buf(x);
        lt = (a & PF_BIT(PF_LPF)) || perf_k[0] < 0 || pf.lc < PF_TOP ? 32768 : 0;
        pf.la += clamp(lt - pf.la, -FX_SLOPE, FX_SLOPE);
        if (pf.la)
            x = fx_mix(x, pf_svf(clamp(x >> 2, -32767, 32767), pf.lz, pf.lk, 0) << 2, pf.la);
        else
            pf.lz[0] = pf.lz[1] = 0;
        ht = (a & PF_BIT(PF_HPF)) || perf_k[0] > 0 || pf.hc > 0 ? 32768 : 0;
        pf.ha += clamp(ht - pf.ha, -FX_SLOPE, FX_SLOPE);
        if (pf.ha)
            x = fx_mix(x, pf_svf(clamp(x >> 2, -32767, 32767), pf.hz, pf.hk, 1) << 2, pf.ha);
        else
            pf.hz[0] = pf.hz[1] = 0;
        pf.cw += clamp(ct - pf.cw, -FX_SLOPE, FX_SLOPE);
        if (pf.cw) {
            if (++pf.cn >= hold) {
                pf.cn = 0;
                pf.ch = ((x >> sh) << sh) + (1 << (sh - 1u));
            }
            x = fx_mix(x, pf.ch, pf.cw);
        }
        b[i] = x;
    }
    if ((pf.act & PF_BIT(PF_FLG)) || pf.fw || pf.fn)
        perf_flanger(b, n);
    if ((pf.act & PF_BIT(PF_PHS)) || pf.pw)
        perf_phaser(b, n);
    pf.busy = pf.act || pf.mode != BM_NONE || pf.w || pf.la || pf.ha || pf.cw || pf.td || pf.fw || pf.pw ||
              pf.rw1 || pf.ew1 || pf.fn || perf_k[0] || perf_k[1] || perf_k[2];
}

/* ---- the whole: the mix in b (n samples) through the sends, the buses and PUNCH-IN */
static uint8_t fx_ok;                                           /* the buffers were had */
static int32_t fx_ds, fx_rs;                                    /* the sends now, Q15 (they glide) */
static int fx_init(void)
{
    uint32_t i, k;
    int16_t *p;
    for (i = 0; i <= 256u; i++)
        fx_sine[i] = (int16_t)(32767.0f * fm_sinf(6.2831853f * (float)(i & 255u) / 256.0f));
    dl.buf = malloc(DL_N * 2u);
    p = malloc(RV_TOTAL * 2u);
    pb = malloc(PB_FRAMES * 2u);
    if (!dl.buf || !p || !pb) {
        free(dl.buf);
        free(p);
        free(pb);
        dl.buf = 0;
        pb = 0;
        return -1;
    }
    memset(dl.buf, 0, DL_N * 2u);
    memset(p, 0, RV_TOTAL * 2u);
    memset(pb, 0, PB_FRAMES * 2u);
    for (k = 0; k < 4u; k++) {
        rv.c[k] = p;
        p += RV_COMB[k];
    }
    for (k = 0; k < 2u; k++) {
        rv.a[k] = p;
        p += RV_AP[k];
    }
    fx_ok = 1;
    return 0;
}
static uint32_t fx_bytes(void) { return DL_N * 2u + RV_TOTAL * 2u + PB_FRAMES * 2u; }

static void fx_block(int32_t *b, uint32_t n)
{
    uint32_t i, len;
    int32_t dt = dl_send * 258, rt = rv_send * 258, thr;
    int pb_on;
    if (!fx_ok)
        return;
    pb_on = perf_begin(n);
    len = dl_len();
    dl.fb = pf.ew1 > 16384 ? 22938 : 14746;                    /* 0.45, ECHO THROW 0.7 */
    for (i = 0; i < n; i++) {
        int32_t x = b[i], sd, sr, t = (int32_t)i;
        fx_ds += clamp(dt - fx_ds, -FX_SLOPE / 8, FX_SLOPE / 8);
        fx_rs += clamp(rt - fx_rs, -FX_SLOPE / 8, FX_SLOPE / 8);
        pf.td += clamp(perf_k[2] * 327 - pf.td, -FX_SLOPE, FX_SLOPE);
        thr = pf.td;
        sd = gq15(x, fx_ds) + gq15(x, thr);
        sr = gq15(x, fx_rs) + gq15(x, thr);
        if (pf.ew | pf.ew1)                                      /* ECHO THROW: the send towards full */
            sd += gq15(x - gq15(x, fx_ds), pf.ew + ((pf.ew1 - pf.ew) * t) / (int32_t)n);
        if (pf.rw | pf.rw1)                                      /* REV THROW: the same, into the reverb */
            sr += gq15(x - gq15(x, fx_rs), pf.rw + ((pf.rw1 - pf.rw) * t) / (int32_t)n);
        b[i] = x + dl_tick(sd, len) + rv_tick(sr);
    }
    if (pb_on)
        perf_block(b, n);
}

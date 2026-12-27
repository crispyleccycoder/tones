// Tone synth for old 3DS: 432 Hz piano or solfeggio pads
#include <3ds.h>
#include <math.h>
#include <string.h>

#define RATE 32000
#define FRAMES 512
#define NBUF 3
#define KEYS 13
#define TAU 6.2831853f

static const float solf[9] = {174,285,396,417,528,639,741,852,963};
static const int whites[8] = {0,2,4,5,7,9,11,12};
static const int blackSemi[5] = {1,3,6,8,10}, blackX[5] = {27,67,147,187,227};

static volatile int on[KEYS], mode, octv = 0;   // mode 0: 432, 1: solfeggio
static volatile float bright, beat, level;
static float phA[KEYS], phB[KEYS], env[KEYS], freq[KEYS], tab[1025];
static ndspWaveBuf wb[NBUF];

static float osc(float p) {
    float x = p * 1024.0f;
    int i = (int)x;
    return tab[i] + (tab[i + 1] - tab[i]) * (x - i);
}
static float wrap(float p) { return p - (int)p; }

static float tone(float p, float b) {
    return (osc(p) + b * (0.5f * osc(wrap(p * 2)) + 0.3f * osc(wrap(p * 3)))) / (1 + 0.5f * b);
}

static void fill(s16 *out) {
    static float sb, sd;
    sb += (bright - sb) * 0.2f;
    sd += (beat - sd) * 0.2f;
    for (int k = 0; k < KEYS; k++) {
        if (!on[k]) continue;                       // released notes keep pitch
        float f = mode ? solf[k < 9 ? k : 8]
                       : 256.87f * powf(2.0f, k / 12.0f);
        freq[k] = f * powf(2.0f, octv);
    }
    float peak = 0;
    for (int i = 0; i < FRAMES; i++) {
        float mix = 0;
        for (int k = 0; k < KEYS; k++) {
            float target = on[k] ? 1.0f : 0.0f;
            if (!on[k] && env[k] < 0.0005f) { env[k] = 0; continue; }
            env[k] += (target - env[k]) * (on[k] ? 0.002f : 0.0001f);
            phA[k] = wrap(phA[k] + freq[k] / RATE);
            phB[k] = wrap(phB[k] + (freq[k] + sd) / RATE);
            mix += env[k] * 0.5f * (tone(phA[k], sb) + tone(phB[k], sb));
        }
        mix *= 0.4f;
        mix = mix / (1.0f + fabsf(mix) * 0.3f);     // soft limit
        if (mix > 1) mix = 1;
        if (mix < -1) mix = -1;
        if (fabsf(mix) > peak) peak = fabsf(mix);
        out[i] = (s16)(mix * 30000);
    }
    level = peak;
}

static void audioCb(void *unused) {
    for (int i = 0; i < NBUF; i++) {
        if (wb[i].status != NDSP_WBUF_DONE) continue;
        fill(wb[i].data_pcm16);
        DSP_FlushDataCache(wb[i].data_pcm16, FRAMES * 2);
        ndspChnWaveBufAdd(0, &wb[i]);
    }
}

static void rect(u8 *fb, int x0, int y0, int w, int h, u8 r, u8 g, u8 b) {
    for (int x = x0; x < x0 + w; x++)
        for (int y = y0; y < y0 + h; y++) {
            u8 *p = fb + (x * 240 + 239 - y) * 3;
            p[0] = b; p[1] = g; p[2] = r;
        }
}

static void drawKeys(void) {
    u8 *fb = gfxGetFramebuffer(GFX_BOTTOM, GFX_LEFT, NULL, NULL);
    memset(fb, 0, 320 * 240 * 3);
    if (mode) {
        for (int k = 0; k < 9; k++) {
            int lit = on[k];
            rect(fb, k * 320 / 9 + 1, 10, 33, 220,
                 lit ? 255 : 60 + k * 18, lit ? 255 : 90, lit ? 255 : 200 - k * 14);
        }
    } else {
        for (int i = 0; i < 8; i++) {
            u8 c = on[whites[i]] ? 120 : 235;
            rect(fb, i * 40 + 1, 0, 38, 240, c, 235, 235);
        }
        for (int i = 0; i < 5; i++) {
            u8 c = on[blackSemi[i]] ? 200 : 20;
            rect(fb, blackX[i], 0, 26, 140, 20, c, c);
        }
    }
    gfxFlushBuffers();
}

static int keyAt(int x, int y) {
    if (mode) return x * 9 / 320;
    if (y < 140)
        for (int i = 0; i < 5; i++)
            if (x >= blackX[i] && x < blackX[i] + 26) return blackSemi[i];
    return whites[x / 40];
}

// wobbly liquid: metaballs on a 100x60 grid of 4px cells
static void drawBlob(float t, float amp) {
    u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    float bx[4], by[4], r2 = 300 + amp * 900;
    for (int i = 0; i < 4; i++) {
        bx[i] = 200 + sinf(t * (0.7f + i * 0.23f) + i * 2) * (30 + amp * 70);
        by[i] = 120 + cosf(t * (0.9f + i * 0.17f) + i) * (25 + amp * 45);
    }
    for (int x = 0; x < 400; x += 4)
        for (int y = 0; y < 240; y += 4) {
            float v = 0;
            for (int i = 0; i < 4; i++) {
                float dx = x - bx[i], dy = y - by[i];
                v += r2 / (dx * dx + dy * dy + 1);
            }
            int c = v > 1.6f ? 255 : (int)(v * v * 90);
            rect(fb, x, y, 4, 4, c / 4, v > 1 ? c * 3 / 4 : c / 5, c);
        }
}

int main(void) {
    gfxInitDefault();
    gfxSetDoubleBuffering(GFX_BOTTOM, false);
    for (int i = 0; i <= 1024; i++) tab[i] = sinf(TAU * i / 1024);

    int audio = R_SUCCEEDED(ndspInit());   // fails without dumped DSP firmware
    s16 *mem = NULL;
    if (audio) {
        ndspChnReset(0);
        ndspChnSetInterp(0, NDSP_INTERP_LINEAR);
        ndspChnSetRate(0, RATE);
        ndspChnSetFormat(0, NDSP_FORMAT_MONO_PCM16);
        mem = linearAlloc(FRAMES * NBUF * 2);
        memset(mem, 0, FRAMES * NBUF * 2);
        DSP_FlushDataCache(mem, FRAMES * NBUF * 2);
        for (int i = 0; i < NBUF; i++) {
            wb[i].data_pcm16 = mem + i * FRAMES;
            wb[i].nsamples = FRAMES;
            ndspChnWaveBufAdd(0, &wb[i]);
        }
        ndspSetCallback(audioCb, NULL);
    }

    const u32 btn[8] = { KEY_DLEFT, KEY_DUP, KEY_DRIGHT, KEY_DDOWN,
                         KEY_Y, KEY_X, KEY_A, KEY_B };
    int latch[KEYS] = {0}, hold = 0, lastTouch = -1, frame = 0, shown = -1;
    float t = 0, amp = 0;
    bright = 0;

    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown(), held = hidKeysHeld();
        if ((held & KEY_START) && (held & KEY_SELECT)) break;
        if (down & KEY_SELECT) { mode = !mode; memset(latch, 0, sizeof latch); }
        if (down & KEY_START) { hold = !hold; memset(latch, 0, sizeof latch); }
        if ((down & KEY_L) && octv > -3) octv--;
        if ((down & KEY_R) && octv < 1) octv++;

        circlePosition c;
        hidCircleRead(&c);
        if (c.dy > 25 && bright < 1) bright += 0.015f;   // value stays put
        if (c.dy < -25 && bright > 0) bright -= 0.015f;
        if (c.dx > 25 && beat < 8) beat += 0.05f;
        if (c.dx < -25 && beat > 0) beat -= 0.05f;

        int touch = -1;
        if (held & KEY_TOUCH) {
            touchPosition tp;
            hidTouchRead(&tp);
            touch = keyAt(tp.px, tp.py);
        }
        int now[KEYS] = {0};
        for (int i = 0; i < 8; i++) {
            int k = mode ? i : whites[i];
            if (hold && (down & btn[i])) latch[k] ^= 1;
            else if (!hold && (held & btn[i])) now[k] = 1;
        }
        if (touch >= 0) {
            if (!hold) now[touch] = 1;
            else if (touch != lastTouch) latch[touch] ^= 1;
        }
        lastTouch = touch;

        int state = mode;
        for (int k = 0; k < KEYS; k++) {
            on[k] = now[k] || latch[k];
            state |= on[k] << (k + 1);
        }
        if (state != shown) { drawKeys(); shown = state; }

        // visuals run at 20 fps so they stay light
        if (++frame % 3 == 0) {
            amp += (level - amp) * 0.3f;
            t += 0.08f + amp * 0.1f;
            drawBlob(t, amp);
            gfxFlushBuffers();
            gfxScreenSwapBuffers(GFX_TOP, false);
        }
        gspWaitForVBlank();
    }

    if (audio) {
        ndspSetCallback(NULL, NULL);
        ndspExit();
        linearFree(mem);
    }
    gfxExit();
    return 0;
}

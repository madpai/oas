/* OpenArena Sandbox — sound module
 *
 * On first launch, sounds are synthesized procedurally and cached as WAV files
 * in assets/sounds/. Users/modders can replace them by dropping new WAV files
 * at those paths (the filenames are checked on init — if a file exists we load
 * it, otherwise we generate it fresh).
 *
 * This keeps the base game self-contained (no bundled content dependencies)
 * while giving modders a clean extension point (just replace the .wav files).
 */

#include "sound.h"
#include "log.h"
#include "settings.h"

static Sound  g_sounds[SND_COUNT];
static bool   g_loaded[SND_COUNT];
static float  g_master_volume = 0.8f;

static Music  g_music;
static bool   g_music_loaded  = false;
static bool   g_music_playing = false;
static const char* MUSIC_PATH = "assets/sounds/ambient.wav";

/* File paths — these are what modders override. */
static const char* SND_PATHS[SND_COUNT] = {
    [SND_NONE]           = NULL,
    [SND_PISTOL]         = "assets/sounds/pistol.wav",
    [SND_SHOTGUN]        = "assets/sounds/shotgun.wav",
    [SND_ROCKET_FIRE]    = "assets/sounds/rocket_fire.wav",
    [SND_ROCKET_EXPLODE] = "assets/sounds/rocket_explode.wav",
    [SND_RAIL_FIRE]      = "assets/sounds/rail.wav",
    [SND_HIT]            = "assets/sounds/hit.wav",
    [SND_PAIN]           = "assets/sounds/pain.wav",
    [SND_DEATH]          = "assets/sounds/death.wav",
    [SND_JUMP]           = "assets/sounds/jump.wav",
    [SND_LAND]           = "assets/sounds/land.wav",
    [SND_PICKUP]         = "assets/sounds/pickup.wav",
    [SND_UI_CLICK]       = "assets/sounds/ui_click.wav",
    [SND_UI_HOVER]       = "assets/sounds/ui_hover.wav",
    [SND_DOUBLE_JUMP]    = "assets/sounds/double_jump.wav",
    [SND_FOOTSTEP]       = "assets/sounds/footstep.wav",
    [SND_WEAPON_SWITCH]  = "assets/sounds/weapon_switch.wav",
    [SND_MACHINEGUN]     = "assets/sounds/machinegun.wav",
    [SND_QUAD_PICKUP]    = "assets/sounds/quad_pickup.wav",
    [SND_MEGA_PICKUP]    = "assets/sounds/mega_pickup.wav",
    [SND_ANNOUNCER]      = "assets/sounds/announcer.wav",
    [SND_ANNOUNCER_BIG]  = "assets/sounds/announcer_big.wav",
};

/* ============================================================
 * Procedural sound synthesis
 * ============================================================ */

#define SR 44100   /* 44.1 kHz — matches most audio devices' native rate */

static float rnd01(void) { return (float)GetRandomValue(0, 10000) / 10000.0f; }

/* ADSR-like envelope applied to a raw waveform */
typedef struct { float attack, decay, sustain_level, release; } Envelope;

static float env_at(Envelope e, float t, float total_dur) {
    float rel_start = total_dur - e.release;
    if (t < e.attack) return t / e.attack;
    if (t < e.attack + e.decay) {
        float k = (t - e.attack) / e.decay;
        return 1.0f - k * (1.0f - e.sustain_level);
    }
    if (t < rel_start) return e.sustain_level;
    if (t < total_dur) return e.sustain_level * (1.0f - (t - rel_start) / e.release);
    return 0.0f;
}

/* Build a Wave from a sample buffer. Caller owns the samples memory —
 * we copy it into the Wave struct. */
static Wave wave_from_samples(const float* samples, int n) {
    Wave w = {0};
    w.sampleRate = SR;
    w.sampleSize = 16;
    w.channels = 1;
    w.frameCount = (unsigned)n;
    short* data = (short*)RL_MALLOC(n * sizeof(short));
    for (int i = 0; i < n; i++) {
        float s = samples[i];
        if (s >  1.0f) s =  1.0f;
        if (s < -1.0f) s = -1.0f;
        data[i] = (short)(s * 30000.0f);
    }
    w.data = data;
    return w;
}

/* ----- Pistol: sharp transient, body thump, quick tail.
 * Real gunshots are a rapid sequence: (1) mechanical "click" from the
 * hammer/slide (5ms, high-freq noise burst), (2) a "pop" body from the
 * pressure release (filtered noise peaking around 200-400Hz), (3) a short
 * metallic tail (damped oscillation). We layer those three events. */
static Wave synth_pistol(void) {
    int n = (int)(SR * 0.15f);
    float* buf = RL_CALLOC(n, sizeof(float));

    /* Layer 1: sharp click (0-8ms) — white noise at high amplitude */
    int click_n = (int)(SR * 0.008f);
    for (int i = 0; i < click_n; i++) {
        float t = (float)i / SR;
        float env = 1.0f - (t / 0.008f);   /* linear decay */
        float noise = (rnd01() - 0.5f) * 2.0f;
        buf[i] += noise * env * 0.7f;
    }

    /* Layer 2: body thump (2-60ms) — filtered noise with a resonant peak.
     * Use a simple one-pole bandpass approximation: lowpass the noise then
     * subtract a more heavily lowpassed version = bandpass around ~300Hz. */
    float lp1 = 0, lp2 = 0;
    int body_start = (int)(SR * 0.002f);
    int body_n = (int)(SR * 0.06f);
    for (int i = 0; i < body_n; i++) {
        float t = (float)i / SR;
        float env;
        if (t < 0.004f) env = t / 0.004f;
        else            env = expf(-(t - 0.004f) * 40.0f);
        float noise = (rnd01() - 0.5f) * 2.0f;
        lp1 = lp1 * 0.82f + noise * 0.18f;
        lp2 = lp2 * 0.92f + noise * 0.08f;
        float bp = lp1 - lp2;
        if (body_start + i < n) buf[body_start + i] += bp * env * 1.4f;
    }

    /* Layer 3: metallic ring (20-150ms) — a damped sine at ~1200Hz with
     * some slight detuning for metallic character. */
    int ring_start = (int)(SR * 0.020f);
    int ring_n = n - ring_start;
    float phase_ring = 0;
    for (int i = 0; i < ring_n; i++) {
        float t = (float)i / SR;
        float env = expf(-t * 18.0f);
        float wobble = 1.0f + 0.02f * sinf(t * 110.0f);   /* slight detune */
        phase_ring += (1200.0f * wobble) / SR;
        float sine = sinf(phase_ring * 6.2831853f);
        /* Also a quieter 2000Hz overtone for bite */
        float overtone = sinf(phase_ring * 6.2831853f * 1.67f);
        if (ring_start + i < n) buf[ring_start + i] += (sine * 0.25f + overtone * 0.08f) * env;
    }

    /* Soft clip to tame peaks, leave headroom */
    for (int i = 0; i < n; i++) {
        float s = buf[i];
        if (s >  0.9f) s = 0.9f + tanhf((s - 0.9f) * 2.0f) * 0.1f;
        if (s < -0.9f) s = -0.9f + tanhf((s + 0.9f) * 2.0f) * 0.1f;
        buf[i] = s * 0.85f;
    }

    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Shotgun: huge crack, low rumble, mechanical clack.
 * Real shotguns have an initial explosive crack (massive broadband noise
 * transient), followed by a low-frequency "whump" from the pressure wave
 * hitting the air, tailing into room reverb. We also add a tiny pump-action
 * clack at the end for character. */
static Wave synth_shotgun(void) {
    int n = (int)(SR * 0.55f);
    float* buf = RL_CALLOC(n, sizeof(float));

    /* Layer 1: explosive crack (0-30ms) — full-spectrum noise */
    int crack_n = (int)(SR * 0.030f);
    for (int i = 0; i < crack_n; i++) {
        float t = (float)i / SR;
        float env;
        if (t < 0.003f) env = t / 0.003f;
        else            env = expf(-(t - 0.003f) * 60.0f);
        float noise = (rnd01() - 0.5f) * 2.0f;
        buf[i] += noise * env * 1.3f;
    }

    /* Layer 2: low rumble body (5-200ms) — heavily lowpassed noise plus
     * a 60Hz fundamental. This is what gives shotguns their chest-thump. */
    float lp = 0;
    int rumble_start = (int)(SR * 0.005f);
    int rumble_n = (int)(SR * 0.20f);
    float phase_sub = 0;
    for (int i = 0; i < rumble_n; i++) {
        float t = (float)i / SR;
        float env;
        if (t < 0.015f) env = t / 0.015f;
        else            env = expf(-(t - 0.015f) * 12.0f);
        float noise = (rnd01() - 0.5f) * 2.0f;
        lp = lp * 0.96f + noise * 0.04f;  /* aggressive lowpass */
        float sub_f = 65.0f - 20.0f * (t / 0.20f);   /* pitch drops */
        phase_sub += sub_f / SR;
        float sub = sinf(phase_sub * 6.2831853f) * 0.6f;
        if (rumble_start + i < n) buf[rumble_start + i] += (lp * 3.0f + sub) * env;
    }

    /* Layer 3: mid-freq body "crunch" (5-100ms) — bandpass around 400Hz
     * adds the sense of "something big just happened" */
    float bp_lp1 = 0, bp_lp2 = 0;
    int body_start = (int)(SR * 0.005f);
    int body_n = (int)(SR * 0.10f);
    for (int i = 0; i < body_n; i++) {
        float t = (float)i / SR;
        float env = expf(-t * 20.0f);
        float noise = (rnd01() - 0.5f) * 2.0f;
        bp_lp1 = bp_lp1 * 0.75f + noise * 0.25f;
        bp_lp2 = bp_lp2 * 0.90f + noise * 0.10f;
        float bp = bp_lp1 - bp_lp2;
        if (body_start + i < n) buf[body_start + i] += bp * env * 0.9f;
    }

    /* Layer 4: mechanical clack at the very end (350-420ms) — suggests
     * pump action or shell ejection. Tiny, but adds character. */
    int clack_start = (int)(SR * 0.350f);
    int clack_n = (int)(SR * 0.040f);
    for (int i = 0; i < clack_n && clack_start + i < n; i++) {
        float t = (float)i / SR;
        float env;
        if (t < 0.002f) env = t / 0.002f;
        else            env = expf(-(t - 0.002f) * 80.0f);
        float noise = (rnd01() - 0.5f) * 2.0f;
        /* Slight bandpass around 1500Hz for metallic "click" quality */
        static float clk_lp = 0;
        clk_lp = clk_lp * 0.5f + noise * 0.5f;
        buf[clack_start + i] += (noise * 0.4f + clk_lp * 0.3f) * env * 0.5f;
    }

    /* Soft clip */
    for (int i = 0; i < n; i++) {
        float s = buf[i];
        if (s >  0.95f) s = 0.95f + tanhf((s - 0.95f)) * 0.05f;
        if (s < -0.95f) s = -0.95f + tanhf((s + 0.95f)) * 0.05f;
        buf[i] = s * 0.80f;
    }

    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Rocket fire: whoosh (filtered noise with pitch rise) ----- */
static Wave synth_rocket_fire(void) {
    int n = (int)(SR * 0.25f);
    float* buf = RL_CALLOC(n, sizeof(float));
    float lp = 0; /* low-pass filter state */
    Envelope env = { 0.01f, 0.05f, 0.7f, 0.15f };
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float noise = (rnd01() - 0.5f) * 2.0f;
        /* One-pole LP — opens over time (brighter whoosh as rocket launches) */
        float alpha = 0.1f + 0.3f * (t / 0.25f);
        lp = lp * (1.0f - alpha) + noise * alpha;
        buf[i] = lp * 0.8f * env_at(env, t, 0.25f);
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Rocket explosion: BIG noise boom with long decay ----- */
static Wave synth_rocket_explode(void) {
    int n = (int)(SR * 0.8f);
    float* buf = RL_CALLOC(n, sizeof(float));
    float lp = 0;
    Envelope env = { 0.005f, 0.15f, 0.6f, 0.65f };
    float phase_sub = 0;   /* sub-bass kick */
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float sub_f = 60.0f - 30.0f * (t / 0.8f);
        phase_sub += sub_f / SR;
        float sub = sinf(phase_sub * 6.2831853f) * 0.6f;
        float noise = (rnd01() - 0.5f) * 2.0f;
        float alpha = 0.25f;
        lp = lp * (1.0f - alpha) + noise * alpha;
        buf[i] = (lp * 0.7f + sub) * env_at(env, t, 0.8f);
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Rail gun: high-pitched electrical zap ----- */
static Wave synth_rail(void) {
    int n = (int)(SR * 0.5f);
    float* buf = RL_CALLOC(n, sizeof(float));
    float phase = 0;
    Envelope env = { 0.005f, 0.04f, 0.5f, 0.4f };
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        /* Sweeping pitch for that "zing" */
        float pitch = 1800.0f - 1100.0f * (t / 0.5f);
        phase += pitch / SR;
        float saw = (phase - (int)phase) * 2.0f - 1.0f;
        float noise = (rnd01() - 0.5f) * 0.3f;
        buf[i] = (saw * 0.5f + noise) * env_at(env, t, 0.5f);
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Hit: short high-frequency tick ----- */
static Wave synth_hit(void) {
    int n = (int)(SR * 0.08f);
    float* buf = RL_CALLOC(n, sizeof(float));
    Envelope env = { 0.001f, 0.02f, 0.3f, 0.05f };
    float phase = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float pitch = 2200.0f - 1000.0f * (t / 0.08f);
        phase += pitch / SR;
        float sq = (phase - (int)phase) < 0.5f ? 0.6f : -0.6f;
        float noise = (rnd01() - 0.5f) * 0.4f;
        buf[i] = (sq + noise) * env_at(env, t, 0.08f);
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Pain: short grunt-like buzz ----- */
static Wave synth_pain(void) {
    int n = (int)(SR * 0.22f);
    float* buf = RL_CALLOC(n, sizeof(float));
    float phase = 0;
    Envelope env = { 0.01f, 0.04f, 0.6f, 0.15f };
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float vibrato = 1.0f + 0.06f * sinf(t * 50.0f);
        float pitch = 180.0f * vibrato - 60.0f * (t / 0.22f);
        phase += pitch / SR;
        float saw = (phase - (int)phase) * 2.0f - 1.0f;
        float noise = (rnd01() - 0.5f) * 0.25f;
        buf[i] = (saw * 0.6f + noise) * env_at(env, t, 0.22f);
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Death: descending moan ----- */
static Wave synth_death(void) {
    int n = (int)(SR * 0.6f);
    float* buf = RL_CALLOC(n, sizeof(float));
    float phase = 0;
    Envelope env = { 0.02f, 0.08f, 0.7f, 0.4f };
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float pitch = 220.0f - 150.0f * (t / 0.6f);
        phase += pitch / SR;
        float saw = (phase - (int)phase) * 2.0f - 1.0f;
        float noise = (rnd01() - 0.5f) * 0.2f;
        buf[i] = (saw * 0.55f + noise) * env_at(env, t, 0.6f);
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Jump: quick up-chirp ----- */
static Wave synth_jump(void) {
    int n = (int)(SR * 0.09f);
    float* buf = RL_CALLOC(n, sizeof(float));
    float phase = 0;
    Envelope env = { 0.002f, 0.03f, 0.5f, 0.05f };
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float pitch = 350.0f + 400.0f * (t / 0.09f);
        phase += pitch / SR;
        float sq = (phase - (int)phase) < 0.5f ? 1.0f : -1.0f;
        buf[i] = sq * 0.35f * env_at(env, t, 0.09f);
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Land: thud ----- */
static Wave synth_land(void) {
    int n = (int)(SR * 0.10f);
    float* buf = RL_CALLOC(n, sizeof(float));
    float lp = 0;
    Envelope env = { 0.001f, 0.03f, 0.3f, 0.06f };
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float noise = (rnd01() - 0.5f) * 2.0f;
        lp = lp * 0.85f + noise * 0.15f;
        buf[i] = lp * 0.5f * env_at(env, t, 0.10f);
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Pickup: happy two-tone chime ----- */
static Wave synth_pickup(void) {
    int n = (int)(SR * 0.20f);
    float* buf = RL_CALLOC(n, sizeof(float));
    float phase1 = 0, phase2 = 0;
    Envelope env1 = { 0.005f, 0.04f, 0.6f, 0.15f };
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        phase1 += 880.0f / SR;
        phase2 += 1320.0f / SR;
        float sin1 = sinf(phase1 * 6.2831853f);
        float sin2 = sinf(phase2 * 6.2831853f);
        /* Second tone enters halfway */
        float mix = t < 0.08f ? sin1 : (sin1 * 0.5f + sin2 * 0.5f);
        buf[i] = mix * 0.5f * env_at(env1, t, 0.20f);
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Double jump: lighter up-chirp with a short whoosh tail ----- */
static Wave synth_double_jump(void) {
    int n = (int)(SR * 0.13f);
    float* buf = RL_CALLOC(n, sizeof(float));
    float phase = 0;
    Envelope env = { 0.001f, 0.025f, 0.4f, 0.08f };
    float lp = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        /* Higher start pitch, faster sweep — sounds "bouncier" than a ground jump */
        float pitch = 620.0f + 500.0f * (t / 0.13f);
        phase += pitch / SR;
        float sq = (phase - (int)phase) < 0.5f ? 1.0f : -1.0f;
        /* Soft whoosh beneath the tone */
        float noise = (rnd01() - 0.5f) * 2.0f;
        lp = lp * 0.7f + noise * 0.3f;
        buf[i] = (sq * 0.30f + lp * 0.12f) * env_at(env, t, 0.13f);
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Footstep: boot-on-concrete thud, ~90ms ----- */
static Wave synth_footstep(void) {
    int n = (int)(SR * 0.09f);
    float* buf = RL_CALLOC(n, sizeof(float));
    Envelope env = { 0.0005f, 0.018f, 0.0f, 0.07f };
    float lp_lo = 0, lp_mid = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float noise = (rnd01() - 0.5f) * 2.0f;
        /* Low-pass for thud body (~80 Hz) */
        lp_lo  = lp_lo  * 0.965f + noise * 0.035f;
        /* Mid crunch layer (~300 Hz) */
        lp_mid = lp_mid * 0.88f  + noise * 0.12f;
        float e = env_at(env, t, 0.09f);
        buf[i] = (lp_lo * 0.75f + lp_mid * 0.25f) * e;
    }
    /* Soft clip */
    for (int i = 0; i < n; i++) {
        float v = buf[i] * 2.2f;
        buf[i] = v / (1.0f + fabsf(v));
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Weapon switch: sharp mechanical click, ~40ms ----- */
static Wave synth_weapon_switch(void) {
    int n = (int)(SR * 0.04f);
    float* buf = RL_CALLOC(n, sizeof(float));
    Envelope env = { 0.0003f, 0.005f, 0.0f, 0.034f };
    float lp = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float noise = (rnd01() - 0.5f) * 2.0f;
        /* Bright high-freq click — minimal low-pass */
        lp = lp * 0.45f + noise * 0.55f;
        buf[i] = lp * 0.9f * env_at(env, t, 0.04f);
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Quad Damage pickup: rising electrical surge, ~1.2s.
 * A fast rising pitch sweep (100→3000 Hz) plus crackling arc noise to sell
 * the "massive power injection" feel.  Fades out with a brief sustain ring. */
static Wave synth_quad_pickup(void) {
    int n = (int)(SR * 1.2f);
    float* buf = RL_CALLOC(n, sizeof(float));
    float phase = 0;
    float lp = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        /* Exponential pitch sweep: 100 Hz → 3000 Hz over 0.7s, then hold */
        float sweep_t = t < 0.7f ? t / 0.7f : 1.0f;
        float freq = 100.0f + (3000.0f - 100.0f) * sweep_t * sweep_t;
        phase += freq / SR;
        float sine = sinf(phase * 6.2831853f);
        /* Env: fast attack, sustain through sweep, fade at end */
        float env;
        if      (t < 0.02f) env = t / 0.02f;
        else if (t < 0.9f)  env = 1.0f;
        else                env = 1.0f - (t - 0.9f) / 0.3f;
        /* Crackling arc noise layered in */
        float noise = (rnd01() - 0.5f) * 2.0f;
        lp = lp * 0.7f + noise * 0.3f;
        float arc = (sweep_t < 0.8f) ? lp * 0.35f * (1.0f - sweep_t * 0.5f) : 0;
        buf[i] = (sine * 0.55f + arc) * env * 0.9f;
    }
    /* Soft clip */
    for (int i = 0; i < n; i++) {
        float s = buf[i];
        if (s >  1.0f) s = 0.9f + tanhf((s - 0.9f) * 2.0f) * 0.1f;
        if (s < -1.0f) s = -0.9f + tanhf((s + 0.9f) * 2.0f) * 0.1f;
        buf[i] = s;
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Mega Health pickup: deep resonant healing pulse, ~0.9s.
 * Low-frequency sine burst (80 Hz) with harmonic overtones and a soft
 * "body fill" sensation — warm, rich, unmistakably positive. */
static Wave synth_mega_pickup(void) {
    int n = (int)(SR * 0.9f);
    float* buf = RL_CALLOC(n, sizeof(float));
    float ph1 = 0, ph2 = 0, ph3 = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float env;
        if      (t < 0.04f) env = t / 0.04f;
        else if (t < 0.45f) env = 1.0f;
        else                env = 1.0f - (t - 0.45f) / 0.45f;
        ph1 += 80.0f / SR;
        ph2 += 160.0f / SR;
        ph3 += 320.0f / SR;
        float sig = sinf(ph1 * 6.2831853f) * 0.55f
                  + sinf(ph2 * 6.2831853f) * 0.28f
                  + sinf(ph3 * 6.2831853f) * 0.12f;
        /* Gentle shimmer: amplitude modulation at 6 Hz */
        float shimmer = 0.88f + 0.12f * sinf(t * 6.0f * 6.2831853f);
        buf[i] = sig * env * shimmer * 0.85f;
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Kill confirm: clean bell-like ding — two stacked sine partials,
 * fast attack and medium decay (~180ms).  Should be immediately distinct
 * from the hit sound (which is a square-wave buzz). */
static Wave synth_kill_confirm(void) {
    float dur = 0.18f;
    int n = (int)(SR * dur);
    float* buf = RL_CALLOC(n, sizeof(float));
    float ph1 = 0, ph2 = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float env = (t < 0.004f) ? (t / 0.004f)
                                 : expf(-t * 14.0f);
        ph1 += 1480.0f / SR;   /* fundamental — bright C */
        ph2 += 2220.0f / SR;   /* perfect fifth up */
        float sig = sinf(ph1 * 6.2831853f) * 0.65f
                  + sinf(ph2 * 6.2831853f) * 0.35f;
        buf[i] = sig * env * 0.9f;
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Announcer (mid-tier): punchy 3-note ascending arpeggio stab (~0.35s).
 * Plays for DOUBLE KILL, KILLING SPREE, etc.  Designed to be instantly
 * recognisable and distinct from the kill-confirm bell (which is a single
 * 1480 Hz partial with no attack click). Here we use a noise transient up
 * front plus three stacked electronic tones at 440→660→880 Hz, each with a
 * fast exponential decay. */
static Wave synth_announcer(void) {
    float dur = 0.35f;
    int n = (int)(SR * dur);
    float* buf = RL_CALLOC(n, sizeof(float));

    /* Impact transient: noise burst 0–8ms */
    int imp_n = (int)(SR * 0.008f);
    for (int i = 0; i < imp_n; i++) {
        float t = (float)i / SR;
        buf[i] += (rnd01() - 0.5f) * 2.0f * (1.0f - t / 0.008f) * 0.55f;
    }

    /* Three ascending tones: 440, 660, 880 Hz — each ~80ms, staggered 80ms apart */
    static const float freqs[3]  = { 440.0f,  660.0f,  880.0f };
    static const float offsets[3]= { 0.005f,  0.085f,  0.165f };
    for (int ni = 0; ni < 3; ni++) {
        int ns = (int)(SR * offsets[ni]);
        int nn = (int)(SR * 0.08f);
        float ph = 0, ph5 = 0;
        for (int i = 0; i < nn && ns + i < n; i++) {
            float t = (float)i / SR;
            float env = (t < 0.005f) ? (t / 0.005f) : expf(-(t - 0.005f) * 18.0f);
            ph  += freqs[ni] / SR;
            ph5 += freqs[ni] * 1.5f / SR;   /* perfect-fifth overtone for brightness */
            float sig = sinf(ph  * 6.2831853f) * 0.62f
                      + sinf(ph5 * 6.2831853f) * 0.20f;
            buf[ns + i] += sig * env * 0.55f;
        }
    }

    for (int i = 0; i < n; i++) {
        float s = buf[i];
        if (s >  0.9f) s = 0.9f + tanhf((s - 0.9f) * 2.0f) * 0.1f;
        if (s < -0.9f) s = -0.9f + tanhf((s + 0.9f) * 2.0f) * 0.1f;
        buf[i] = s * 0.85f;
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Announcer (big): deep orchestral power hit (~0.65s).
 * Plays for GODLIKE, FIGHT!, FIRST BLOOD — needs weight and authority.
 * Four layers: (1) 80 Hz bass thud, (2) broadband crack transient,
 * (3) A-minor power chord (220/277/330 Hz) with medium decay,
 * (4) 3500 Hz shimmer for air and sparkle. */
static Wave synth_announcer_big(void) {
    float dur = 0.65f;
    int n = (int)(SR * dur);
    float* buf = RL_CALLOC(n, sizeof(float));

    /* Layer 1: bass thud 0–200ms */
    {
        float ph1 = 0, ph2 = 0;
        int bass_n = (int)(SR * 0.20f);
        for (int i = 0; i < bass_n; i++) {
            float t = (float)i / SR;
            float env = (t < 0.010f) ? (t / 0.010f) : expf(-(t - 0.010f) * 10.0f);
            ph1 += 80.0f  / SR;
            ph2 += 160.0f / SR;
            buf[i] += (sinf(ph1 * 6.2831853f) * 0.70f
                     + sinf(ph2 * 6.2831853f) * 0.25f) * env;
        }
    }

    /* Layer 2: crack transient 0–20ms */
    {
        int crack_n = (int)(SR * 0.020f);
        for (int i = 0; i < crack_n; i++) {
            float t = (float)i / SR;
            float env = (t < 0.002f) ? (t / 0.002f) : expf(-(t - 0.002f) * 80.0f);
            buf[i] += (rnd01() - 0.5f) * 2.0f * env * 0.80f;
        }
    }

    /* Layer 3: A-minor power chord 5–510ms */
    {
        static const float cfreqs[3] = { 220.0f, 277.18f, 330.0f };
        float ph[3] = {0, 0, 0};
        int cs = (int)(SR * 0.005f);
        int cn = (int)(SR * 0.50f);
        for (int i = 0; i < cn && cs + i < n; i++) {
            float t = (float)i / SR;
            float env = (t < 0.015f) ? (t / 0.015f)
                      : (t < 0.20f)  ? 1.0f
                      :                expf(-(t - 0.20f) * 5.0f);
            float sig = 0;
            for (int c = 0; c < 3; c++) { ph[c] += cfreqs[c] / SR; sig += sinf(ph[c] * 6.2831853f); }
            buf[cs + i] += sig * env * 0.30f;
        }
    }

    /* Layer 4: high shimmer 0–300ms */
    {
        float ph = 0;
        int sn = (int)(SR * 0.30f);
        for (int i = 0; i < sn; i++) {
            float t = (float)i / SR;
            float env = (t < 0.005f) ? (t / 0.005f) : expf(-(t - 0.005f) * 12.0f);
            ph += 3500.0f / SR;
            buf[i] += sinf(ph * 6.2831853f) * env * 0.14f;
        }
    }

    for (int i = 0; i < n; i++) {
        float s = buf[i];
        if (s >  0.9f) s = 0.9f + tanhf((s - 0.9f) * 2.0f) * 0.1f;
        if (s < -0.9f) s = -0.9f + tanhf((s + 0.9f) * 2.0f) * 0.1f;
        buf[i] = s * 0.80f;
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Machinegun: rapid metallic crack, ~65ms.
 * Short bright noise burst (the crack) layered with a 1400Hz damped ring
 * (bolt/receiver rattle) and a quick low thump (gas pressure).  Fast attack
 * so rapid-fire shots stay crisp and distinct rather than blurring together. */
static Wave synth_machinegun(void) {
    int n = (int)(SR * 0.065f);
    float* buf = RL_CALLOC(n, sizeof(float));

    /* Layer 1: bright crack (0-10ms) — high-frequency noise burst */
    float lp_hi = 0;
    int crack_n = (int)(SR * 0.010f);
    for (int i = 0; i < crack_n; i++) {
        float t = (float)i / SR;
        float env = (t < 0.001f) ? t / 0.001f : expf(-(t - 0.001f) * 220.0f);
        float noise = (rnd01() - 0.5f) * 2.0f;
        lp_hi = lp_hi * 0.35f + noise * 0.65f;   /* highpass-like: minimal smoothing */
        buf[i] += lp_hi * env * 0.85f;
    }

    /* Layer 2: mid thump (2-30ms) — lowpassed noise for pressure body */
    float lp_lo = 0;
    int thump_start = (int)(SR * 0.002f);
    int thump_n = (int)(SR * 0.030f);
    for (int i = 0; i < thump_n; i++) {
        float t = (float)i / SR;
        float env = (t < 0.003f) ? t / 0.003f : expf(-(t - 0.003f) * 55.0f);
        float noise = (rnd01() - 0.5f) * 2.0f;
        lp_lo = lp_lo * 0.88f + noise * 0.12f;
        if (thump_start + i < n) buf[thump_start + i] += lp_lo * env * 0.70f;
    }

    /* Layer 3: metallic ring (8-65ms) — damped 1400Hz sine for bolt character */
    float phase = 0;
    int ring_start = (int)(SR * 0.008f);
    int ring_n = n - ring_start;
    for (int i = 0; i < ring_n; i++) {
        float t = (float)i / SR;
        float env = expf(-t * 70.0f);
        phase += 1400.0f / SR;
        if (ring_start + i < n) buf[ring_start + i] += sinf(phase * 6.2831853f) * env * 0.30f;
    }

    /* Soft clip */
    for (int i = 0; i < n; i++) {
        float s = buf[i];
        if (s >  0.9f) s = 0.9f + tanhf((s - 0.9f) * 2.0f) * 0.1f;
        if (s < -0.9f) s = -0.9f + tanhf((s + 0.9f) * 2.0f) * 0.1f;
        buf[i] = s * 0.88f;
    }

    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- Ambient music: dark industrial drone loop (~8 seconds) ----- */
static Wave synth_ambient_music(void) {
    int n = SR * 8;
    float* buf = RL_CALLOC(n, sizeof(float));

    /* Layer 1: Sub-bass drone — A1 (55 Hz) with harmonics, slow tremolo */
    float ph1 = 0, ph2 = 0, ph3 = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float tremolo = 0.72f + 0.28f * sinf(t * 0.31f * 6.2831853f);
        ph1 += 55.0f / SR;
        ph2 += 110.0f / SR;
        ph3 += 165.0f / SR;
        buf[i] += (sinf(ph1 * 6.2831853f) * 0.50f
                 + sinf(ph2 * 6.2831853f) * 0.22f
                 + sinf(ph3 * 6.2831853f) * 0.08f) * tremolo * 0.55f;
    }

    /* Layer 2: Mid pad — A minor chord (A3+C4+E4) through a sweeping low-pass */
    float pad_ph[3] = {0, 0, 0};
    static const float PAD_F[3] = { 220.0f, 261.63f, 329.63f };
    float lp_pad = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float sweep = 0.015f + 0.10f * (0.5f + 0.5f * sinf(t * 0.17f * 6.2831853f));
        float raw = 0;
        for (int j = 0; j < 3; j++) {
            pad_ph[j] += PAD_F[j] / SR;
            raw += ((pad_ph[j] - (int)pad_ph[j]) * 2.0f - 1.0f) * 0.33f;
        }
        lp_pad = lp_pad * (1.0f - sweep) + raw * sweep;
        buf[i] += lp_pad * 0.13f;
    }

    /* Layer 3: Rhythmic filtered-noise pulse at 120 BPM (2 beats/sec) */
    float lp_kick = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float beat_phase = fmodf(t * 2.0f, 1.0f);
        float env = expf(-beat_phase * 9.0f);
        float noise = (rnd01() - 0.5f) * 2.0f;
        lp_kick = lp_kick * 0.82f + noise * 0.18f;
        buf[i] += lp_kick * env * 0.32f;
    }

    /* Layer 4: High-frequency air texture (very subtle) */
    float lp_air = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        float mod = 0.25f + 0.18f * sinf(t * 0.11f * 6.2831853f);
        float noise = (rnd01() - 0.5f) * 2.0f;
        lp_air = lp_air * 0.97f + noise * 0.03f;
        buf[i] += (noise - lp_air) * mod * 0.035f;
    }

    /* Normalise and soft-clip */
    float peak = 0.001f;
    for (int i = 0; i < n; i++) if (fabsf(buf[i]) > peak) peak = fabsf(buf[i]);
    float scale = 0.82f / peak;
    for (int i = 0; i < n; i++) {
        float s = buf[i] * scale;
        if (s >  0.75f) s = 0.75f + tanhf((s - 0.75f) * 2.5f) * 0.18f;
        if (s < -0.75f) s = -0.75f + tanhf((s + 0.75f) * 2.5f) * 0.18f;
        buf[i] = s;
    }

    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- UI click: soft tick ----- */
static Wave synth_ui_click(void) {
    int n = (int)(SR * 0.04f);
    float* buf = RL_CALLOC(n, sizeof(float));
    float phase = 0;
    Envelope env = { 0.001f, 0.01f, 0.3f, 0.03f };
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        phase += 1200.0f / SR;
        float sq = (phase - (int)phase) < 0.5f ? 1.0f : -1.0f;
        buf[i] = sq * 0.3f * env_at(env, t, 0.04f);
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ----- UI hover: very quiet tiny tick ----- */
static Wave synth_ui_hover(void) {
    int n = (int)(SR * 0.025f);
    float* buf = RL_CALLOC(n, sizeof(float));
    float phase = 0;
    Envelope env = { 0.001f, 0.008f, 0.2f, 0.015f };
    for (int i = 0; i < n; i++) {
        float t = (float)i / SR;
        phase += 1800.0f / SR;
        float sq = (phase - (int)phase) < 0.5f ? 1.0f : -1.0f;
        buf[i] = sq * 0.2f * env_at(env, t, 0.025f);
    }
    Wave w = wave_from_samples(buf, n);
    RL_FREE(buf);
    return w;
}

/* ============================================================
 * Init / load / unload
 * ============================================================ */

static Wave synth_for(SoundId id) {
    switch (id) {
        case SND_PISTOL:         return synth_pistol();
        case SND_SHOTGUN:        return synth_shotgun();
        case SND_ROCKET_FIRE:    return synth_rocket_fire();
        case SND_ROCKET_EXPLODE: return synth_rocket_explode();
        case SND_RAIL_FIRE:      return synth_rail();
        case SND_HIT:            return synth_hit();
        case SND_PAIN:           return synth_pain();
        case SND_DEATH:          return synth_death();
        case SND_JUMP:           return synth_jump();
        case SND_LAND:           return synth_land();
        case SND_PICKUP:         return synth_pickup();
        case SND_UI_CLICK:       return synth_ui_click();
        case SND_UI_HOVER:       return synth_ui_hover();
        case SND_DOUBLE_JUMP:    return synth_double_jump();
        case SND_FOOTSTEP:       return synth_footstep();
        case SND_WEAPON_SWITCH:  return synth_weapon_switch();
        case SND_MACHINEGUN:     return synth_machinegun();
        case SND_QUAD_PICKUP:    return synth_quad_pickup();
        case SND_MEGA_PICKUP:    return synth_mega_pickup();
        case SND_KILL_CONFIRM:   return synth_kill_confirm();
        case SND_ANNOUNCER:      return synth_announcer();
        case SND_ANNOUNCER_BIG:  return synth_announcer_big();
        default:                 return (Wave){0};
    }
}

void snd_init(void) {
    memset(g_sounds, 0, sizeof(g_sounds));
    memset(g_loaded, 0, sizeof(g_loaded));

    for (int i = 1; i < SND_COUNT; i++) {
        const char* path = SND_PATHS[i];
        if (!path) continue;

        Wave w = {0};
        /* Prefer user-supplied file if present */
        if (FileExists(path)) {
            w = LoadWave(path);
            if (w.frameCount > 0) {
                LOG_I("[sound] loaded custom %s", path);
            }
        }
        /* Otherwise synthesize and cache */
        if (w.frameCount == 0) {
            w = synth_for((SoundId)i);
            if (w.frameCount > 0) {
                /* Try to save the cached file so modders can hear what they're
                 * replacing. Failure is silent — happens on read-only installs. */
                ExportWave(w, path);
            }
        }
        if (w.frameCount > 0) {
            g_sounds[i] = LoadSoundFromWave(w);
            UnloadWave(w);
            g_loaded[i] = true;
        }
    }
    snd_set_master_volume((float)g_settings.master_volume / 100.0f);

    /* Ambient music — generate if missing, then load as streaming Music */
    if (!FileExists(MUSIC_PATH)) {
        Wave mw = synth_ambient_music();
        if (mw.frameCount > 0) {
            ExportWave(mw, MUSIC_PATH);
            UnloadWave(mw);
        }
    }
    if (FileExists(MUSIC_PATH)) {
        g_music = LoadMusicStream(MUSIC_PATH);
        if (g_music.stream.buffer != NULL) {
            g_music.looping = true;
            SetMusicVolume(g_music, 0.35f);  /* quieter than SFX */
            g_music_loaded = true;
            LOG_I("[sound] ambient music ready (%s)", MUSIC_PATH);
        }
    }
}

void snd_shutdown(void) {
    if (g_music_loaded) { StopMusicStream(g_music); UnloadMusicStream(g_music); }
    g_music_loaded = g_music_playing = false;
    for (int i = 0; i < SND_COUNT; i++) {
        if (g_loaded[i]) UnloadSound(g_sounds[i]);
        g_loaded[i] = false;
    }
}

void snd_tick(void) {
    if (g_music_loaded && g_music_playing)
        UpdateMusicStream(g_music);
}

void snd_music_start(void) {
    if (!g_music_loaded || g_music_playing) return;
    PlayMusicStream(g_music);
    g_music_playing = true;
}

void snd_music_stop(void) {
    if (!g_music_loaded || !g_music_playing) return;
    StopMusicStream(g_music);
    g_music_playing = false;
}

void snd_set_master_volume(float v) {
    if (v < 0) v = 0;
    if (v > 1) v = 1;
    g_master_volume = v;
    SetMasterVolume(v);
    if (g_music_loaded) SetMusicVolume(g_music, 0.35f);
}

void snd_play(SoundId id) {
    if (id <= SND_NONE || id >= SND_COUNT) return;
    if (!g_loaded[id]) return;
    SetSoundVolume(g_sounds[id], 1.0f);
    SetSoundPan(g_sounds[id], 0.5f);
    PlaySound(g_sounds[id]);
}

void snd_play_at(SoundId id, Vector3 source, Vector3 listener_pos, float listener_yaw) {
    if (id <= SND_NONE || id >= SND_COUNT) return;
    if (!g_loaded[id]) return;

    Vector3 to = Vector3Subtract(source, listener_pos);
    float dist = Vector3Length(to);

    /* Inverse-linear falloff; inaudible past ~40 meters */
    float volume = 1.0f / (1.0f + dist * 0.08f);
    if (volume < 0.02f) return;   /* don't bother triggering at effectively silent */
    if (volume > 1.0f) volume = 1.0f;

    /* Pan: project direction onto listener's right vector (XZ plane) */
    float cy = cosf(listener_yaw), sy = sinf(listener_yaw);
    Vector3 right = { cy, 0.0f, -sy };
    float pan = 0.5f;
    if (dist > 0.001f) {
        Vector3 ndir = Vector3Scale(to, 1.0f / dist);
        float d = Vector3DotProduct(ndir, right);   /* -1..1 */
        /* raylib pan: 0.0 = all left, 1.0 = all right — note the inversion */
        pan = 0.5f - d * 0.5f;
    }

    SetSoundVolume(g_sounds[id], volume);
    SetSoundPan(g_sounds[id], pan);
    PlaySound(g_sounds[id]);
}

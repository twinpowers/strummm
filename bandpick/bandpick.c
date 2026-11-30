/*
 * Bandpick - a Schwung MIDI FX: one pad strums a band-voiced guitar chord, a pattern picks its
 * strings one at a time, and a tremolo arm bends it.
 *
 * Three engines, each switched on its own PARTS page so this one module can be any of the three
 * it was built from:
 *
 *   BANDS   on  = a pad becomes a band-voiced six-string chord (Bandstrum)
 *           off = your own notes are used instead; a pattern picks them (Guitar Pick)
 *   PATTERN on  = steps pick the strings on the grid; step 0 strums the whole chord
 *           off = every pad press strums at once, as Bandstrum did
 *   TREM    on  = pressure, the spring-loaded ARM knob and the wobble bend the pitch (Tremarm)
 *           off = no bend is produced at all
 *
 * With BANDS and PATTERN both off, notes pass straight through and only the arm colours them.
 * A pitch bend from the arm and a step DIVE are summed into one bend stream, so they never fight.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "voicings.h"

#define BP_VERSION "0.2.7"

/* ---- parameters ------------------------------------------------------------- */

enum {
    /* the band chord engine */
    P_BAND, P_KEY, P_SCALE, P_STRUM, P_SUST, P_DIR, P_OCT, P_ROW,
    /* the pattern engine */
    P_PRESET, P_STRINGS, P_BPM, P_DIV, P_SYNC, P_LENGTH,
    /* the strummed notes */
    P_VELO, P_HUMAN, P_MUTE, P_DIVE, P_GLIDE, P_ATFX,
    /* the tremolo arm */
    P_ARM, P_ARMRNG, P_SNAP, P_AHOLD, P_PDIVE, P_SENS, P_AUTO, P_ATIME,
    P_W_DEPTH, P_W_RATE, P_AT_THRU, P_TPRESET,
    /* the switches that make each engine independent */
    P_BANDS, P_PATTERN, P_TREM, P_CHORD,
    /* when a new chord takes over */
    P_QUANT,
    /* voicing */
    P_TWELVE,
    P_STEP1,
    P_STEPN = P_STEP1 + 8,
    NPARAMS = P_STEPN
};
enum { BAND_CURE, BAND_LUSH, BAND_MBV, BAND_MARR, BAND_TRAD,
       BAND_U2, BAND_JOYDIV, BAND_COCTEAU, BAND_RIDE, BAND_SLOWDIVE, BAND_GANG4, BAND_SIOUXSIE, NBANDS };
/* kVoice has no TRAD entry (triads are computed), so later bands sit one slot lower there. */
#define VIDX(band) ((band) > BAND_TRAD ? (band) - 1 : (band))
enum { DIR_DOWN, DIR_UP, DIR_ALT };
enum { ROW_AUTO, ROW_1, ROW_2 };

typedef struct {
    const char *key, *name;
    int type;                 /* 0 int, 1 enum */
    int mn, mx, def;
    const char *opts;
    const char *unit;
} pdef_t;

static const pdef_t kP[NPARAMS] = {
    [P_BAND]    = {"band",  "BAND",  1, 0, NBANDS - 1, 0,
                   "CURE,LUSH,MBV,MARR,TRAD,U2,JOYDIV,COCTEAU,RIDE,SLOWDIVE,GANG4,SIOUXSIE", NULL},
    [P_KEY]     = {"key",   "KEY",   1, 0, 11,  0, "C,C#,D,D#,E,F,F#,G,G#,A,A#,B", NULL},
    [P_SCALE]   = {"scale", "SCALE", 1, 0, 15,  0,
                   "MAJOR,MINOR,DORIAN,PHRYGIAN,LYDIAN,MIXOLYD,LOCRIAN,HARM MIN,MELOD MIN,MAJ PENT,MIN PENT,"
                   "BLUES,WHOLE,HUNG MIN,SPANISH,HIROJOSHI", NULL},
    [P_STRUM]   = {"strum", "STRUM", 0, 2, 80,  22, NULL, "ms"},
    [P_SUST]    = {"sust",  "SUST",  0, 0, 100, 39, NULL, NULL},
    [P_DIR]     = {"dir",   "DIR",   1, 0, 2,   2, "DOWN,UP,ALT", NULL},
    [P_OCT]     = {"oct",   "OCT",   0, -3, 3,  0, NULL, NULL},
    [P_ROW]     = {"row",   "ROW",   1, 0, 2,   0, "AUTO,ROW1,ROW2", NULL},
    [P_PRESET]  = {"preset", "PICK", 1, 0, 11,  0,
                   "Custom,Strum,Up,Down,Alt,Travis,Gallop,Pedal,Cascade,Sweep,Skip,Tremolo", NULL},
    [P_STRINGS] = {"strings", "STRINGS", 0, 1, 6, 6, NULL, NULL},
    [P_BPM]     = {"bpm",   "BPM",   0, 40, 240, 120, NULL, NULL},
    [P_DIV]     = {"division", "RATE", 1, 0, 2, 1, "1/4,1/8,1/16", NULL},
    [P_SYNC]    = {"sync",  "SYNC",  1, 0, 1,   0, "Free,Clock", NULL},
    [P_LENGTH]  = {"length", "LENGTH", 0, 1, 8, 8, NULL, NULL},
    [P_VELO]    = {"velo",  "VELO",  0, 0, 127, 100, NULL, NULL},
    [P_HUMAN]   = {"human", "HUMAN", 0, 0, 100, 0, NULL, NULL},
    [P_MUTE]    = {"mute",  "MUTE",  1, 0, 1,   0, "OFF,ON", NULL},
    [P_DIVE]    = {"dive",  "DIVE",  0, 0, 100, 0, NULL, NULL},
    [P_GLIDE]   = {"glide", "GLIDE", 0, 0, 100, 50, NULL, NULL},
    [P_ATFX]    = {"atfx",  "AT>FX", 1, 0, 2,   0, "OFF,FX1,FX2", NULL},
    [P_ARM]     = {"arm",   "ARM",   0, -100, 100, 0, NULL, NULL},
    [P_ARMRNG]  = {"armrng", "A.RNG", 0, 1, 12, 12, NULL, "st"},
    [P_SNAP]    = {"snap",  "SNAP",  0, 0, 100, 0, NULL, NULL},
    [P_AHOLD]   = {"ahold", "HOLD",  0, 0, 100, 40, NULL, NULL},
    [P_PDIVE]   = {"pdive", "P.DIVE", 0, -12, 12, 0, NULL, "st"},
    [P_SENS]    = {"sens",  "SENS",  0, 0, 100, 60, NULL, NULL},
    [P_AUTO]    = {"auto",  "AUTO",  0, -12, 12, 0, NULL, "st"},
    [P_ATIME]   = {"atime", "ATIME", 0, 0, 100, 50, NULL, NULL},
    [P_W_DEPTH] = {"w_depth", "W.DPTH", 0, 0, 100, 0, NULL, NULL},
    [P_W_RATE]  = {"w_rate", "W.RATE", 0, 0, 100, 35, NULL, NULL},
    [P_AT_THRU] = {"at_thru", "AT.THRU", 1, 0, 1, 1, "EAT,PASS", NULL},
    [P_TPRESET] = {"tpreset", "T.PRESET", 1, 0, 9, 0,
                   "INIT,Dive Bomb,Shallow Dip,Whammy Rise,Arm Dip,Slow Scoop,Spring Arm,"
                   "Spring Whammy,Drifting Tape,Dive and Dip", NULL},
    [P_BANDS]   = {"bands", "BANDS", 1, 0, 1, 1, "OFF,ON", NULL},
    [P_PATTERN] = {"pattern", "PATTERN", 1, 0, 1, 1, "OFF,ON", NULL},
    [P_TREM]    = {"trem",  "TREM",  1, 0, 1, 1, "OFF,ON", NULL},
    [P_CHORD]   = {"chord", "CHORD", 1, 0, 1, 1, "OFF,ON", NULL},
    [P_QUANT]   = {"quant", "CH.HIT", 1, 0, 5, 0, "OFF,BAR,1/2,1/4,1/8,1/16", NULL},
    [P_TWELVE]  = {"twelve", "12STR", 1, 0, 1, 0, "OFF,ON", NULL},
    [P_STEP1 + 0] = {"step1", "STEP 1", 0, 0, 6, 0, NULL, NULL},
    [P_STEP1 + 1] = {"step2", "STEP 2", 0, 0, 6, 1, NULL, NULL},
    [P_STEP1 + 2] = {"step3", "STEP 3", 0, 0, 6, 2, NULL, NULL},
    [P_STEP1 + 3] = {"step4", "STEP 4", 0, 0, 6, 3, NULL, NULL},
    [P_STEP1 + 4] = {"step5", "STEP 5", 0, 0, 6, 4, NULL, NULL},
    [P_STEP1 + 5] = {"step6", "STEP 6", 0, 0, 6, 3, NULL, NULL},
    [P_STEP1 + 6] = {"step7", "STEP 7", 0, 0, 6, 2, NULL, NULL},
    [P_STEP1 + 7] = {"step8", "STEP 8", 0, 0, 6, 1, NULL, NULL},
};

/* What a band sounds like out of the box (strum ms, sustain, velocity, dive, glide). Applied when
 * the band is changed from the UI; a restored state is taken literally. */
typedef struct { int strum, sust, velo, dive, glide; } bdef_t;
static const bdef_t kBandDef[NBANDS] = {
    [BAND_CURE] = {22, 39, 100, 0, 50},
    [BAND_LUSH] = {18, 43, 105, 16, 63},
    [BAND_MBV]  = {24, 35, 100, 35, 50},
    [BAND_MARR] = {18, 35, 100, 0, 50},
    [BAND_TRAD] = {20, 29, 100, 0, 50},
    [BAND_U2]       = {12, 30, 105, 0, 50},
    [BAND_JOYDIV]   = {28, 26, 100, 0, 50},
    [BAND_COCTEAU]  = {26, 55, 95, 12, 60},
    [BAND_RIDE]     = {10, 33, 108, 0, 50},
    [BAND_SLOWDIVE] = {30, 60, 95, 25, 60},
    [BAND_GANG4]    = {6, 12, 115, 0, 50},
    [BAND_SIOUXSIE] = {16, 30, 102, 0, 50},
};

/* Scales, in the same order as the SCALE options. Set KEY + SCALE to what the pads are set to; the
 * chord for a pad is rooted on the note the pad sends. */
typedef struct { int n; int note[8]; } scale_t;
static const scale_t kScale[16] = {
    {7, {0, 2, 4, 5, 7, 9, 11}},   /* major */
    {7, {0, 2, 3, 5, 7, 8, 10}},   /* minor */
    {7, {0, 2, 3, 5, 7, 9, 10}},   /* dorian */
    {7, {0, 1, 3, 5, 7, 8, 10}},   /* phrygian */
    {7, {0, 2, 4, 6, 7, 9, 11}},   /* lydian */
    {7, {0, 2, 4, 5, 7, 9, 10}},   /* mixolydian */
    {7, {0, 1, 3, 5, 6, 8, 10}},   /* locrian */
    {7, {0, 2, 3, 5, 7, 8, 11}},   /* harmonic minor */
    {7, {0, 2, 3, 5, 7, 9, 11}},   /* melodic minor */
    {5, {0, 2, 4, 7, 9}},          /* major pentatonic */
    {5, {0, 3, 5, 7, 10}},         /* minor pentatonic */
    {6, {0, 3, 5, 6, 7, 10}},      /* minor blues */
    {6, {0, 2, 4, 6, 8, 10}},      /* whole tone */
    {7, {0, 2, 3, 6, 7, 8, 11}},   /* hungarian minor */
    {7, {0, 1, 4, 5, 7, 8, 10}},   /* spanish (phrygian dominant) */
    {5, {0, 2, 3, 7, 8}},          /* hirojoshi */
};

enum { Q_MAJ, Q_MIN, Q_DIM };
/* Quality of the chord of each degree in the two chord tables (major and minor scale). */
static const int kTabQ[2][7] = {{Q_MAJ, Q_MIN, Q_MIN, Q_MAJ, Q_MAJ, Q_MIN, Q_DIM},
                                {Q_MIN, Q_DIM, Q_MAJ, Q_MIN, Q_MIN, Q_MAJ, Q_MAJ}};

static int in_scale(const scale_t *sc, int pc)
{
    for (int i = 0; i < sc->n; i++) if (sc->note[i] == pc % 12) return 1;
    return 0;
}

/* Quality of the triad on scale note `root`, read from what the scale itself contains above it. */
static int quality_at(const scale_t *sc, int root)
{
    const int has3 = in_scale(sc, root + 3), has4 = in_scale(sc, root + 4);
    const int has7 = in_scale(sc, root + 7), has6 = in_scale(sc, root + 6);
    if (has3 && !has4) return (!has7 && has6) ? Q_DIM : Q_MIN;
    return Q_MAJ;
}

/* Which row of the chord table to use for a scale degree: the table of the scale's own tonic
 * quality, degree matched where its quality fits, else the nearest degree with the quality needed. */
static void table_degree(const scale_t *sc, int deg, int *tab, int *tdeg)
{
    const int tq = quality_at(sc, sc->note[0]);
    const int t = tq == Q_MAJ ? 0 : 1;
    const int want = quality_at(sc, sc->note[deg]);
    const int d7 = deg > 6 ? 6 : deg;
    int best = -1;
    for (int i = 0; i < 7; i++) {
        if (kTabQ[t][i] != want) continue;
        if (best < 0 || abs(i - d7) < abs(best - d7)) best = i;
    }
    *tab = t;
    *tdeg = best < 0 ? d7 : best;
}

#define NQ 192
#define NSTR 12                 /* six strings, each with a pair when 12-string is on */
#define MUTE_MS 150
#define RANGE_SEMIS 12.0f
#define BEND_CENTRE 8192
#define BEND_MAX 16383

/* ---- picking patterns ------------------------------------------------------- */

/* Step values are string numbers (1 = lowest note), 0 strums the whole chord.
 * Index 0 is Custom and keeps whatever the player has dialled in. */
typedef struct {
    const char *name;
    int length;
    int steps[8];
} preset_t;

static const preset_t kPreset[] = {
    {"Custom",  0, {0}},
    {"Strum",   1, {0}},
    {"Up",      6, {1, 2, 3, 4, 5, 6}},
    {"Down",    6, {6, 5, 4, 3, 2, 1}},
    {"Alt",     6, {1, 6, 2, 5, 3, 4}},
    {"Travis",  8, {1, 3, 2, 5, 1, 4, 2, 6}},
    {"Gallop",  6, {1, 1, 2, 1, 1, 3}},
    {"Pedal",   6, {1, 2, 1, 3, 1, 4}},
    {"Cascade", 8, {1, 2, 3, 4, 5, 6, 5, 4}},
    {"Sweep",   8, {1, 2, 3, 4, 5, 6, 6, 5}},
    {"Skip",    6, {1, 4, 2, 5, 3, 6}},
    {"Tremolo", 6, {1, 2, 1, 2, 1, 2}},
};
#define NPRESETS ((int)(sizeof(kPreset) / sizeof(kPreset[0])))

/* Tremarm's factory presets. A preset resets the arm's controls to their defaults, then applies its
 * own list; it never touches ARM (a performance position, not a sound). */
typedef struct { int k, v; } kv_t;
typedef struct { const char *name; kv_t kv[8]; } tpreset_t;

#define TP_END { -1, 0 }
static const tpreset_t kTPreset[] = {
    {"INIT",           { TP_END }},
    {"Dive Bomb",      { {P_PDIVE,-12}, {P_SENS,70}, TP_END }},
    {"Shallow Dip",    { {P_PDIVE,-3},  {P_SENS,55}, TP_END }},
    {"Whammy Rise",    { {P_PDIVE,7},   {P_SENS,65}, TP_END }},
    {"Arm Dip",        { {P_PDIVE,0},   {P_AUTO,-2}, {P_ATIME,35}, TP_END }},
    {"Slow Scoop",     { {P_PDIVE,0},   {P_AUTO,-5}, {P_ATIME,60}, {P_W_DEPTH,15}, TP_END }},
    {"Spring Arm",     { {P_PDIVE,0},   {P_ARMRNG,5}, {P_SNAP,70}, {P_AHOLD,30}, TP_END }},
    {"Spring Whammy",  { {P_PDIVE,0},   {P_ARMRNG,12}, {P_SNAP,85}, {P_AHOLD,20}, TP_END }},
    {"Drifting Tape",  { {P_PDIVE,-2},  {P_W_DEPTH,45}, {P_W_RATE,30}, TP_END }},
    {"Dive and Dip",   { {P_PDIVE,-7},  {P_SENS,60}, {P_AUTO,-1}, {P_W_DEPTH,20}, TP_END }},
};
#undef TP_END
#define NTPRESETS ((int)(sizeof(kTPreset) / sizeof(kTPreset[0])))

/* ---- event queue and strings ------------------------------------------------ */

typedef struct {
    int      kind;            /* 0 free, 1 note on */
    uint64_t due, off;        /* when to play, when it must be released */
    int      str, pitch, vel, ch;
    int      src, hold;       /* the note that caused it; held until that note is released */
} ev_t;

typedef struct {              /* one string: what is sounding and when it is released */
    int      on, pitch, ch;
    int      src, hold;
    uint64_t off_due;
} sstate_t;

/* One pickable note: a string of the band voicing, or one of your own held notes. */
typedef struct { int pitch, vel, ch, src, slot; } src_t;

#define MAX_HELD 16

typedef struct {
    int      v[NPARAMS];
    uint64_t now;             /* samples */
    ev_t     q[NQ];
    sstate_t s[NSTR];
    int      alt;             /* next ALT strum goes up */
    int      pedal;
    int      last_ch;
    uint32_t rng;
    /* the chord the held pads are asking for */
    int      chord[6];        /* 6th..1st string pitches, -1 = muted */
    int      chord_note, chord_vel, chord_ch;
    /* your own held notes, used when BANDS is off */
    int      held_note[MAX_HELD], held_vel[MAX_HELD], held_ch[MAX_HELD], nheld;
    /* the pattern */
    int      position, pending, clocks, transport;
    double   samples_left;
    /* a chord waiting for the CHORD IN grid */
    int      quant_on, quant_note, quant_vel, quant_ch, quant_first;
    uint64_t quant_at;        /* Free mode: the sample it lands on */
    int      quant_wait;      /* Clock mode: clocks until it lands */
    int      beat_clocks;     /* clocks since the bar started, 0..95 */
    /* the step dive, in 14-bit bend units; summed with the arm's bend */
    int      dip;
    uint64_t dip_next;
    /* the tremolo arm */
    int      host_arm;
    float    arm_pos, arm_idle;
    int      arm_springing;
    float    pat_any, chan_pressure, press_s, modwheel, lfo1, lfo2;
    int      auto_on;
    float    auto_t, sm_semis;
    int      last_bend, since_send;
    int      sr;              /* last sample rate seen, for switches that fire notes */
} bs_t;

static inline int clampi(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }
static inline float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }

static int pindex(const char *key)
{
    for (int i = 0; i < NPARAMS; i++) if (!strcmp(key, kP[i].key)) return i;
    return -1;
}

static int enum_find(const pdef_t *d, const char *val)
{
    const char *s = d->opts;
    int i = 0;
    while (s && *s) {
        const char *e = strchr(s, ',');
        int l = e ? (int)(e - s) : (int)strlen(s);
        if ((int)strlen(val) == l && !strncmp(val, s, (size_t)l)) return i;
        i++; s += l; if (*s == ',') s++;
    }
    return -1;
}

static int enum_name(const pdef_t *d, int idx, char *out, int cap)
{
    const char *s = d->opts;
    int i = 0;
    while (s && *s) {
        const char *e = strchr(s, ',');
        int l = e ? (int)(e - s) : (int)strlen(s);
        if (i == idx) return snprintf(out, (size_t)cap, "%.*s", l, s);
        i++; s += l; if (*s == ',') s++;
    }
    return -1;
}

/* ---- voicing ---------------------------------------------------------------- */

/* Pitches (or -1) for six strings, 6th..1st. deg = index into the chosen scale, row 0/1, octave shift. */
static void voice(const bs_t *b, int deg, int row, int octs, int out[6])
{
    const int key = b->v[P_KEY], band = b->v[P_BAND];
    const scale_t *sc = &kScale[b->v[P_SCALE]];
    const int target = 48 + key + sc->note[deg];
    const int pc = target % 12;
    int rootstr, root;
    if (pc <= 4 || pc >= 9) { rootstr = 0; root = 40 + (pc >= 4 ? pc - 4 : pc + 8); }
    else                    { rootstr = 1; root = 45 + (pc >= 9 ? pc - 9 : pc + 3); }

    int off[6];
    if (band == BAND_TRAD) {
        const int q = quality_at(sc, sc->note[deg]);
        const int third = q == Q_MAJ ? 4 : 3;
        const int fifth = q == Q_DIM ? 6 : 7;
        if (row == 0) {
            if (rootstr == 0) { int t[6] = {0, fifth, 12, third + 12, fifth + 12, 24}; memcpy(off, t, sizeof t); }
            else { int t[6] = {VMUTE, 0, fifth, 12, third + 12, fifth + 12}; memcpy(off, t, sizeof t); }
        } else {
            if (rootstr == 0) { int t[6] = {third, fifth, 12, third + 12, fifth + 12, 24}; memcpy(off, t, sizeof t); }
            else { int t[6] = {third - 12, 0, fifth, third + 12, fifth + 12, 24}; memcpy(off, t, sizeof t); }
        }
    } else {
        int tab, td;
        table_degree(sc, deg, &tab, &td);
        for (int i = 0; i < 6; i++) off[i] = kVoice[VIDX(band)][row][tab][td][rootstr][i];
    }

    for (int i = 0; i < 6; i++) {
        int p;
        if (off[i] == VMUTE) p = -1;
        else if (off[i] == VDRONE5) p = 60 + key + 7;
        else if (off[i] == VDRONE9) p = 60 + key + 14;
        else p = root + off[i];
        if (p >= 0) {
            p += (octs + b->v[P_OCT]) * 12;
            if (p < 0 || p > 127) p = -1;
        }
        out[i] = p;
    }
}

/* The band voicing for a pad note: degree, row and octave from the note, then the six strings. */
static void voice_for_note(bs_t *b, int note)
{
    const int key = b->v[P_KEY];
    const scale_t *sc = &kScale[b->v[P_SCALE]];
    const int oct = note / 12;
    const int rel = (note - key + 120) % 12;
    int deg = 0;                       /* the scale note the pad sends (or the one just below it) */
    for (int i = 0; i < sc->n; i++) if (rel >= sc->note[i]) deg = i;

    int row, octs;
    if (b->v[P_ROW] == ROW_AUTO) {
        if (oct > 5) { row = 1; octs = oct - 6; } else { row = 0; octs = oct - 5; }
    } else if (b->v[P_ROW] == ROW_1) { row = 0; octs = oct - 5; }
    else { row = 1; octs = oct - 6; }

    voice(b, deg, row, octs, b->chord);
}

/* What a step can pick, low to high: the band voicing when BANDS is on, otherwise your held notes.
 * `slot` is the string that gets damped when this note is plucked again. */
static int sources(const bs_t *b, src_t *out, int max)
{
    int n = 0;
    if (b->v[P_BANDS]) {
        for (int i = 0; i < 6 && n < max; i++) {
            if (b->chord[i] < 0) continue;
            out[n].pitch = b->chord[i]; out[n].vel = b->chord_vel; out[n].ch = b->chord_ch;
            out[n].src = b->chord_note; out[n].slot = i; n++;
        }
    } else {
        for (int i = 0; i < b->nheld && n < max; i++) {
            out[n].pitch = b->held_note[i]; out[n].vel = b->held_vel[i]; out[n].ch = b->held_ch[i];
            out[n].src = b->held_note[i]; out[n].slot = 0; n++;
        }
    }
    for (int i = 1; i < n; i++) {                 /* insertion sort, low to high */
        src_t t = out[i]; int j = i - 1;
        while (j >= 0 && out[j].pitch > t.pitch) { out[j + 1] = out[j]; --j; }
        out[j + 1] = t;
    }
    if (!b->v[P_BANDS]) for (int i = 0; i < n; i++) out[i].slot = i;   /* one voice per rank */
    return n;
}

/* ---- event queue ------------------------------------------------------------ */

static ev_t *q_alloc(bs_t *b)
{
    for (int i = 0; i < NQ; i++) if (b->q[i].kind == 0) return &b->q[i];
    return NULL;
}

static void q_purge_pending_on(bs_t *b)
{
    for (int i = 0; i < NQ; i++) if (b->q[i].kind == 1) b->q[i].kind = 0;
}

static uint32_t rnd(bs_t *b)
{
    uint32_t x = b->rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return b->rng = x;
}

/* signed jitter in [-1, 1] */
static float jit(bs_t *b) { return ((float)(rnd(b) & 0xFFFF) / 32767.5f) - 1.0f; }

#define HOLD_MAX_MS 60000          /* failsafe: a hold with a lost note-off ends after a minute */
#define HOLD_TAIL_MS 80            /* notes still pending when the pad is let go */

/* SUST 0 = HOLD: the chord rings for as long as the pad is down. (MUTE stays short.) */
static int is_hold(const bs_t *b) { return b->v[P_SUST] == 0 && !b->v[P_MUTE]; }

static int sust_ms(const bs_t *b)
{
    if (b->v[P_MUTE]) return MUTE_MS;
    return b->v[P_SUST] == 0 ? HOLD_MAX_MS : 200 + b->v[P_SUST] * 98;
}

static void push_note(bs_t *b, int slot, int pitch, int vel, int ch,
                      uint64_t on_at, int sus, int sr, int src, int hold)
{
    ev_t *e = q_alloc(b);
    if (!e) return;
    e->kind = 1; e->due = on_at; e->str = slot; e->pitch = pitch;
    e->vel = clampi(vel, 1, 127); e->ch = ch;
    e->off = on_at + (uint64_t)((float)sus * (float)sr / 1000.0f);
    e->src = src; e->hold = hold;
}

/* The string state a note occupies: with 12-string on each string has a pair, so string i uses
 * slots 2i and 2i+1 and the partner never damps the string it doubles. */
static int nslot(const bs_t *b, int i, int partner)
{
    return (b->v[P_TWELVE] && b->v[P_BANDS]) ? i * 2 + partner : i;
}

/* The second string of a pair: the four low strings double an octave up, the B and top E in unison.
 * It sits a hair behind the main string, because two strings of a pair never strike together. */
static void pair_note(bs_t *b, int slot, int pitch, int vel, int ch, float t_ms,
                      int sus, int sr, int src, int hold)
{
    if (!b->v[P_TWELVE] || !b->v[P_BANDS]) return;
    const int octave = slot <= 3;
    const int p2 = pitch + (octave ? 12 : 0);
    if (p2 > 127) return;
    push_note(b, nslot(b, slot, 1), p2, vel - (octave ? 8 : 4), ch,
              b->now + (uint64_t)((t_ms + 1.5f) * (float)sr / 1000.0f), sus, sr, src, hold);
}

/* One finger across every string: a strum of the band chord, or of your held notes. */
static void strum_all(bs_t *b, int sr)
{
    src_t list[8];
    const int count = sources(b, list, 8);
    if (count < 1) return;

    int up;
    if (b->pedal) up = 1;
    else if (b->v[P_DIR] == DIR_UP) up = 1;
    else if (b->v[P_DIR] == DIR_DOWN) up = 0;
    else { up = b->alt; b->alt = !b->alt; }

    /* a new strum cancels notes of the previous one that have not sounded yet */
    q_purge_pending_on(b);

    const float hum = (float)b->v[P_HUMAN] / 100.0f;
    const int gap = b->v[P_MUTE] ? 6 : b->v[P_STRUM];
    const int sus = sust_ms(b);
    const int hold = is_hold(b);
    float delay_ms = 0.0f;

    for (int step = 0; step < count; step++) {
        const int i = up ? count - 1 - step : step;
        const src_t *s = &list[i];
        float t = delay_ms + hum * jit(b) * 0.5f * (float)gap;
        if (t < 0) t = 0;
        int vel = (b->v[P_VELO] > 0 ? b->v[P_VELO] : s->vel) - step * 2 + (int)(hum * 12.0f * jit(b));
        if (b->v[P_MUTE]) vel = vel * 8 / 10;
        b->last_ch = s->ch;
        push_note(b, nslot(b, s->slot, 0), s->pitch, vel, s->ch,
                  b->now + (uint64_t)(t * (float)sr / 1000.0f), sus, sr, s->src, hold);
        pair_note(b, s->slot, s->pitch, vel, s->ch, t, sus, sr, s->src, hold);
        delay_ms += (float)gap;
    }
}

/* One note, picked: the Guitar Pick step. Returns whether it actually played. */
static int pick_note(bs_t *b, int rank, int sr)
{
    src_t list[8];
    int count = sources(b, list, 8);
    if (b->v[P_STRINGS] < count) count = b->v[P_STRINGS];
    if (rank < 1 || rank > count) return 0;      /* the chord has no such string: a rest */

    const src_t *s = &list[rank - 1];
    const int base_vel = b->v[P_VELO] > 0 ? b->v[P_VELO] : s->vel;
    const float hum = (float)b->v[P_HUMAN] / 100.0f;
    int vel = base_vel - (rank - 1) + (int)(hum * 12.0f * jit(b));
    if (b->v[P_MUTE]) vel = vel * 8 / 10;

    b->last_ch = s->ch;
    push_note(b, nslot(b, s->slot, 0), s->pitch, vel, s->ch, b->now, sust_ms(b), sr, s->src, is_hold(b));
    pair_note(b, s->slot, s->pitch, vel, s->ch, 0.0f, sust_ms(b), sr, s->src, is_hold(b));
    return 1;
}

static void choke(bs_t *b)
{
    b->quant_on = 0;
    q_purge_pending_on(b);
    for (int i = 0; i < NSTR; i++) if (b->s[i].on) b->s[i].off_due = 0;
    b->dip = BEND_CENTRE;
}

/* Emit everything due. Releases live in the string state, not the queue, so a full queue can
 * delay a note-off but never lose it. */
static int drain(bs_t *b, uint8_t out[][3], int lens[], int max_out, int n)
{
    for (int i = 0; i < NSTR && n < max_out; i++) {
        sstate_t *s = &b->s[i];
        if (s->on && s->off_due <= b->now) {
            out[n][0] = (uint8_t)(0x80 | s->ch); out[n][1] = (uint8_t)s->pitch; out[n][2] = 0; lens[n++] = 3;
            s->on = 0;
        }
    }
    for (int i = 0; i < NQ && n < max_out; i++) {
        ev_t *e = &b->q[i];
        if (e->kind == 0 || e->due > b->now) continue;
        if (e->kind == 1) {
            sstate_t *s = &b->s[e->str];
            if (s->on) {                       /* damp the string being re-struck, then pluck */
                if (n + 2 > max_out) break;
                out[n][0] = (uint8_t)(0x80 | s->ch); out[n][1] = (uint8_t)s->pitch; out[n][2] = 0; lens[n++] = 3;
            }
            out[n][0] = (uint8_t)(0x90 | e->ch); out[n][1] = (uint8_t)e->pitch; out[n][2] = (uint8_t)e->vel; lens[n++] = 3;
            s->on = 1; s->pitch = e->pitch; s->ch = e->ch; s->off_due = e->off; s->src = e->src; s->hold = e->hold;
            e->kind = 0;
        }
    }
    return n;
}

/* The step dive recovering to centre, every 10 ms. */
static void dip_step(bs_t *b, int sr)
{
    if (b->dip >= BEND_CENTRE) return;
    uint64_t step = (uint64_t)sr / 100;
    if (step == 0) step = 1;            /* never stall this loop on an absurd sample rate */
    while (b->dip < BEND_CENTRE && b->dip_next <= b->now) {
        /* Units per 10 ms. A full-range dive takes 13.5 s at 0, ~0.31 s at 50 and 0.08 s at
         * 100, so the top end can resolve between 1/8 notes; the old top end needed 0.4 s and
         * therefore never came back inside a fast step. */
        const int g = b->v[P_GLIDE];
        const int rate = 6 + (g * g * 1018) / 10000;
        b->dip = b->dip + rate >= BEND_CENTRE ? BEND_CENTRE : b->dip + rate;
        b->dip_next += step;
    }
}

/* ---- the tremolo arm (Tremarm) ---------------------------------------------- */

static inline float fast_sin(float cycles) { return sinf(6.2831853f * cycles); }

/* Everything the arm contributes to the bend, in semitones. */
static void trem_step(bs_t *b, int frames, int sr)
{
    const float fr = (float)frames;
    const int *v = b->v;

    /* pressure: whichever is larger, channel pressure or the latest pad; only while a note is down */
    float raw = b->chan_pressure;
    if (b->nheld > 0 && b->pat_any > raw) raw = b->pat_any;
    if (b->nheld == 0) raw = 0.0f;
    float pe = raw * (1.0f + 4.0f * v[P_SENS] * 0.01f);          /* pads rarely reach full scale */
    if (pe > 1.0f) pe = 1.0f;
    {
        const float tau = pe > b->press_s ? 0.010f : 0.150f;      /* quick to press, slower to let go */
        b->press_s += (pe - b->press_s) * (1.0f - expf(-fr / (tau * (float)sr)));
        if (pe == 0.0f && b->press_s < 0.002f) b->press_s = 0.0f; /* land on exactly 0, not a step short */
    }
    const float press_dive_semis = (float)v[P_PDIVE] * b->press_s;   /* not the step dive */

    /* the arm knob: +-100 is +-A.RNG semitones. With SNAP on it springs back to 0 once it has sat
     * still for HOLD; the module cannot sense a finger leaving a knob, so "stopped moving" is the
     * closest honest signal. */
    if (v[P_SNAP] <= 0) {
        b->arm_pos = (float)v[P_ARM];
        b->arm_idle = 0.0f;
        b->arm_springing = 0;
    } else {
        b->arm_idle += fr;
        const float hold_s = 0.06f * powf(25.0f, v[P_AHOLD] * 0.01f);            /* 0.06 .. 1.5 s */
        if (b->arm_idle > hold_s * (float)sr && b->arm_pos != 0.0f) {
            b->arm_springing = 1;
            const float tau = 1.2f * powf(0.05f, (float)(v[P_SNAP] - 1) * (1.0f / 99.0f));  /* 1.2 s .. 0.06 s */
            b->arm_pos += (0.0f - b->arm_pos) * (1.0f - expf(-fr / (tau * (float)sr)));
            if (fabsf(b->arm_pos) < 0.2f) { b->arm_pos = 0.0f; b->arm_springing = 0; }
        } else if (b->arm_springing && b->arm_idle <= hold_s * (float)sr) {
            b->arm_springing = 0;                                                 /* grabbed again mid-return */
        }
    }
    const float arm_semis = b->arm_pos * 0.01f * (float)v[P_ARMRNG];

    /* drifting wobble, deeper with the mod wheel */
    const float w_rate = 0.2f * powf(30.0f, v[P_W_RATE] * 0.01f);                 /* 0.2 .. 6 Hz */
    const float w_cents = v[P_W_DEPTH] * 0.01f * 60.0f * (1.0f + 2.0f * b->modwheel);
    b->lfo1 += w_rate * fr / (float)sr; if (b->lfo1 >= 1.0f) b->lfo1 -= floorf(b->lfo1);
    b->lfo2 += 0.731f * w_rate * fr / (float)sr; if (b->lfo2 >= 1.0f) b->lfo2 -= floorf(b->lfo2);
    const float wob = (0.6f * fast_sin(b->lfo1) + 0.4f * fast_sin(b->lfo2)) * w_cents * 0.01f;

    /* auto dip: there and back on every new note, like tapping the arm */
    float aoff = 0.0f;
    if (b->auto_on) {
        const float auto_T = 0.1f * powf(30.0f, v[P_ATIME] * 0.01f);              /* 0.1 .. 3 s */
        const float u = b->auto_t / (2.0f * auto_T * (float)sr);
        if (u >= 1.0f) b->auto_on = 0;
        else aoff = (float)v[P_AUTO] * fast_sin(0.5f * u);
        b->auto_t += fr;
    }

    const float target = press_dive_semis + arm_semis + wob + aoff;
    b->sm_semis += (target - b->sm_semis) * (1.0f - expf(-0.004f * fr));          /* ~6 ms smoothing */
    b->sm_semis = clampf(b->sm_semis, -RANGE_SEMIS, RANGE_SEMIS);
}

/* One bend stream: the step dive plus the arm, so the two never fight over the pitch wheel. */
static int emit_bend(bs_t *b, uint8_t out[][3], int lens[], int max_out, int n)
{
    if (n >= max_out) return n;
    const float dip_semis = ((float)b->dip - (float)BEND_CENTRE) * (RANGE_SEMIS / 8191.0f);
    const float arm_semis = b->v[P_TREM] ? b->sm_semis : 0.0f;
    const float total = clampf(dip_semis + arm_semis, -RANGE_SEMIS, RANGE_SEMIS);
    int bend = clampi(BEND_CENTRE + (int)lrintf(total * (8191.0f / RANGE_SEMIS)), 0, BEND_MAX);

    if (b->since_send < 1000) b->since_send++;
    if (bend != b->last_bend && (b->since_send >= 2 || bend == BEND_CENTRE)) {   /* centre always lands */
        out[n][0] = (uint8_t)(0xE0 | (b->last_ch & 0x0F));
        out[n][1] = (uint8_t)(bend & 0x7F);
        out[n][2] = (uint8_t)((bend >> 7) & 0x7F);
        lens[n] = 3;
        b->last_bend = bend;
        b->since_send = 0;
        return n + 1;
    }
    return n;
}

/* ---- the pattern ------------------------------------------------------------ */

/* One step: 0 strums the chord, 1..6 picks that string. */
static void fire_step(bs_t *b, int sr)
{
    b->pending = 0;
    const int length = b->v[P_LENGTH] > 0 ? b->v[P_LENGTH] : 1;
    const int choice = b->v[P_STEP1 + b->position];
    b->position = (b->position + 1) % length;

    /* A step of 0 is the whole chord strummed; with CHORD off it is a rest instead, so the
     * pattern only ever picks and never flams the full chord on the first step or a loop. */
    int sounds;
    if (choice == 0) { sounds = b->v[P_CHORD]; if (sounds) strum_all(b, sr); }
    else sounds = pick_note(b, choice, sr);

    /* The dive rides a step that actually plays, so a rest cannot bend notes still ringing
     * from the step before. 100 = the whole bend range (it used to be 49 %, which on a synth
     * with a 2-semitone range put the deepest dive under a semitone). */
    if (sounds && b->v[P_DIVE] > 0) {
        b->dip = BEND_CENTRE - b->v[P_DIVE] * 81;
        b->dip_next = b->now + (uint64_t)sr / 100;
    }
}

/* Steps per beat: 1/4 = one step a beat, 1/8 = two, 1/16 = four. */
static int div_mult(const bs_t *b) { return 1 << clampi(b->v[P_DIV], 0, 2); }

static double step_samples(const bs_t *b, int sr)
{
    return (double)sr * 60.0 / ((double)b->v[P_BPM] * (double)div_mult(b));
}

/* ---- notes in --------------------------------------------------------------- */

static void hold_add(bs_t *b, int note, int vel, int ch)
{
    for (int i = 0; i < b->nheld; i++) if (b->held_note[i] == note) return;
    if (b->nheld < MAX_HELD) {
        b->held_note[b->nheld] = note; b->held_vel[b->nheld] = vel; b->held_ch[b->nheld] = ch;
        b->nheld++;
    }
}

static void hold_remove(bs_t *b, int note)
{
    for (int i = 0; i < b->nheld; i++)
        if (b->held_note[i] == note) {
            b->held_note[i] = b->held_note[b->nheld - 1];
            b->held_vel[i] = b->held_vel[b->nheld - 1];
            b->held_ch[i] = b->held_ch[b->nheld - 1];
            b->nheld--;
            return;
        }
}

static void hold_clear(bs_t *b) { b->nheld = 0; }

/* Put a chord in place now: voice it, start the arm's auto dip, and strum it when the pattern
 * is off (Bandstrum). `first` means no pad was held before this chord. */
static void apply_chord(bs_t *b, int note, int vel, int ch, int first, int sr)
{
    b->chord_note = note; b->chord_vel = vel; b->chord_ch = ch;
    b->last_ch = ch;
    if (b->v[P_BANDS]) voice_for_note(b, note);
    if (b->v[P_TREM] && b->v[P_AUTO] != 0) { b->auto_t = 0.0f; b->auto_on = 1; }

    if (b->v[P_PATTERN]) {
        /* A fresh chord starts the pattern at step 1; a chord change joins on the running pulse.
         * In Free mode the step fires now; in Clock mode the next clock quantum fires it. */
        if (first) { b->position = 0; if (!b->v[P_SYNC]) b->pending = 1; }
    } else if (b->v[P_BANDS]) {
        strum_all(b, sr);                    /* Bandstrum: a pad is a strum */
    }
}

/* ---- chord in: when a new chord takes over ---------------------------------- */

/* The grid CHORD IN picks: a 4/4 bar, then 1/2, 1/4, 1/8 and 1/16 of it. */
static uint64_t quant_samples(const bs_t *b, int sr)
{
    const int q = clampi(b->v[P_QUANT], 1, 5);
    double s = (double)sr * 240.0 / (double)b->v[P_BPM] / (double)(1 << (q - 1));
    if (s < 1.0) s = 1.0;
    return (uint64_t)(s + 0.5);
}

/* The same grid in MIDI clocks: 24 to a beat, so 96 to the bar. */
static int quant_clocks(const bs_t *b)
{
    return 96 >> (clampi(b->v[P_QUANT], 1, 5) - 1);
}

static void land_chord(bs_t *b)
{
    if (!b->quant_on) return;
    b->quant_on = 0;
    b->quant_wait = 0;
    apply_chord(b, b->quant_note, b->quant_vel, b->quant_ch, b->quant_first, b->sr);
}

/* A pad that changes the chord while CHORD IN is on keeps the old chord sounding; the new one takes
 * over on the next grid line, so a chord never lands half way through a strum or a bar. */
static void quant_schedule(bs_t *b, int note, int vel, int ch, int first, int sr)
{
    b->quant_first = b->quant_on ? (b->quant_first | first) : first;
    b->quant_on = 1;
    b->quant_note = note; b->quant_vel = vel; b->quant_ch = ch;

    if (b->v[P_SYNC]) {
        const int qc = quant_clocks(b);
        b->quant_wait = qc - (b->beat_clocks % qc);
        if (b->quant_wait <= 0) b->quant_wait = qc;
    } else {
        const uint64_t qs = quant_samples(b, sr);
        b->quant_at = b->now + (qs - b->now % qs);
    }
}

static void on_note(bs_t *b, int note, int vel, int ch, int sr)
{
    if (note == 36) { choke(b); hold_clear(b); b->pending = 0; b->position = 0; return; }

    const int was_empty = b->nheld == 0;
    hold_add(b, note, vel, ch);
    b->chord_ch = ch; b->last_ch = ch;

    /* CHORD IN is about the band chord itself; with BANDS off the pads are picked directly, so
     * there is nothing to hold back. */
    if (b->v[P_QUANT] && b->v[P_BANDS]) quant_schedule(b, note, vel, ch, was_empty, sr > 0 ? sr : b->sr);
    else apply_chord(b, note, vel, ch, was_empty, sr);
}

/* A pad is let go: in HOLD mode its notes stop now; any still waiting to sound stop soon after. */
static void release_note(bs_t *b, int note, int sr)
{
    hold_remove(b, note);
    if (b->quant_note == note) b->quant_on = 0;      /* the pad that was waiting went away */
    for (int i = 0; i < NSTR; i++)
        if (b->s[i].on && b->s[i].hold && b->s[i].src == note) b->s[i].off_due = b->now;
    for (int i = 0; i < NQ; i++)
        if (b->q[i].kind == 1 && b->q[i].hold && b->q[i].src == note)
            b->q[i].off = b->q[i].due + (uint64_t)(HOLD_TAIL_MS * sr / 1000);
    if (!b->nheld) {
        b->pending = 0; b->position = 0;
        b->pat_any = 0.0f; b->chan_pressure = 0.0f;   /* pressure only counts while a note is down */
    }
}

/* ---- parameters, state ------------------------------------------------------ */

static void apply_band(bs_t *b, int band)
{
    const bdef_t *d = &kBandDef[band];
    b->v[P_STRUM] = d->strum; b->v[P_SUST] = d->sust; b->v[P_VELO] = d->velo;
    b->v[P_DIVE] = d->dive; b->v[P_GLIDE] = d->glide;
}

static void apply_preset(bs_t *b, int idx)
{
    if (idx < 0 || idx >= NPRESETS) return;
    b->v[P_PRESET] = idx;
    if (idx == 0) return;              /* Custom leaves the edited pattern alone. */
    b->v[P_LENGTH] = kPreset[idx].length;
    for (int i = 0; i < 8; i++) b->v[P_STEP1 + i] = kPreset[idx].steps[i];
    b->position = 0;
}

static void apply_tpreset(bs_t *b, int idx)
{
    idx = clampi(idx, 0, NTPRESETS - 1);
    static const int keys[] = {P_ARMRNG, P_SNAP, P_AHOLD, P_PDIVE, P_SENS, P_AUTO, P_ATIME, P_W_DEPTH, P_W_RATE};
    for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) b->v[keys[i]] = kP[keys[i]].def;
    for (int j = 0; kTPreset[idx].kv[j].k >= 0; j++) {
        const int k = kTPreset[idx].kv[j].k;
        b->v[k] = clampi(kTPreset[idx].kv[j].v, kP[k].mn, kP[k].mx);
    }
    b->v[P_TPRESET] = idx;
    if (b->v[P_SNAP] <= 0) b->arm_pos = (float)b->v[P_ARM];
    b->arm_idle = 0.0f;
}

/* ARM. With SNAP off it is an absolute control that automation, macros and LFOs can drive. With
 * SNAP on it is a spring-loaded knob: the spring moves only the SOUND (arm_pos); the value reported
 * back through get_param is always the last value the host wrote. Each write is applied as how far
 * it moved from the previous one, so a fresh touch after the spring has brought the arm home moves
 * from 0 instead of jumping to wherever the knob was left. */
static void arm_set(bs_t *b, int x)
{
    const int prev = b->host_arm;
    b->host_arm = x;
    b->v[P_ARM] = x;
    if (b->v[P_SNAP] <= 0) {
        b->arm_pos = (float)x;
        b->arm_idle = 0.0f;
        return;
    }
    int delta = x - prev;
    const float before = b->arm_pos;
    if (delta == 0 && (x >= 100 || x <= -100)) delta = x > 0 ? 2 : -2;     /* turning against the end */
    if (delta != 0) {
        b->arm_pos = clampf(b->arm_pos + (float)delta, -100.0f, 100.0f);
        if (b->arm_pos != before) b->arm_idle = 0.0f;                      /* it really moved */
    }
}

static void bp_reset(bs_t *b)
{
    memset(b, 0, sizeof *b);
    for (int i = 0; i < NPARAMS; i++) b->v[i] = kP[i].def;
    for (int i = 0; i < 6; i++) b->chord[i] = -1;
    b->rng = 0x1234567u; b->sr = 44100;
    b->dip = BEND_CENTRE; b->last_bend = BEND_CENTRE; b->since_send = 99;
    b->host_arm = b->v[P_ARM]; b->arm_pos = (float)b->v[P_ARM];
    b->lfo2 = 0.33f;
    apply_band(b, BAND_CURE);
}

static int json_int(const char *json, const char *key, int *out)
{
    char pat[48];
    snprintf(pat, sizeof pat, "\"%s\":", key);
    const char *q = strstr(json, pat);
    if (!q) return -1;
    q += strlen(pat);
    while (*q == ' ') q++;
    *out = atoi(q);
    return 0;
}

static void bp_set(bs_t *b, const char *key, const char *val)
{
    if (!b || !key || !val) return;
    const char *colon = strrchr(key, ':');
    if (colon) key = colon + 1;

    if (!strcmp(key, "state")) {
        /* Restore exactly what was saved: no band defaults, no preset rewrite. */
        int x;
        for (int i = 0; i < NPARAMS; i++)
            if (json_int(val, kP[i].key, &x) == 0) b->v[i] = clampi(x, kP[i].mn, kP[i].mx);
        b->host_arm = b->v[P_ARM];
        b->arm_pos = b->v[P_SNAP] > 0 ? 0.0f : (float)b->v[P_ARM];   /* a spring arm rests at 0 after a load */
        b->arm_idle = 0.0f;
        return;
    }

    const int i = pindex(key);
    if (i < 0) return;
    int x;
    if (kP[i].type == 1) { x = enum_find(&kP[i], val); if (x < 0) x = atoi(val); }
    else x = atoi(val);
    x = clampi(x, kP[i].mn, kP[i].mx);

    if (i == P_ARM) { arm_set(b, x); return; }
    if (i == P_BAND) {
        if (x == b->v[P_BAND]) return;
        b->v[P_BAND] = x;
        apply_band(b, x);
        return;
    }

    const int was = b->v[i];
    b->v[i] = x;
    if (i == P_PRESET) apply_preset(b, x);
    else if (i == P_TPRESET) apply_tpreset(b, x);
    else if (i >= P_STEP1 && i < P_STEPN) b->v[P_PRESET] = 0;   /* hand edited: no longer the preset */
    else if (i == P_LENGTH) b->position %= b->v[P_LENGTH];
    else if (i == P_DIV) b->clocks = 0;
    else if (i == P_SYNC) {
        b->clocks = 0; b->pending = 0; b->samples_left = 0;
        if (b->quant_on) land_chord(b);                /* the grid changed under it */
    }
    else if (i == P_QUANT) {
        if (x == 0 && b->quant_on) land_chord(b);      /* OFF: play the waiting chord now */
    }
    else if (i == P_TWELVE) {
        /* The string slots move over: let what is ringing stop cleanly and start again. */
        q_purge_pending_on(b);
        for (int k = 0; k < NSTR; k++) if (b->s[k].on) b->s[k].off_due = 0;
    }
    else if (i == P_BANDS) {
        /* Switching the chord engine on mid-hold revoices the pad that is down. */
        if (x != 0 && was == 0 && b->nheld) voice_for_note(b, b->chord_note);
        b->quant_on = 0;                              /* no waiting chord without the engine */
        b->pending = 0; b->position = 0;
    } else if (i == P_PATTERN) {
        b->pending = 0; b->position = 0;
        if (x != 0 && b->nheld && !b->v[P_SYNC]) b->pending = 1;        /* join the grid straight away */
    } else if (i == P_TREM) {
        if (x == 0) { b->sm_semis = 0.0f; b->auto_on = 0; b->press_s = 0.0f; }   /* no stray bend */
    }
}

static int build_state(const bs_t *b, char *buf, int len)
{
    int n = 0;
    int r = snprintf(buf, (size_t)len, "{\"bp\":1,\"build\":\"" BP_VERSION "\"");
    if (r < 0 || r >= len) return -1;
    n = r;
    for (int i = 0; i < NPARAMS; i++) {
        r = snprintf(buf + n, (size_t)(len - n), ",\"%s\":%d", kP[i].key, b->v[i]);
        if (r < 0 || r >= len - n) return -1;
        n += r;
        if (n >= len - 2) return -1;
    }
    if (n + 1 >= len) return -1;
    buf[n++] = '}';
    buf[n] = '\0';
    return n;
}

static int bp_get(bs_t *b, const char *key, char *buf, int buf_len)
{
    if (!b || !key || !buf || buf_len <= 1) return -1;
    const char *colon = strrchr(key, ':');
    if (colon) key = colon + 1;
    if (!strcmp(key, "name")) return snprintf(buf, (size_t)buf_len, "Bandpick");
    if (!strcmp(key, "state")) return build_state(b, buf, buf_len);
    const int i = pindex(key);
    if (i < 0) return -1;
    if (kP[i].type == 1 || i == P_TPRESET)
        return enum_name(&kP[i], clampi(b->v[i], kP[i].mn, kP[i].mx), buf, buf_len);
    return snprintf(buf, (size_t)buf_len, "%d", b->v[i]);
}

/* ---- MIDI in / tick --------------------------------------------------------- */

static int bp_midi(bs_t *b, const uint8_t *in, int len, uint8_t out[][3], int lens[], int max_out, int sr)
{
    if (len < 1 || max_out < 1) return 0;
    if (sr > 0) b->sr = sr;
    const int st = in[0] & 0xF0, ch = in[0] & 0x0F;
    const int pass_notes = !b->v[P_BANDS] && !b->v[P_PATTERN];   /* nothing is generated: play them */
    int n = 0;

    if (st == 0x90 && len >= 3 && in[2] > 0) {
        on_note(b, in[1], in[2], ch, sr);
        if (pass_notes) { memset(out[0], 0, 3); memcpy(out[0], in, (size_t)len); lens[0] = len; n = 1; }
    } else if (st == 0x80 || st == 0x90) {
        if (len >= 2) release_note(b, in[1], sr);
        if (pass_notes) { memset(out[0], 0, 3); memcpy(out[0], in, (size_t)len); lens[0] = len; n = 1; }
    } else if (st == 0xB0 && len >= 3 && in[1] == 64) {
        b->pedal = in[2] > 63;
    } else if (st == 0xB0 && len >= 3 && (in[1] == 1)) {
        b->modwheel = in[2] / 127.0f;
        memset(out[0], 0, 3); memcpy(out[0], in, (size_t)len); lens[0] = len; n = 1;
    } else if (st == 0xB0 && len >= 3 && (in[1] == 120 || in[1] == 123)) {
        choke(b); hold_clear(b); b->pending = 0; b->position = 0;
        memset(out[0], 0, 3); memcpy(out[0], in, (size_t)len); lens[0] = len; n = 1;
    } else if ((st == 0xA0 && len >= 3) || (st == 0xD0 && len >= 2)) {
        /* pad pressure drives the arm; EAT keeps it from the synth so nothing dives twice */
        if (b->v[P_TREM]) {
            if (st == 0xA0) b->pat_any = in[2] / 127.0f;
            else b->chan_pressure = in[1] / 127.0f;
        }
        const int eat = b->v[P_TREM] && b->v[P_AT_THRU] == 0;
        if (!eat) { memset(out[0], 0, 3); memcpy(out[0], in, (size_t)len); lens[0] = len; n = 1; }
    } else if (len <= 3) {
        memset(out[0], 0, 3); memcpy(out[0], in, (size_t)len); lens[0] = len; n = 1;
    }

    /* Remember transport even in Free mode, so enabling/restoring Clock can join a transport that
     * already sent Start. A freshly loaded FX can miss Start entirely; its first clock joins. */
    if (in[0] == 0xFA || in[0] == 0xFB) b->transport = 1;
    else if (in[0] == 0xFC) b->transport = -1;
    else if (in[0] == 0xF8 && b->transport == 0) b->transport = 1;

    if (b->v[P_SYNC]) {
        if (in[0] == 0xFA) {
            b->clocks = 0; b->beat_clocks = 0; b->position = 0;
            if (b->quant_on) land_chord(b);           /* a bar starts here: the chord lands */
            b->pending = b->nheld > 0;
        } else if (in[0] == 0xFC) {
            b->pending = 0;
            b->beat_clocks = 0;
            for (int i = 0; i < NSTR; i++) if (b->s[i].on) b->s[i].off_due = 0;
        } else if (in[0] == 0xF8 && b->transport == 1) {
            b->beat_clocks = (b->beat_clocks + 1) % 96;
            if (b->quant_on && b->quant_wait > 0 && --b->quant_wait == 0) land_chord(b);
            const int ppqn = 24 / div_mult(b);
            if (++b->clocks >= ppqn) { b->clocks = 0; if (b->nheld) b->pending = 1; }
        }
    }
    return drain(b, out, lens, max_out, n);
}

static int bp_tick(bs_t *b, int frames, int sr, uint8_t out[][3], int lens[], int max_out)
{
    if (sr > 0) b->sr = sr;
    b->now += (uint64_t)(frames > 0 ? frames : 0);
    dip_step(b, sr);
    if (b->v[P_TREM]) trem_step(b, frames > 0 ? frames : 0, sr);
    int n = emit_bend(b, out, lens, max_out, 0);
    n = drain(b, out, lens, max_out, n);

    /* Free mode: a chord waiting on the CHORD IN grid takes over here. */
    if (b->quant_on && !b->v[P_SYNC] && b->now >= b->quant_at) {
        land_chord(b);
        n = drain(b, out, lens, max_out, n);
    }

    if (!b->nheld || !b->v[P_PATTERN]) return n;
    src_t any[8];
    if (!sources(b, any, 8)) return n;

    if (b->v[P_SYNC]) {
        if (b->transport == 1 && b->pending) {
            fire_step(b, sr);
            n = drain(b, out, lens, max_out, n);
        }
    } else {
        b->samples_left -= (double)(frames > 0 ? frames : 0);
        if (b->samples_left <= 0) b->pending = 1;
        if (b->pending && n < max_out) {
            fire_step(b, sr);
            b->samples_left += step_samples(b, sr);
            n = drain(b, out, lens, max_out, n);
        }
    }
    return n;
}

/* =========================================================================== */
/* glue: the only part that touches Schwung's MIDI FX API                      */
/* =========================================================================== */

#include "host/plugin_api_v1.h"
#include "host/midi_fx_api_v1.h"

static const host_api_v1_t *g_host;

typedef struct { bs_t b; int sr; float last_at; } inst_t;

static void *fx_create(const char *module_dir, const char *config_json)
{
    (void)module_dir; (void)config_json;
    inst_t *i = (inst_t *)calloc(1, sizeof *i);
    if (!i) return NULL;
    bp_reset(&i->b);
    i->sr = (g_host && g_host->sample_rate > 0) ? g_host->sample_rate : 44100;
    i->last_at = -1.0f;
    return i;
}

static void fx_destroy(void *p) { free(p); }

/* Pad pressure -> the audio FX's PRESS knob, over the host's modulation bus. */
static void forward_pressure(inst_t *i, float press)
{
    const int dest = i->b.v[P_ATFX];
    if (dest == 0) return;
    if (fabsf(press - i->last_at) < 0.004f) return;
    i->last_at = press;
    if (!g_host || !g_host->mod_emit_value) return;
    g_host->mod_emit_value(g_host->mod_host_ctx, "bandpick_at", dest == 1 ? "fx1" : "fx2",
                           "press", press, 1.0f, 0.0f, 0, 1);
}

static int fx_process_midi(void *p, const uint8_t *in, int len, uint8_t out[][3], int lens[], int max_out)
{
    inst_t *i = (inst_t *)p;
    if (!i || !in) return 0;
    if (len >= 1) {
        const int st = in[0] & 0xF0;
        if (st == 0xD0 && len >= 2) forward_pressure(i, (float)in[1] / 127.0f);
        else if (st == 0xA0 && len >= 3) forward_pressure(i, (float)in[2] / 127.0f);
    }
    return bp_midi(&i->b, in, len, out, lens, max_out, i->sr);
}

static int fx_tick(void *p, int frames, int sample_rate, uint8_t out[][3], int lens[], int max_out)
{
    inst_t *i = (inst_t *)p;
    if (!i) return 0;
    if (sample_rate > 0) i->sr = sample_rate;
    return bp_tick(&i->b, frames, i->sr, out, lens, max_out);
}

static void fx_set_param(void *p, const char *k, const char *v)
{
    if (!p || !k || !v) return;
    bp_set(&((inst_t *)p)->b, k, v);
    if (strstr(k, "atfx") && !strcmp(v, "OFF") && g_host && g_host->mod_clear_source)
        g_host->mod_clear_source(g_host->mod_host_ctx, "bandpick_at");
}

static int fx_get_param(void *p, const char *k, char *buf, int n)
{
    return p ? bp_get(&((inst_t *)p)->b, k, buf, n) : -1;
}

static midi_fx_api_v1_t g_api;

midi_fx_api_v1_t *move_midi_fx_init(const host_api_v1_t *host)
{
    g_host = host;
    memset(&g_api, 0, sizeof g_api);
    g_api.api_version      = MIDI_FX_API_VERSION;
    g_api.create_instance  = fx_create;
    g_api.destroy_instance = fx_destroy;
    g_api.process_midi     = fx_process_midi;
    g_api.tick             = fx_tick;
    g_api.set_param        = fx_set_param;
    g_api.get_param        = fx_get_param;
    if (host && host->log) host->log("bandpick " BP_VERSION ": loaded");
    return &g_api;
}

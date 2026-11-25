/* Guitar Pick: a Schwung MIDI FX. The ABI below follows midi_fx_api_v1.h. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct host_api_v1;
typedef struct midi_fx_api_v1 {
    uint32_t api_version;
    void *(*create_instance)(const char *, const char *);
    void (*destroy_instance)(void *);
    int (*process_midi)(void *, const uint8_t *, int, uint8_t (*)[3], int *, int);
    int (*tick)(void *, int, int, uint8_t (*)[3], int *, int);
    void (*set_param)(void *, const char *, const char *);
    int (*get_param)(void *, const char *, char *, int);
} midi_fx_api_v1_t;

enum { MAX_NOTES = 32, STEPS = 8 };
typedef struct {
    uint8_t note, channel, velocity;
    int used, held, sounding, release;
} Note;
typedef struct {
    Note notes[MAX_NOTES];
    int steps[STEPS], length, bpm, division, clock_sync;
    int voices, preset;
    /* -1: explicit Stop, 0: transport not yet observed, 1: running. */
    int position, transport, clocks, pending;
    double samples_left;
} Picker;

static int held_count(const Picker *p) {
    int count = 0;
    for (int i = 0; i < MAX_NOTES; ++i) count += p->notes[i].held;
    return count;
}

static int emit(uint8_t out[][3], int lens[], int max, int n,
                uint8_t status, uint8_t note, uint8_t velocity) {
    if (n >= max) return n;
    out[n][0] = status; out[n][1] = note; out[n][2] = velocity;
    lens[n] = 3;
    return n + 1;
}

/* Flush deferred releases before any new note-ons. Never forget an off just
 * because the host's output buffer was full. */
static int flush(Picker *p, uint8_t out[][3], int lens[], int max, int n) {
    for (int i = 0; i < MAX_NOTES && n < max; ++i) {
        Note *v = &p->notes[i];
        if (!v->used || !v->release) continue;
        if (v->sounding) {
            n = emit(out, lens, max, n, (uint8_t)(0x80 | v->channel), v->note, 0);
            v->sounding = 0;
        }
        v->release = 0;
        if (!v->held) v->used = 0;
    }
    return n;
}

static int pending_releases(const Picker *p) {
    for (int i = 0; i < MAX_NOTES; ++i)
        if (p->notes[i].used && p->notes[i].release) return 1;
    return 0;
}

/* Held notes sorted low to high; equal pitches sort by MIDI channel. */
static int ordered_notes(Picker *p, Note *order[MAX_NOTES]) {
    int count = 0;
    for (int i = 0; i < MAX_NOTES; ++i) {
        Note *v = &p->notes[i];
        if (!v->held) continue;
        int j = count++;
        while (j > 0 && (order[j - 1]->note > v->note ||
               (order[j - 1]->note == v->note && order[j - 1]->channel > v->channel))) {
            order[j] = order[j - 1];
            --j;
        }
        order[j] = v;
    }
    return count;
}

/* Step 1 is the lowest held pitch. Only the lowest `voices` chord notes are
 * read; a step asking for a voice the chord does not have is a rest, so a
 * short chord never re-picks (and cuts) a note it is still ringing. */
static Note *ranked_note(Picker *p, int rank) {
    if (rank < 1) return NULL;
    Note *order[MAX_NOTES];
    int available = ordered_notes(p, order);
    if (p->voices > 0 && p->voices < available) available = p->voices;
    if (rank > available) return NULL;
    return order[rank - 1];
}

/* Factory picking patterns. Step values are voice numbers (1 = lowest held
 * note), so every pattern follows the shape of the chord being fed in.
 * Index 0 is Custom and keeps whatever the player has dialled in. */
typedef struct {
    const char *name;
    int length;
    int steps[STEPS];
} Preset;

static const Preset presets[] = {
    {"Custom", 0, {0}},
    {"Up", 4, {1, 2, 3, 4}},
    {"Down", 4, {4, 3, 2, 1}},
    {"Alt", 4, {1, 3, 2, 4}},
    {"Travis", 8, {1, 3, 2, 4, 1, 4, 2, 3}},
    {"Gallop", 6, {1, 1, 2, 1, 1, 3}},
    {"Pedal", 6, {1, 2, 1, 3, 1, 4}},
    {"Cascade", 6, {1, 2, 3, 4, 3, 2}},
    {"Sweep", 8, {1, 2, 3, 4, 4, 3, 2, 1}},
    {"Skip", 4, {1, 4, 2, 3}},
    {"Tremolo", 6, {1, 2, 1, 2, 1, 2}},
};
#define PRESET_COUNT ((int)(sizeof(presets) / sizeof(presets[0])))

static void apply_preset(Picker *p, int index) {
    if (index < 0 || index >= PRESET_COUNT) return;
    p->preset = index;
    if (index == 0) return; /* Custom leaves the edited pattern alone. */
    p->length = presets[index].length;
    memcpy(p->steps, presets[index].steps, sizeof(p->steps));
    p->position = 0;
}

static int play_step(Picker *p, uint8_t out[][3], int lens[], int max, int n) {
    int choice = p->steps[p->position];
    Note *v = choice ? ranked_note(p, choice) : NULL;
    int needed = v ? (v->sounding ? 2 : 1) : 0;
    if (max - n < needed) return n; /* Retry the same step on the next tick. */
    if (v) {
        if (v->sounding)
            n = emit(out, lens, max, n, (uint8_t)(0x80 | v->channel), v->note, 0);
        n = emit(out, lens, max, n, (uint8_t)(0x90 | v->channel), v->note, v->velocity);
        v->sounding = 1;
    }
    p->position = (p->position + 1) % p->length;
    p->pending = 0;
    return n;
}

static void *create_instance(const char *dir, const char *config) {
    (void)dir; (void)config;
    Picker *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    const int defaults[STEPS] = {1, 3, 2, 3, 1, 3, 2, 3};
    memcpy(p->steps, defaults, sizeof(defaults));
    p->length = 8; p->bpm = 120; p->division = 2; p->voices = 6;
    return p;
}

static void destroy_instance(void *instance) { free(instance); }

static int process_midi(void *instance, const uint8_t *in, int len,
                        uint8_t out[][3], int lens[], int max) {
    Picker *p = instance;
    if (!p || !in || len < 1 || len > 3 || max < 0) return 0;
    uint8_t type = in[0] & 0xf0, ch = in[0] & 0x0f;
    if ((type == 0x90 || type == 0x80) && len >= 3 && in[1] < 128) {
        int on = type == 0x90 && in[2] != 0;
        int was_empty = held_count(p) == 0;
        Note *found = NULL, *free_slot = NULL;
        for (int i = 0; i < MAX_NOTES; ++i) {
            Note *v = &p->notes[i];
            if (v->used && v->note == in[1] && v->channel == ch) found = v;
            if (!v->used && !free_slot) free_slot = v;
        }
        if (on) {
            Note *v = found ? found : free_slot;
            if (v) {
                if (!v->used) { memset(v, 0, sizeof(*v)); v->used = 1; v->note = in[1]; v->channel = ch; }
                v->held = 1; v->velocity = in[2];
                if (was_empty) p->position = 0; /* restart the pattern, keep the pulse running */
            }
        } else if (found && found->held) {
            found->held = 0;
            if (found->sounding) found->release = 1;
            else { found->used = 0; found->release = 0; }
            if (held_count(p) == 0) { p->position = 0; p->pending = 0; }
        }
        return flush(p, out, lens, max, 0);
    }
    if (type == 0xb0 && len >= 3 && (in[1] == 120 || in[1] == 123)) {
        /* Forward channel panic and clear exactly that channel's state. */
        if (max < 1) return 0;
        for (int i = 0; i < MAX_NOTES; ++i)
            if (p->notes[i].used && p->notes[i].channel == ch) memset(&p->notes[i], 0, sizeof(Note));
        if (!held_count(p)) { p->position = 0; p->pending = 0; p->samples_left = 0; }
    }
    /* Remember transport even in Free mode, so enabling/restoring Clock can
     * join a transport that already sent Start. A freshly loaded FX can miss
     * Start entirely; its first clock joins unless an explicit Stop was seen. */
    if (in[0] == 0xfa || in[0] == 0xfb) p->transport = 1;
    else if (in[0] == 0xfc) p->transport = -1;
    else if (in[0] == 0xf8 && p->transport == 0) p->transport = 1;

    if (p->clock_sync) {
        if (in[0] == 0xfa) { p->clocks = 0; p->position = 0; p->pending = held_count(p) > 0; }
        else if (in[0] == 0xfc) {
            p->pending = 0;
            for (int i = 0; i < MAX_NOTES; ++i)
                if (p->notes[i].sounding) p->notes[i].release = 1;
        } else if (in[0] == 0xf8 && p->transport == 1) {
            if (++p->clocks >= 24 / p->division) { p->clocks = 0; if (held_count(p)) p->pending = 1; }
        }
    }
    if (max < 1) return 0;
    out[0][0] = in[0]; out[0][1] = len > 1 ? in[1] : 0; out[0][2] = len > 2 ? in[2] : 0;
    lens[0] = len;
    return 1;
}

static int tick(void *instance, int frames, int sample_rate,
                uint8_t out[][3], int lens[], int max) {
    Picker *p = instance;
    if (!p || frames < 0 || sample_rate <= 0 || max < 0) return 0;
    int n = flush(p, out, lens, max, 0);
    if (pending_releases(p) || !held_count(p)) return n;
    if (p->clock_sync) {
        if (p->transport == 1 && p->pending) n = play_step(p, out, lens, max, n);
    } else {
        p->samples_left -= frames;
        if (p->samples_left <= 0) p->pending = 1;
        if (p->pending) {
            n = play_step(p, out, lens, max, n);
            if (!p->pending) p->samples_left += (double)sample_rate * 60.0 / (p->bpm * p->division);
        }
    }
    return n;
}

static int read_int(const char *json, const char *key, int *value) {
    char tag[32];
    snprintf(tag, sizeof(tag), "\"%s\"", key);
    const char *s = strstr(json, tag);
    if (!s || !(s = strchr(s + strlen(tag), ':'))) return 0;
    char *end;
    long n = strtol(s + 1, &end, 10);
    if (end == s + 1 || n < -10000 || n > 10000) return 0;
    *value = (int)n;
    return 1;
}

static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static void set_number(Picker *p, const char *key, int value) {
    if (strcmp(key, "bpm") == 0) p->bpm = clamp(value, 40, 240);
    else if (strcmp(key, "voices") == 0) p->voices = clamp(value, 1, 6);
    else if (strcmp(key, "preset") == 0) apply_preset(p, clamp(value, 0, PRESET_COUNT - 1));
    else if (strcmp(key, "length") == 0) { p->length = clamp(value, 1, 8); p->position %= p->length; }
    else if (strcmp(key, "division") == 0) { if (value == 1 || value == 2 || value == 4) { p->division = value; p->clocks = 0; } }
    else if (strcmp(key, "sync") == 0) {
        p->clock_sync = value != 0; p->clocks = 0; p->pending = 0; p->samples_left = 0;
        for (int i = 0; i < MAX_NOTES; ++i) if (p->notes[i].sounding) p->notes[i].release = 1;
    } else if (strncmp(key, "step", 4) == 0 && key[4] >= '1' && key[4] <= '8' && key[5] == '\0') {
        p->steps[key[4] - '1'] = clamp(value, 0, 6);
        p->preset = 0; /* A hand-edited pattern is no longer the preset. */
    }
}

static void set_param(void *instance, const char *key, const char *value) {
    Picker *p = instance;
    if (!p || !key || !value) return;
    if (strcmp(key, "state") == 0) {
        /* Preset is applied last so saved step values stay authoritative. */
        static const char *keys[] = {"bpm", "length", "division", "sync", "voices", "step1", "step2", "step3", "step4", "step5", "step6", "step7", "step8", "preset"};
        for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
            int n; if (read_int(value, keys[i], &n)) set_number(p, keys[i], n);
        }
    } else if (strcmp(key, "division") == 0) {
        if (strcmp(value, "1/4") == 0) set_number(p, key, 1);
        else if (strcmp(value, "1/8") == 0) set_number(p, key, 2);
        else if (strcmp(value, "1/16") == 0) set_number(p, key, 4);
        else set_number(p, key, atoi(value));
    } else if (strcmp(key, "sync") == 0) {
        if (strcmp(value, "Free") == 0) set_number(p, key, 0);
        else if (strcmp(value, "Clock") == 0) set_number(p, key, 1);
        else set_number(p, key, atoi(value));
    } else if (strcmp(key, "preset") == 0) {
        int found = -1;
        for (int i = 0; i < PRESET_COUNT; ++i)
            if (strcmp(value, presets[i].name) == 0) { found = i; break; }
        apply_preset(p, found >= 0 ? found : atoi(value));
    } else set_number(p, key, atoi(value));
}

static int get_param(void *instance, const char *key, char *buf, int len) {
    Picker *p = instance;
    if (!p || !key || !buf || len < 1) return -1;
    if (strcmp(key, "bpm") == 0) return snprintf(buf, len, "%d", p->bpm);
    if (strcmp(key, "length") == 0) return snprintf(buf, len, "%d", p->length);
    if (strcmp(key, "division") == 0) return snprintf(buf, len, "1/%d", p->division * 4);
    if (strcmp(key, "sync") == 0) return snprintf(buf, len, "%s", p->clock_sync ? "Clock" : "Free");
    if (strcmp(key, "voices") == 0) return snprintf(buf, len, "%d", p->voices);
    if (strcmp(key, "preset") == 0) return snprintf(buf, len, "%s", presets[p->preset].name);
    if (strncmp(key, "step", 4) == 0 && key[4] >= '1' && key[4] <= '8' && key[5] == '\0')
        return snprintf(buf, len, "%d", p->steps[key[4] - '1']);
    if (strcmp(key, "state") == 0)
        return snprintf(buf, len, "{\"bpm\":%d,\"length\":%d,\"division\":%d,\"sync\":%d,\"voices\":%d,\"step1\":%d,\"step2\":%d,\"step3\":%d,\"step4\":%d,\"step5\":%d,\"step6\":%d,\"step7\":%d,\"step8\":%d,\"preset\":%d}",
                        p->bpm, p->length, p->division, p->clock_sync, p->voices, p->steps[0], p->steps[1], p->steps[2], p->steps[3], p->steps[4], p->steps[5], p->steps[6], p->steps[7], p->preset);
    return -1;
}

static midi_fx_api_v1_t api = {1, create_instance, destroy_instance, process_midi, tick, set_param, get_param};
midi_fx_api_v1_t *move_midi_fx_init(const struct host_api_v1 *host) { (void)host; return &api; }

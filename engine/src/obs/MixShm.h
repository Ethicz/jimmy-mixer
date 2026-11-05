/* One Jimmy Mixer mix, shared with the Jimmy Mixer OBS source (obs-plugin/). Plain C so both sides use it.
 *
 * Jimmy Mixer's audio thread writes each 5 ms block into a ring and then bumps `written`. OBS reads whatever
 * is new. Named "Local\JimmyMixer.Mix.<slot>" (slot 0..7, one per mix); only this Windows account can open it,
 * and OBS opens it read-only. Nothing in it is ever run: it's audio samples and two short names.
 */
#pragma once

#include <stdint.h>

#define JM_MIX_MAGIC 0x584D4D4Au /* "JMMX" */
#define JM_MIX_VERSION 1u
#define JM_MIX_SLOTS 8
#define JM_MIX_CAPACITY 16384u /* frames (about a third of a second at 48 kHz); a power of two */

#ifdef __cplusplus
extern "C" {
#endif

typedef struct jm_mix_shm {
    uint32_t magic;    /* JM_MIX_MAGIC once ready */
    uint32_t version;  /* JM_MIX_VERSION */
    uint32_t rate;     /* samples per second */
    uint32_t channels; /* 2: interleaved left, right */
    uint32_t capacity; /* frames in `data` */
    uint32_t live;     /* 1 while Jimmy Mixer is writing */
    volatile int64_t written; /* frames written so far (only grows while live) */
    char id[32];       /* the mix's id ("stream"), NUL-terminated */
    char name[64];     /* its name ("Stream"), UTF-8, NUL-terminated */
    float data[JM_MIX_CAPACITY * 2];
} jm_mix_shm;

#ifdef __cplusplus
}

#include <atomic>
#include <cstring>

/** Audio thread: append `frames` interleaved stereo frames. No locks, no allocation. */
inline void jmMixWrite(jm_mix_shm* s, const float* interleaved, uint32_t frames) {
    int64_t w = s->written;
    for (uint32_t i = 0; i < frames; ++i) {
        const uint32_t at = uint32_t(w + i) & (JM_MIX_CAPACITY - 1);
        s->data[at * 2] = interleaved[i * 2];
        s->data[at * 2 + 1] = interleaved[i * 2 + 1];
    }
    std::atomic_thread_fence(std::memory_order_release); // samples first, then the count that says they're there
    s->written = w + frames;
}
#endif

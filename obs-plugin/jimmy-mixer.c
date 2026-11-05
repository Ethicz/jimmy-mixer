/* Jimmy Mixer mix: an OBS audio source that plays one of Jimmy Mixer's mixes, with no virtual cable.
 *
 * Jimmy Mixer writes each mix into shared memory (engine/src/obs/MixShm.h). This source opens it read-only,
 * reads whatever is new every 10 ms and hands it to OBS. If Jimmy Mixer isn't running the source is silent and
 * keeps looking, once a second.
 *
 * Copyright (C) Jimmy Mixer. Licensed GPL-2.0-or-later, like OBS (libobs) which it plugs into.
 */
#define _CRT_SECURE_NO_WARNINGS
#include <obs-module.h>
#include <util/platform.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../engine/src/obs/MixShm.h"

#ifdef _WIN32
#include <windows.h>
#endif

OBS_DECLARE_MODULE()

MODULE_EXPORT const char *obs_module_name(void) { return "Jimmy Mixer"; }
MODULE_EXPORT const char *obs_module_description(void) { return "Plays Jimmy Mixer's mixes in OBS without virtual cables."; }

#define CHUNK 4096 /* most frames handed to OBS at once */

struct jm_source {
	obs_source_t *source;
#ifdef _WIN32
	SRWLOCK lock;
	HANDLE thread;
	HANDLE map;
#endif
	volatile long quit;
	volatile long reopen; /* the chosen mix changed */
	char mix[32];         /* the mix id to play (set by OBS, guarded by `lock`) */
	char active[32];      /* the mix id that's open (worker thread only) */
	const jm_mix_shm *shm;
	int64_t read_pos;
	uint64_t next_ts; /* timestamp of the next frame we hand to OBS */
	int synced;
	float buf[CHUNK * 2];
};

static const char *jm_get_name(void *unused)
{
	UNUSED_PARAMETER(unused);
	return "Jimmy Mixer mix";
}

#ifdef _WIN32
/* Opens slot `slot` read-only and checks it's really a Jimmy Mixer mix. */
static const jm_mix_shm *open_slot(int slot, HANDLE *out_map)
{
	wchar_t name[64];
	swprintf(name, 64, L"Local\\JimmyMixer.Mix.%d", slot);
	HANDLE map = OpenFileMappingW(FILE_MAP_READ, FALSE, name);
	if (!map)
		return NULL;
	const jm_mix_shm *s = (const jm_mix_shm *)MapViewOfFile(map, FILE_MAP_READ, 0, 0, sizeof(jm_mix_shm));
	MEMORY_BASIC_INFORMATION mbi;
	if (!s || VirtualQuery(s, &mbi, sizeof(mbi)) == 0 || mbi.RegionSize < sizeof(jm_mix_shm) || s->magic != JM_MIX_MAGIC ||
	    s->version != JM_MIX_VERSION || s->capacity != JM_MIX_CAPACITY || s->channels != 2 || s->rate < 8000 || s->rate > 192000) {
		if (s)
			UnmapViewOfFile(s);
		CloseHandle(map);
		return NULL;
	}
	*out_map = map;
	return s;
}

static void close_mix(struct jm_source *c)
{
	if (c->shm)
		UnmapViewOfFile(c->shm);
	if (c->map)
		CloseHandle(c->map);
	c->shm = NULL;
	c->map = NULL;
	c->synced = 0;
}

static int same_id(const jm_mix_shm *s, const char *id)
{
	char tmp[33];
	memcpy(tmp, s->id, 32);
	tmp[32] = 0;
	return strcmp(tmp, id) == 0;
}

static void find_mix(struct jm_source *c)
{
	char want[32];
	AcquireSRWLockShared(&c->lock);
	memcpy(want, c->mix, sizeof(want));
	ReleaseSRWLockShared(&c->lock);
	want[31] = 0;
	for (int slot = 0; slot < JM_MIX_SLOTS && want[0]; ++slot) {
		HANDLE map = NULL;
		const jm_mix_shm *s = open_slot(slot, &map);
		if (!s)
			continue;
		if (s->live && same_id(s, want)) {
			c->shm = s;
			c->map = map;
			memcpy(c->active, want, sizeof(c->active));
			c->read_pos = s->written;
			c->synced = 0;
			return;
		}
		UnmapViewOfFile(s);
		CloseHandle(map);
	}
}

static void pump(struct jm_source *c)
{
	const jm_mix_shm *s = c->shm;
	if (!s->live || !same_id(s, c->active)) { /* Jimmy Mixer closed, or the mixes were rearranged */
		close_mix(c);
		return;
	}
	const int64_t written = s->written;
	MemoryBarrier(); /* the count first, then the samples it covers */
	if (written < c->read_pos || written - c->read_pos > (int64_t)JM_MIX_CAPACITY / 2) {
		c->read_pos = written; /* Jimmy Mixer restarted, or we fell far behind: start from now */
		c->synced = 0;
		return;
	}
	while (c->read_pos < written) {
		uint32_t n = (uint32_t)(written - c->read_pos);
		if (n > CHUNK)
			n = CHUNK;
		for (uint32_t i = 0; i < n; ++i) {
			const uint32_t at = (uint32_t)(c->read_pos + i) & (JM_MIX_CAPACITY - 1);
			c->buf[i * 2] = s->data[at * 2];
			c->buf[i * 2 + 1] = s->data[at * 2 + 1];
		}
		/* Steady timestamps: carry on from the last chunk, and only jump if we drift more than 70 ms. */
		const uint64_t dur = (uint64_t)n * 1000000000ULL / s->rate;
		const uint64_t now = os_gettime_ns();
		const uint64_t ideal = now > dur ? now - dur : 0;
		if (!c->synced || (c->next_ts > ideal ? c->next_ts - ideal : ideal - c->next_ts) > 70000000ULL)
			c->next_ts = ideal;
		c->synced = 1;

		struct obs_source_audio a;
		memset(&a, 0, sizeof(a));
		a.data[0] = (const uint8_t *)c->buf;
		a.frames = n;
		a.speakers = SPEAKERS_STEREO;
		a.format = AUDIO_FORMAT_FLOAT;
		a.samples_per_sec = s->rate;
		a.timestamp = c->next_ts;
		obs_source_output_audio(c->source, &a);
		c->next_ts += dur;
		c->read_pos += n;
	}
}

static DWORD WINAPI worker(LPVOID param)
{
	struct jm_source *c = param;
	int wait_ms = 0;
	while (!InterlockedCompareExchange(&c->quit, 0, 0)) {
		if (InterlockedExchange(&c->reopen, 0))
			close_mix(c);
		if (!c->shm) {
			if (wait_ms <= 0) {
				find_mix(c);
				wait_ms = 1000;
			}
		}
		if (c->shm)
			pump(c);
		Sleep(10);
		wait_ms -= 10;
	}
	close_mix(c);
	return 0;
}
#endif

static void jm_update(void *data, obs_data_t *settings)
{
	struct jm_source *c = data;
	const char *mix = obs_data_get_string(settings, "mix");
#ifdef _WIN32
	AcquireSRWLockExclusive(&c->lock);
#endif
	memset(c->mix, 0, sizeof(c->mix));
	if (mix)
		strncpy(c->mix, mix, sizeof(c->mix) - 1);
#ifdef _WIN32
	ReleaseSRWLockExclusive(&c->lock);
	InterlockedExchange(&c->reopen, 1);
#endif
}

static void *jm_create(obs_data_t *settings, obs_source_t *source)
{
	struct jm_source *c = calloc(1, sizeof(struct jm_source));
	if (!c)
		return NULL;
	c->source = source;
#ifdef _WIN32
	InitializeSRWLock(&c->lock);
#endif
	jm_update(c, settings);
#ifdef _WIN32
	c->thread = CreateThread(NULL, 0, worker, c, 0, NULL);
#endif
	return c;
}

static void jm_destroy(void *data)
{
	struct jm_source *c = data;
	if (!c)
		return;
#ifdef _WIN32
	InterlockedExchange(&c->quit, 1);
	if (c->thread) {
		WaitForSingleObject(c->thread, INFINITE);
		CloseHandle(c->thread);
	}
#endif
	free(c);
}

static void jm_defaults(obs_data_t *settings)
{
	obs_data_set_default_string(settings, "mix", "stream");
}

static obs_properties_t *jm_properties(void *data)
{
	UNUSED_PARAMETER(data);
	obs_properties_t *props = obs_properties_create();
	obs_property_t *list = obs_properties_add_list(props, "mix", "Mix", OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	int found = 0;
#ifdef _WIN32
	for (int slot = 0; slot < JM_MIX_SLOTS; ++slot) {
		HANDLE map = NULL;
		const jm_mix_shm *s = open_slot(slot, &map);
		if (!s)
			continue;
		if (s->live) {
			char id[33], name[65];
			memcpy(id, s->id, 32);
			id[32] = 0;
			memcpy(name, s->name, 64);
			name[64] = 0;
			if (id[0]) {
				obs_property_list_add_string(list, name[0] ? name : id, id);
				found = 1;
			}
		}
		UnmapViewOfFile(s);
		CloseHandle(map);
	}
#endif
	if (!found) {
		/* Jimmy Mixer isn't sending yet: still offer the usual two, so a scene can be set up now. */
		obs_property_list_add_string(list, "Stream", "stream");
		obs_property_list_add_string(list, "Me", "monitor");
	}
	return props;
}

bool obs_module_load(void)
{
	struct obs_source_info info;
	memset(&info, 0, sizeof(info));
	info.id = "jimmy_mixer_mix";
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_AUDIO;
	info.get_name = jm_get_name;
	info.create = jm_create;
	info.destroy = jm_destroy;
	info.update = jm_update;
	info.get_defaults = jm_defaults;
	info.get_properties = jm_properties;
	info.icon_type = OBS_ICON_TYPE_AUDIO_OUTPUT;
	obs_register_source(&info);
	blog(LOG_INFO, "[jimmy-mixer] loaded");
	return true;
}

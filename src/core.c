/* Loading a core, and its lifecycle.
 *
 * Every core is dlopen'd once and NEVER unloaded. dlclose does not appear in
 * this file, or anywhere else in Diatom.
 * RTLD_LOCAL always. It is the only thing preventing symbol collision between
 * resident cores - measured, picodrive exports 1069 non-retro_* symbols
 * including a complete static zlib. RTLD_GLOBAL would let its crc32 answer for
 * everyone, silently.
 */
#include <dirent.h>
#include <dlfcn.h>
#include <pthread.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cheevos.h"
#include "diatom.h"

static bool bind_sym(void *h, void *slot, const char *name)
{
	void *p = dlsym(h, name);
	if (!p) {
		fprintf(stderr, "diatom: core is missing %s\n", name);
		return false;
	}
	memcpy(slot, &p, sizeof p);
	return true;
}

#define BIND(field, name) \
	if (!bind_sym(c->handle, &c->field, name)) return false

/* What a core costs to open, logged rather than remembered.
 *
 * Timed separately because they are separate costs and only one of them is
 * large: measured on the device 2026-09-08, a COLD dlopen runs 10-179 ms
 * depending on the core - genesis_plus_gx is the big one - against 0.8-26 ms
 * warm, while retro_init is under 3 ms for five of the six. The README's
 * "~170 ms" was right and never said it was cold, which is how it read as
 * wrong for a year.
 *
 * Kept because these are the numbers that decide whether premapping is worth
 * doing, and they will drift when a core is repinned. */
static double dbg_now_ms(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

static const char *dbg_base(const char *p)
{
	const char *s = strrchr(p, '/');
	return s ? s + 1 : p;
}

bool diatom_core_open(diatom_core *c, const char *path)
{
	double t0;

	memset(c, 0, sizeof *c);
	c->path = path;

	t0 = dbg_now_ms();
	c->handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
	fprintf(stderr, "diatom: dlopen %-28s %6.1f ms\n",
	        dbg_base(path), dbg_now_ms() - t0);
	if (!c->handle) {
		fprintf(stderr, "diatom: dlopen %s: %s\n", path, dlerror());
		return false;
	}

	BIND(set_environment,            "retro_set_environment");
	BIND(set_video_refresh,          "retro_set_video_refresh");
	BIND(set_audio_sample,           "retro_set_audio_sample");
	BIND(set_audio_sample_batch,     "retro_set_audio_sample_batch");
	BIND(set_input_poll,             "retro_set_input_poll");
	BIND(set_input_state,            "retro_set_input_state");
	BIND(set_controller_port_device, "retro_set_controller_port_device");
	BIND(init,                       "retro_init");
	BIND(deinit,                     "retro_deinit");
	BIND(get_system_info,            "retro_get_system_info");
	BIND(get_system_av_info,         "retro_get_system_av_info");
	BIND(load_game,                  "retro_load_game");
	BIND(unload_game,                "retro_unload_game");
	BIND(run,                        "retro_run");
	BIND(reset,                      "retro_reset");
	BIND(serialize_size,             "retro_serialize_size");
	BIND(serialize,                  "retro_serialize");
	BIND(unserialize,                "retro_unserialize");
	BIND(get_memory_data,            "retro_get_memory_data");
	BIND(get_memory_size,            "retro_get_memory_size");
	/* ChaOS: cheats. Every core exports both, as the API requires, but not
	 * every core does anything in them; not having them is no failure. */
	(void)bind_sym(c->handle, &c->cheat_reset, "retro_cheat_reset");
	(void)bind_sym(c->handle, &c->cheat_set,   "retro_cheat_set");

	return true;
}

/* Resident cores.
 *
 * Diatom never calls dlclose, so a core opened once is opened forever. This
 * registry is what makes that true across games: the second RUN naming the same
 * core skips dlopen and retro_init entirely, which measured 6 ms and 43 ms
 * respectively for FCEUmm and is most of what a warm launch saves.
 *
 * Bounded rather than dynamic because the bound is the point: six cores mapped
 * plus one running measured 15.0 MB against 975 MB of RAM, and a registry that
 * grows without limit would quietly turn a measured decision into an unmeasured
 * one. The bound is one core for each system the launcher's systems.cfg may
 * name (CFG_MAX_LISTED there): it was 8, sized for the six shipped, and on a
 * card with systems added a ninth core's game ran in the standalone fallback,
 * with no in-game menu. A slot nobody fills is zeroed memory never touched.
 *
 * Locked, because the premap fills it on a thread of its own while a RUN may
 * already be asking for a core on the main thread. The lock is held across the
 * dlopen, so a RUN for the core being mapped waits for that one map and then
 * finds it, rather than opening it a second time. Entries are never moved or
 * removed, so a pointer handed out stays good after the lock is let go.
 */
#define MAX_RESIDENT DIATOM_MAX_CORES
static diatom_core      g_resident[MAX_RESIDENT];
static char             g_resident_path[MAX_RESIDENT][1024];
static int              g_nresident;
static pthread_mutex_t  g_resident_lock = PTHREAD_MUTEX_INITIALIZER;

static diatom_core *resident_locked(const char *path)
{
	int i;

	for (i = 0; i < g_nresident; i++)
		if (!strcmp(g_resident_path[i], path))
			return &g_resident[i];

	if (g_nresident >= MAX_RESIDENT) {
		fprintf(stderr, "diatom: core registry full (%d)\n", MAX_RESIDENT);
		return NULL;
	}
	if (!diatom_core_open(&g_resident[g_nresident], path)) return NULL;

	/* The caller's path buffer is reused between messages, so own a copy. */
	snprintf(g_resident_path[g_nresident], sizeof g_resident_path[0], "%s", path);
	g_resident[g_nresident].path = g_resident_path[g_nresident];
	return &g_resident[g_nresident++];
}

diatom_core *diatom_core_resident(const char *path)
{
	diatom_core *c;

	if (!path || !*path) return NULL;
	pthread_mutex_lock(&g_resident_lock);
	c = resident_locked(path);
	pthread_mutex_unlock(&g_resident_lock);
	return c;
}

/* Map every core in `dir` before anyone asks for one.
 *
 * launch.sh used to warm the page cache by reading the cores with cat during
 * the boot animation - 480 ms cold to read every byte, and it bought only the
 * I/O. This does the same work in the same idle seconds for less: dlopen maps
 * what it needs rather than reading the file through, measured 382 ms cold,
 * and it also pays the dynamic linker so a first launch does not.
 *
 * Run on a thread of its own once the socket is listening, so the launcher's
 * connect is answered at once rather than after every core is mapped, and
 * only once the launcher has drawn (its PREMAP), so the mapping doesn't read
 * the card beside the launcher's own start; see main.c. A RUN that arrives meanwhile waits at most for the core being mapped
 * at that moment (see the registry's lock above).
 *
 * A core that fails here is not fatal: it will be tried again by name when a
 * RUN asks for it, and fail there with the launcher listening. */
int diatom_core_premap(const char *dir)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	int n = 0;

	if (!d) return 0;
	while ((e = readdir(d))) {
		char path[1024];
		size_t len = strlen(e->d_name);

		if (len < 12 || strcmp(e->d_name + len - 12, "_libretro.so") != 0)
			continue;
		snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
		if (diatom_core_resident(path)) n++;
	}
	closedir(d);
	return n;
}

/* Cores that set need_fullpath want a path and read the file themselves;
 * the rest want the bytes. Getting this backwards is a silent load failure. */
static bool read_file(const char *path, void **out, size_t *len)
{
	FILE *f = fopen(path, "rb");
	long n;
	void *buf;

	*out = NULL; *len = 0;
	if (!f) return false;
	if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return false; }
	n = ftell(f);
	if (n <= 0) { fclose(f); return false; }
	rewind(f);

	buf = malloc((size_t)n);
	if (!buf) { fclose(f); return false; }
	if (fread(buf, 1, (size_t)n, f) != (size_t)n) {
		free(buf); fclose(f); return false;
	}
	fclose(f);
	*out = buf; *len = (size_t)n;
	return true;
}

/* ChaOS: why diatom_core_start last failed, for the launcher's message, or
 * NULL for "the core refused it" */
const char *diatom_core_why;
/* Where a zipped game is unpacked for a core that wants a path. It is tmpfs
 * on the devices, so a game left here is memory nothing gets back until the
 * next start: one game at a time, cleared before the next goes in and again
 * when the game stops. */
#ifndef DIATOM_STAGE_DIR
#define DIATOM_STAGE_DIR "/tmp/diatom-stage"
#endif

static void stage_clear(void)
{
	DIR *d = opendir(DIATOM_STAGE_DIR);
	struct dirent *e;
	char path[1024];

	if (!d) return;
	while ((e = readdir(d))) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		snprintf(path, sizeof path, "%s/%s", DIATOM_STAGE_DIR, e->d_name);
		unlink(path);
	}
	closedir(d);
}

/* Saves a core wrote for itself used to be named after the staged file, which
 * was /tmp/diatom-<the file inside the zip>: "diatom-Game (JUE).flash" for
 * "Game (World).zip". The staged file carries the zip's name now, so the core
 * would look for "Game (World).flash" and find nothing. Hand it the old one,
 * unless a save by the new name is already there. */
static void adopt_old_saves(const char *save_dir, const char *inner_stem,
                            const char *game_stem)
{
	char prefix[600], from[1400], to[1400];
	struct dirent *e;
	size_t n;
	DIR *d;

	if (!save_dir || !(d = opendir(save_dir))) return;
	n = (size_t)snprintf(prefix, sizeof prefix, "diatom-%s.", inner_stem);
	while (n < sizeof prefix && (e = readdir(d))) {
		const char *ext = e->d_name + n;

		if (strncmp(e->d_name, prefix, n) != 0 || !*ext || strchr(ext, '.'))
			continue;
		snprintf(from, sizeof from, "%s/%s", save_dir, e->d_name);
		snprintf(to, sizeof to, "%s/%s.%s", save_dir, game_stem, ext);
		if (access(to, F_OK) == 0) continue;
		if (rename(from, to) == 0)
			fprintf(stderr, "diatom: save %s is now %s.%s\n",
			        e->d_name, game_stem, ext);
	}
	closedir(d);
}

/* The name without its folder or its extension */
static void stem_of(const char *path, char *out, size_t n)
{
	const char *base = strrchr(path, '/');
	const char *dot;

	base = base ? base + 1 : path;
	dot  = strrchr(base, '.');
	snprintf(out, n, "%.*s", dot ? (int)(dot - base) : (int)strlen(base), base);
}

bool diatom_core_start(diatom_core *c, const char *rom_path)
{
	diatom_core_why = NULL;
	struct retro_system_info si;
	struct retro_game_info gi;
	void *data = NULL;
	size_t len = 0;
	bool ok;

	memset(&si, 0, sizeof si);
	c->get_system_info(&si);

	/* Before the core can declare anything. A core re-declares its memory map
	 * on every load, and a pointer kept from the previous game points into
	 * memory that core has since freed. */
	diatom_cheevos_reset();
	/* Same reason, one declaration further: forget the last game's pixel
	 * format so this load's silence can be told from its agreement. */
	diatom_env_pixfmt_begin();

	if (!c->initialized) {
		double t0 = dbg_now_ms();

		c->init();
		c->initialized = true;
		fprintf(stderr, "diatom: retro_init %-25s %6.1f ms\n",
		        dbg_base(c->path), dbg_now_ms() - t0);
	}

	/* A core that declared SET_SUPPORT_NO_GAME expects NULL, not a path. */
	if (!rom_path) {
		if (!c->load_game(NULL)) {
			fprintf(stderr, "diatom: core refused to start without content\n");
			return false;
		}
		c->game_loaded = true;
		diatom_env_pixfmt_settle(c);
		diatom_cheevos_resolve(c);
		return true;
	}

	memset(&gi, 0, sizeof gi);
	gi.path = rom_path;

	/* Zipped content - how a launcher's library actually arrives. The ROM is
	 * extracted here rather than by the core: of the pinned set only some
	 * cores unzip for themselves, and the first real launcher found that out
	 * on the first game it handed over. One entry per archive (the largest);
	 * a need_fullpath core gets the extraction as a tmpfs file, since it
	 * wants to read from disk, and everything else gets the buffer. */
	if (diatom_zip_is(rom_path)) {
		char inner[512];

		if (!diatom_zip_load(rom_path, &data, &len, inner, sizeof inner)) {
			fprintf(stderr, "diatom: cannot extract %s\n", rom_path);
			diatom_core_why = diatom_zip_why;
			return false;
		}
		fprintf(stderr, "diatom: zip: %s -> %s (%zu bytes)\n",
		        rom_path, inner, len);
		if (si.need_fullpath) {
			static char tmp[1400];
			char game_stem[512], inner_stem[512];
			const char *base = strrchr(inner, '/');
			const char *ext;
			FILE *tf;

			/* Named after the zip, as the battery save and the states are: a
			 * core that writes a save of its own names it after this file. */
			base = base ? base + 1 : inner;
			ext  = strrchr(base, '.');
			stem_of(rom_path, game_stem, sizeof game_stem);
			stem_of(base, inner_stem, sizeof inner_stem);
			adopt_old_saves(diatom_env_save_dir(), inner_stem, game_stem);

			mkdir(DIATOM_STAGE_DIR, 0755);
			stage_clear();
			snprintf(tmp, sizeof tmp, "%s/%s%s", DIATOM_STAGE_DIR,
			         game_stem, ext ? ext : "");
			tf = fopen(tmp, "wb");
			if (!tf || fwrite(data, 1, len, tf) != len) {
				if (tf) fclose(tf);
				free(data);
				stage_clear();
				fprintf(stderr, "diatom: cannot stage %s\n", tmp);
				return false;
			}
			fclose(tf);
			free(data);
			data = NULL;
			gi.path = tmp;
		} else {
			gi.data = data;
			gi.size = len;
		}
	} else if (!si.need_fullpath) {
		if (!read_file(rom_path, &data, &len)) {
			fprintf(stderr, "diatom: cannot read %s\n", rom_path);
			return false;
		}
		gi.data = data;
		gi.size = len;
	}

	diatom_env_disc_initial(rom_path);   /* ChaOS: a state's disc, first */
	ok = c->load_game(&gi);

	/* The core has copied whatever it needs by now; libretro does not promise
	 * the buffer stays valid, and holding it would waste anonymous memory on a
	 * device with no swap. */
	free(data);

	if (!ok) {
		stage_clear();
		fprintf(stderr, "diatom: core refused %s\n", rom_path);
		return false;
	}
	c->game_loaded = true;
	/* Before the first frame can be presented, and after the core has had
	 * every chance to speak: whatever it declared is this core's, and its
	 * silence means it is still what it said the first time. */
	diatom_env_pixfmt_settle(c);

	/* Now, and not before: a core declares its memory map during load, and
	 * retro_get_memory_data has nothing to hand back until there is a game.
	 * A map that arrives later still counts - cheevos.c re-resolves. */
	diatom_cheevos_resolve(c);
	return true;
}

/* Stops the GAME, not the core. The core stays initialized and stays mapped -
 * that is the whole of keeping cores resident. */
void diatom_core_stop(diatom_core *c)
{
	if (c->game_loaded) {
		c->unload_game();
		c->game_loaded = false;
	}
	stage_clear();
}

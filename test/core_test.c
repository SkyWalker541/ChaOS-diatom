/* A zipped game for a core that wants a path: where it is put, what it is
 * called, and what becomes of it.
 *
 * core.c is built into this file rather than linked, so the place it stages a
 * game can be a folder of the test's own and the core can be a stand-in that
 * says what it was handed.
 *
 *     make check-core
 */
#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char g_stage_dir[512];
static char g_save_dir[512];

#define DIATOM_STAGE_DIR g_stage_dir
#include "../src/core.c"

/* What core.c asks of the rest of Diatom */
void   diatom_cheevos_reset(void) {}
size_t diatom_cheevos_resolve(diatom_core *c) { (void)c; return 0; }
void   diatom_env_pixfmt_begin(void) {}
void   diatom_env_pixfmt_settle(diatom_core *c) { (void)c; }
const char *diatom_env_save_dir(void) { return g_save_dir; }

/* The zip reader: every game is a zip, holding whatever the test says */
static const char *g_inner;

bool diatom_zip_is(const char *path) { (void)path; return true; }

bool diatom_zip_load(const char *path, void **out, size_t *out_len,
                     char *name, size_t name_len)
{
	(void)path;
	*out     = strdup("the game");
	*out_len = 8;
	snprintf(name, name_len, "%s", g_inner);
	return true;
}

/* The stand-in core: wants a path, and remembers the one it got */
static char g_handed[1400];
static bool g_readable;
static bool g_refuses;

static void core_init(void) {}
static void core_unload(void) {}

static void core_info(struct retro_system_info *si)
{
	si->need_fullpath = true;
}

static bool core_load(const struct retro_game_info *gi)
{
	char  buf[16] = {0};
	FILE *f;

	snprintf(g_handed, sizeof g_handed, "%s", gi->path ? gi->path : "");
	f = gi->path ? fopen(gi->path, "rb") : NULL;
	g_readable = f && fread(buf, 1, 8, f) == 8 && !memcmp(buf, "the game", 8);
	if (f) fclose(f);
	return !g_refuses;
}

static int g_failed;

static void expect(bool ok, const char *what)
{
	if (ok) return;
	printf("FAIL: %s\n", what);
	g_failed++;
}

static void write_file(const char *dir, const char *name, const char *text)
{
	char  path[1024];
	FILE *f;

	snprintf(path, sizeof path, "%s/%s", dir, name);
	f = fopen(path, "wb");
	if (f) { fputs(text, f); fclose(f); }
}

static bool file_is(const char *dir, const char *name, const char *want)
{
	char   path[1024], buf[64] = {0};
	FILE  *f;
	size_t n;

	snprintf(path, sizeof path, "%s/%s", dir, name);
	f = fopen(path, "rb");
	if (!f) return false;
	n = fread(buf, 1, sizeof buf - 1, f);
	fclose(f);
	return n == strlen(want) && !memcmp(buf, want, n);
}

static int files_in(const char *dir)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	int n = 0;

	if (!d) return 0;
	while ((e = readdir(d)))
		if (e->d_name[0] != '.') n++;
	closedir(d);
	return n;
}

static void empty(const char *dir)
{
	DIR *d = opendir(dir);
	struct dirent *e;
	char path[1024];

	if (!d) return;
	while ((e = readdir(d))) {
		if (e->d_name[0] == '.') continue;
		snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
		unlink(path);
	}
	closedir(d);
}

void diatom_env_disc_initial(const char *p) { (void)p; }   /* ChaOS: a state's disc */

int main(void)
{
	char dir[] = "/tmp/diatom-core-test-XXXXXX";
	char want[1400];
	diatom_core core = {
		.path = "stand-in",
		.init = core_init, .get_system_info = core_info,
		.load_game = core_load, .unload_game = core_unload,
	};

	if (!mkdtemp(dir)) { perror("mkdtemp"); return 1; }
	snprintf(g_stage_dir, sizeof g_stage_dir, "%s/stage", dir);
	snprintf(g_save_dir, sizeof g_save_dir, "%s/saves", dir);
	mkdir(g_save_dir, 0755);

	/* A game is staged under the zip's name, and its old save comes along */
	g_inner = "Game (JUE) [M].ngp";
	write_file(g_save_dir, "diatom-Game (JUE) [M].flash", "old save");
	write_file(g_save_dir, "diatom-Game (JUE) [M] 2.flash", "another game's");
	write_file(g_save_dir, "diatom-Game (JUE) [M].flash.bak", "a copy");
	expect(diatom_core_start(&core, "/roms/Game (World).zip"), "the game starts");
	snprintf(want, sizeof want, "%s/Game (World).ngp", g_stage_dir);
	expect(!strcmp(g_handed, want), "the core is handed a file named after the zip");
	expect(g_readable, "and the game is in it");
	expect(file_is(g_save_dir, "Game (World).flash", "old save"),
	       "a save under the old name is now under the zip's name");
	expect(file_is(g_save_dir, "diatom-Game (JUE) [M] 2.flash", "another game's"),
	       "another game's save is left alone");
	expect(file_is(g_save_dir, "diatom-Game (JUE) [M].flash.bak", "a copy"),
	       "a file that only starts like the save is left alone");

	diatom_core_stop(&core);
	expect(files_in(g_stage_dir) == 0, "nothing is left staged after the game stops");

	/* A save already under the zip's name is the one that counts */
	g_inner = "Other (J).ngp";
	write_file(g_save_dir, "diatom-Other (J).flash", "old save");
	write_file(g_save_dir, "Other (World).flash", "new save");
	expect(diatom_core_start(&core, "/roms/Other (World).zip"), "a second game starts");
	expect(file_is(g_save_dir, "Other (World).flash", "new save"),
	       "a save already under the zip's name is not replaced");
	expect(file_is(g_save_dir, "diatom-Other (J).flash", "old save"),
	       "and the old one is not thrown away");

	/* Diatom killed mid-game never stops it: the next game clears the last */
	g_inner = "Third (J).ngp";
	expect(diatom_core_start(&core, "/roms/Third (World).zip"), "a third game starts");
	expect(files_in(g_stage_dir) == 1, "only one game is staged at a time");
	diatom_core_stop(&core);

	/* A game the core refuses is not left behind either */
	g_refuses = true;
	expect(!diatom_core_start(&core, "/roms/Third (World).zip"), "a refused game fails");
	expect(files_in(g_stage_dir) == 0, "nothing is left staged after a refused game");

	empty(g_stage_dir); rmdir(g_stage_dir);
	empty(g_save_dir);  rmdir(g_save_dir);
	rmdir(dir);
	if (g_failed) { printf("core: %d FAILED\n", g_failed); return 1; }
	printf("core: ok\n");
	return 0;
}

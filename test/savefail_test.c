/* The save writer against a card that fails, and the battery save against a
 * state the core refuses.
 *
 * save.c is built into this file rather than linked, so the calls it makes to
 * the system can be swapped for ones that fail on request: a card that refuses
 * a write can't be had on a desk any other way.
 *
 *     make check-savefail
 */
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool g_fsync_fails;

static int test_fsync(int fd)
{
	if (g_fsync_fails) { errno = EIO; return -1; }
	return fsync(fd);
}

#define fsync(fd) test_fsync(fd)
#include "../src/save.c"
#undef fsync

/* What save.c asks of the rest of Diatom */
void diatom_port_log(diatom_log_level lvl, const char *msg) { (void)lvl; (void)msg; }
void diatom_cheevos_runtime_reset(void) {}
int diatom_env_disc_count(void) { return 0; }   /* ChaOS: the disc a state was saved with */
int diatom_env_disc_index(void) { return 0; }

static int g_failed;

static void expect(bool ok, const char *what)
{
	if (ok) return;
	printf("FAIL: %s\n", what);
	g_failed++;
}

static bool file_is(const char *path, const char *want)
{
	char   buf[64] = {0};
	FILE  *f = fopen(path, "rb");
	size_t n;

	if (!f) return false;
	n = fread(buf, 1, sizeof buf - 1, f);
	fclose(f);
	return n == strlen(want) && !memcmp(buf, want, n);
}

/* A save the card would not commit must not replace the one already there */
static void failed_fsync_keeps_the_old_save(const char *dir)
{
	char path[512], tmp[520];
	struct stat st;

	snprintf(path, sizeof path, "%s/game.srm", dir);
	snprintf(tmp, sizeof tmp, "%s.tmp", path);

	g_fsync_fails = false;
	expect(write_atomic(path, "old save", 8), "a save is written when the card is well");
	expect(file_is(path, "old save"), "the save holds what was written");

	g_fsync_fails = true;
	expect(!write_atomic(path, "new save", 8), "a write whose fsync failed reports failure");
	expect(file_is(path, "old save"), "the old save is still there after a failed fsync");
	expect(stat(tmp, &st) != 0, "no .tmp file is left after a failed fsync");

	g_fsync_fails = false;
	expect(write_atomic(path, "new save", 8), "the next write goes through");
	expect(file_is(path, "new save"), "the save holds the new data");
	unlink(path);
}

/* A core for the state tests: 16 bytes of battery, and a state it takes whole
 * or, when the state starts with BAD, scribbles on its battery and refuses. */
static uint8_t g_battery[16];
static char    g_state[8];

static void   core_info(struct retro_system_info *si)
{
	memset(si, 0, sizeof *si);
	si->library_name = "save-test";
	si->library_version = "1";
}
static void  *core_memory(unsigned id) { return id == RETRO_MEMORY_SAVE_RAM ? g_battery : NULL; }
static size_t core_memory_size(unsigned id) { return id == RETRO_MEMORY_SAVE_RAM ? sizeof g_battery : 0; }
static size_t core_state_size(void) { return sizeof g_state; }
static bool   core_state_out(void *d, size_t n) { memcpy(d, g_state, n); return true; }
static bool   core_state_in(const void *d, size_t n)
{
	if (n >= 3 && !memcmp(d, "BAD", 3)) {
		memset(g_battery, 0xee, sizeof g_battery);   /* half taken in, then refused */
		return false;
	}
	memcpy(g_state, d, n);
	return true;
}

/* A state the core refuses must leave the battery save as it was, in memory
 * and on the card: the core may have taken part of it in before refusing. */
static void refused_state_leaves_the_battery(const char *dir)
{
	diatom_core core = {0};
	char srm[512], good[512], bad[512];

	core.get_system_info = core_info;
	core.get_memory_data = core_memory;
	core.get_memory_size = core_memory_size;
	core.serialize_size  = core_state_size;
	core.serialize       = core_state_out;
	core.unserialize     = core_state_in;
	snprintf(srm,  sizeof srm,  "%s/game.srm", dir);
	snprintf(good, sizeof good, "%s/good.state", dir);
	snprintf(bad,  sizeof bad,  "%s/bad.state", dir);

	memset(g_battery, 0, sizeof g_battery);
	expect(diatom_save_init(&core, dir, "game.gba"), "a game with a battery starts");
	memcpy(g_battery, "battery save 001", 16);
	diatom_save_flush();
	expect(file_is(srm, "battery save 001"), "the battery save reaches the card");

	memcpy(g_state, "GOOD...", 8);
	expect(diatom_state_save(&core, good), "a state is saved");
	memcpy(g_state, "BAD....", 8);
	expect(diatom_state_save(&core, bad), "a state the core will refuse is saved");

	expect(!diatom_state_load(&core, bad), "the core refuses the bad state");
	expect(!memcmp(g_battery, "battery save 001", 16),
	       "the battery in memory is as it was after a refused state");
	diatom_save_flush();
	expect(file_is(srm, "battery save 001"),
	       "the battery save on the card is as it was after a refused state");

	expect(diatom_state_load(&core, good), "a good state still loads");
	expect(!memcmp(g_state, "GOOD...", 8), "and the core has it");

	diatom_save_shutdown();
	unlink(srm); unlink(good); unlink(bad);
}

int main(void)
{
	char dir[] = "/tmp/diatom-save-test-XXXXXX";

	if (!mkdtemp(dir)) { perror("mkdtemp"); return 1; }
	failed_fsync_keeps_the_old_save(dir);
	refused_state_leaves_the_battery(dir);
	rmdir(dir);
	if (g_failed) { printf("save: %d FAILED\n", g_failed); return 1; }
	printf("save: ok\n");
	return 0;
}

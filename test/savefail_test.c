/* The save writer, against a card that fails.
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

int main(void)
{
	char dir[] = "/tmp/diatom-save-test-XXXXXX";

	if (!mkdtemp(dir)) { perror("mkdtemp"); return 1; }
	failed_fsync_keeps_the_old_save(dir);
	rmdir(dir);
	if (g_failed) { printf("save: %d FAILED\n", g_failed); return 1; }
	printf("save: ok\n");
	return 0;
}

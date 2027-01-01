/* ChaOS: a volume key while the sound is muted moves nothing and is told of
 * once a press; brightness goes on, and the volume again once it is unmuted
 * (the slider is mute, 2026-12-31). src/levels.c with a port stood in. */
#include <stdio.h>
#include "../src/levels.c"

static bool muted;
static uint32_t held;
static uint64_t now = 1000000;
static int pos[8] = { 5, 5 }, writes;

bool diatom_port_mute_get(void) { return muted; }
int  diatom_port_level_positions(diatom_level_kind k) { (void)k; return 20; }
int  diatom_port_level_read(diatom_level_kind k) { return pos[k]; }
void diatom_port_level_write(diatom_level_kind k, int p) { pos[k] = p; writes++; }
void diatom_port_level_shown(diatom_level_kind k, int p, int n) { (void)k; (void)p; (void)n; }
uint32_t diatom_port_level_keys(void) { return held; }
uint64_t diatom_port_now_us(void) { return now; }
void diatom_port_level_invalidate(void) { }
bool diatom_port_level_scale(diatom_level_kind k, int p) { (void)k; (void)p; return true; }

static int fails;
#define ck(c, w) do { if (!(c)) { fails++; printf("  FAIL %s\n", w); } } while (0)

static void frames(uint32_t keys, int n) { held = keys; while (n--) { now += 16667; diatom_levels_frame(); } }

int main(void)
{
	int v;

	frames(DIATOM_LEVEL_KEY_VOLUME_UP, 2); frames(0, 2);
	ck(pos[DIATOM_LEVEL_VOLUME] == 6 && !diatom_levels_muted_press(), "unmuted, a press is a step and nothing is said");
	muted = true; writes = 0; v = pos[DIATOM_LEVEL_VOLUME];
	frames(DIATOM_LEVEL_KEY_VOLUME_DOWN, 1);
	ck(diatom_levels_muted_press(), "muted, a press is told of");
	frames(DIATOM_LEVEL_KEY_VOLUME_DOWN, 120);
	ck(!diatom_levels_muted_press() && !writes && pos[DIATOM_LEVEL_VOLUME] == v, "once however long it is held, and nothing moves");
	muted = false;
	frames(DIATOM_LEVEL_KEY_VOLUME_DOWN, 60);
	ck(pos[DIATOM_LEVEL_VOLUME] == v, "unmuted with it held: it waits for the next press");
	frames(0, 1); frames(DIATOM_LEVEL_KEY_VOLUME_DOWN, 1); frames(0, 1);
	ck(pos[DIATOM_LEVEL_VOLUME] == v - 1, "which is a step again");
	muted = true; v = pos[DIATOM_LEVEL_BRIGHTNESS];
	frames(DIATOM_LEVEL_KEY_BRIGHTNESS_UP, 1); frames(0, 1);
	ck(pos[DIATOM_LEVEL_BRIGHTNESS] == v + 1 && !diatom_levels_muted_press(), "brightness is as ever, muted");
	if (fails) { printf("levels: %d failed\n", fails); return 1; }
	printf("ok: a muted volume key moves nothing and says so once\n");
	return 0;
}

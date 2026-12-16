/* Core options, one table per core, for every core the registry can hold.
 *
 * The registry of resident cores and the option tables are sized apart, in
 * core.c and options.c, and once drifted: 30 cores and 8 tables, so the ninth
 * core ran on its defaults with nothing adjustable.
 *
 *     make check-options
 */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "diatom.h"

/* What options.c asks of the rest of Diatom */
void diatom_port_log(diatom_log_level lvl, const char *msg) { (void)lvl; (void)msg; }
void diatom_proto_send(const char *fmt, ...) { (void)fmt; }

static int g_failed;

static void expect(bool ok, const char *what, int core)
{
	if (ok) return;
	printf("FAIL: %s (core %d of %d)\n", what, core + 1, DIATOM_MAX_CORES);
	g_failed++;
}

int main(void)
{
	static char owners[DIATOM_MAX_CORES + 1];   /* addresses stand in for cores */
	static char key[DIATOM_MAX_CORES][32], def[DIATOM_MAX_CORES][64];
	int i;

	/* Each core declares one option of its own */
	for (i = 0; i < DIATOM_MAX_CORES; i++) {
		struct retro_variable vars[2] = {{0}};

		snprintf(key[i], sizeof key[i], "core%d_mode", i);
		snprintf(def[i], sizeof def[i], "Mode; first|second");
		vars[0].key = key[i];
		vars[0].value = def[i];
		diatom_options_bind(&owners[i]);
		diatom_options_define_vars(vars);
		expect(diatom_options_get(key[i]) != NULL, "a core has its option", i);
	}

	/* And still has it, and only it, when it runs again */
	for (i = 0; i < DIATOM_MAX_CORES; i++) {
		const char *value;

		diatom_options_bind(&owners[i]);
		value = diatom_options_get(key[i]);
		expect(value && !strcmp(value, "first"), "a core's option keeps its value", i);
		expect(diatom_options_get(key[(i + 1) % DIATOM_MAX_CORES]) == NULL,
		       "a core is not answered from another core's table", i);
	}

	/* One core more than the registry holds gets nothing, and no crash */
	diatom_options_bind(&owners[DIATOM_MAX_CORES]);
	expect(diatom_options_get(key[0]) == NULL, "a core past the registry has no options", DIATOM_MAX_CORES);

	if (g_failed) { printf("options: %d FAILED\n", g_failed); return 1; }
	printf("options: ok\n");
	return 0;
}

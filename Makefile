# Diatom.
#
# Port selection is COMPILE-TIME: one binary per device, the port linked in.
# No plugin mechanism -- nobody swaps a device backend at runtime on a handheld,
# and an abstraction with no consumer is a tax (register §0).
#
#   make                 desktop build (SDL2), the development target
#   make PORT=brick      device build for the TrimUI Brick
#   make PORT=pixel2     device build for the GKD Pixel 2
#                        Both built by plastron's Buildroot, which supplies CC
#                        and the libraries

PORT ?= desktop

# ChaOS: the CPU shaders, a folder each (shaders/cpu_shader.h)
SHADER_SRC := shaders/cpu_shader.c $(sort $(wildcard shaders/*/*.c))
SHADER_I   := -Ishaders $(patsubst %/,-I%,$(sort $(dir $(wildcard shaders/*/*.h))))

CC      ?= cc
CFLAGS  += -std=gnu11 -Wall -Wextra -Wno-unused-parameter -O2
CFLAGS  += -Iinclude -Isrc -Iport $(SHADER_I) -Ivendor/rcheevos/include
# Header dependency tracking. Without it, changing a struct in diatom.h leaves
# stale objects calling through old member offsets - which on 2026-08-26 turned
# serialize_size() into a call to a different function entirely and made state
# saving report "no state" while every freshly built file was correct.
CFLAGS  += -MMD -MP
# ChaOS: this build's version, from the VERSION file
CFLAGS  += -DCHAOS_DIATOM_VERSION='"$(shell cat VERSION 2>/dev/null || echo 0.0)"' 
# zlib for zipped ROMs (src/zip.c), on every port
LDFLAGS += -lz

# Objects live under build/$(PORT)/ so host and cross builds cannot collide:
# a leftover x86 main.o in a device link fails late and confusingly.
BUILD := build/$(PORT)
SRC   := src/main.c src/rewind.c src/cheats.c src/cheevos.c src/core.c src/env.c src/scale.c src/audio.c src/save.c src/proto.c src/options.c src/zip.c src/levels.c src/logstamp.c port/$(PORT).c
# Shaders (ChaOS): the host's choice of shader, the CPU ports' shared drawing,
# and the shaders themselves
SRC   += src/shading.c port/shade.c $(SHADER_SRC)
OBJ   := $(SRC:%.c=$(BUILD)/%.o)
# ChaOS: 7-Zip's C decoder, for .7z games (lib/7z), someone else's C built quietly
OBJ   += $(BUILD)/lib/7z/chaos_7z.o
# ChaOS: Zstandard's decoder alone, for zips made with it (lib/zstd, zstd 1.5.6)
OBJ   += $(BUILD)/lib/zstd/zstddeclib.o
BIN   := $(BUILD)/diatom
CONFORM := $(BUILD)/diatom-conform

# rcheevos, vendored as the achievement evaluator. Listed rather than
# wildcarded: a file appearing in vendor/ should be a decision recorded in its
# README, not something the build picks up because it happens to be on disk.
RC_DIR := vendor/rcheevos
RC_SRC := \
  $(RC_DIR)/src/rc_compat.c $(RC_DIR)/src/rc_util.c $(RC_DIR)/src/rc_version.c \
  $(RC_DIR)/src/rhash/md5.c \
  $(RC_DIR)/src/rcheevos/alloc.c $(RC_DIR)/src/rcheevos/condition.c \
  $(RC_DIR)/src/rcheevos/condset.c $(RC_DIR)/src/rcheevos/consoleinfo.c \
  $(RC_DIR)/src/rcheevos/format.c $(RC_DIR)/src/rcheevos/lboard.c \
  $(RC_DIR)/src/rcheevos/memref.c $(RC_DIR)/src/rcheevos/operand.c \
  $(RC_DIR)/src/rcheevos/rc_validate.c $(RC_DIR)/src/rcheevos/richpresence.c \
  $(RC_DIR)/src/rcheevos/runtime.c $(RC_DIR)/src/rcheevos/runtime_progress.c \
  $(RC_DIR)/src/rcheevos/trigger.c $(RC_DIR)/src/rcheevos/value.c
RC_OBJ := $(RC_SRC:%.c=$(BUILD)/%.o)

# Someone else's code, compiled on its own terms. -Wall -Wextra is a rule this
# project holds itself to; applying it to a dependency only produces noise that
# cannot be fixed here, because vendor/rcheevos/README.md forbids patching -
# a local fix there goes invisible at the next update.
#
# -DRC_DISABLE_LUA is not a preference: rich presence is the only thing that
# wants Lua, Diatom has no Lua, and upstream's own package sets the same define.
RC_CFLAGS := -std=gnu11 -O2 -MMD -MP -DRC_DISABLE_LUA \
             -I$(RC_DIR)/include -I$(RC_DIR)/src
$(RC_OBJ): CFLAGS := $(RC_CFLAGS)

# The shader's per-pixel loops are written to be vectorized (NEON on the
# Brick), which takes -O3, and its floating-point loops vectorize only without
# trapping math and errno. -ffp-contract=off keeps its grain identical on every
# machine: shaders/pt/README.md says why.
$(BUILD)/shaders/pt/pt_shader.o: CFLAGS += -O3 -fno-trapping-math -fno-math-errno -ffp-contract=off
# crt-lottes-fast and lcd3x (ChaOS) the same way, and tested the same way
# (test/pt/othc.c against the GLSL)
$(patsubst %.c,$(BUILD)/%.o,$(filter-out shaders/cpu_shader.c shaders/pt/%,$(SHADER_SRC))): CFLAGS += -O3 -fno-trapping-math -fno-math-errno -ffp-contract=off

ifeq ($(PORT),desktop)
  # sdl2-config ships with SDL2 itself; pkg-config is a separate install and is
  # not always present. Prefer the one that comes with the dependency.
  SDL_CFLAGS := $(shell sdl2-config --cflags 2>/dev/null || pkg-config --cflags sdl2 2>/dev/null)
  SDL_LIBS   := $(shell sdl2-config --libs   2>/dev/null || pkg-config --libs   sdl2 2>/dev/null)
  ifeq ($(strip $(SDL_LIBS)),)
    $(error SDL2 not found: install it, or put sdl2-config/pkg-config on PATH)
  endif
  CFLAGS  += $(SDL_CFLAGS)
  LDFLAGS += $(SDL_LIBS)
  # dlopen lives in libc on macOS and on modern glibc; -ldl is harmless where
  # it exists and absent where it does not. libm is separate on Linux, and
  # macOS links it anyway: the resampler's cos() failed to link in a Linux
  # build on 2026-10-01 without it.
  ifeq ($(shell uname -s),Linux)
    LDFLAGS += -ldl -lpthread -lm
  endif
endif

ifeq ($(PORT),brick)
  # TrimUI Brick, on plastron. Built inside plastron's Buildroot, as the Pixel
  # 2's is: it sets CC and puts a pkg-config on PATH that answers for the
  # device system's own SDL2. The display is fbdev and the sound the codec's
  # controls, which need no library.
  PKG_CONFIG ?= pkg-config
  CFLAGS  += $(shell $(PKG_CONFIG) --cflags sdl2)
  LDFLAGS += $(shell $(PKG_CONFIG) --libs sdl2) -lm -ldl -lpthread
endif

ifeq ($(PORT),pixel2)
  # GKD Pixel 2. Built inside plastron's Buildroot, which sets CC and puts a
  # pkg-config on PATH that answers for the device system's own
  # libraries: its SDL2 (audio and the clock), and Mesa's EGL, GLES and GBM
  # with libdrm for the display.
  PKG_CONFIG ?= pkg-config
  PIXEL2_PKGS := sdl2 egl glesv2 gbm libdrm
  CFLAGS  += $(shell $(PKG_CONFIG) --cflags $(PIXEL2_PKGS))
  LDFLAGS += $(shell $(PKG_CONFIG) --libs $(PIXEL2_PKGS)) -lm -ldl -lpthread
endif

.PHONY: all clean check check-seam check-analog-press check-audio-idle check-audioidle check-padreset check-discs check-pages check-shape check-proto check-port check-cheats \
        check-cheevos check-asan stub run-stub

all: $(BIN)


# A libretro core that is not an emulator, so Diatom can be exercised end to end
# with no third-party binary present. See test/stubcore.c.
STUB := $(BUILD)/stubcore.so

stub: $(STUB)

$(STUB): test/stubcore.c
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -Wno-unused-parameter -O2 -Isrc \
	      -shared -fPIC -o $@ $< -lm

run-stub: $(BIN) $(STUB)
	./$(BIN) --core $(STUB)

$(BIN): $(OBJ) $(RC_OBJ)
	@mkdir -p $(BUILD)
	$(CC) -o $@ $(OBJ) $(RC_OBJ) $(LDFLAGS)

$(BUILD)/lib/7z/chaos_7z.o: lib/7z/chaos_7z.c lib/7z/sevenz.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -w -c -o $@ $<

$(BUILD)/lib/zstd/zstddeclib.o: lib/zstd/zstddeclib.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -w -c -o $@ $<

$(BUILD)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<

# The port interface's seam test, mechanized. A port that includes libretro.h
# can no longer be built without a core, which destroys the reason the desktop
# backend exists. Cheap to check, so check it.
# Mechanical checks, each guarding a rule that decays the moment nothing fails
# when it is broken: check-seam has held since day one for exactly that reason.
check: check-seam check-cheevos check-proto check-port check-stateplane check-rewind check-cheats check-zip check-save check-savefail check-core check-options check-ptdrift check-ptpre check-ptneon check-shaders check-rewind-end check-holddark check-romerror check-corelog check-cpufreq check-statekeys check-sticks check-crts-fields check-crts-same check-shaders-same check-analog-press check-audio-idle check-audioidle check-padreset check-discs check-pages check-levels

# The checks that run without SDL, built with AddressSanitizer and
# UndefinedBehaviorSanitizer into build/asan, so an overrun, a use after free
# or undefined behavior fails instead of passing. Not part of `check`, being a
# full rebuild; run it before a release and after touching the cheevos code.
#
# check-port, check-proto and check-stateplane are left out: on a Mac,
# Homebrew's SDL2 is sdl2-compat, which can't load SDL3 inside a sanitized
# process and says so in a dialog box, one per run. Leaks aren't caught
# either: macOS's AddressSanitizer has no leak detection.
#
# tools/sanitize-ignore.txt keeps UBSan out of the vendored rcheevos, whose
# sizing pass takes a field's address through a null pointer without reading
# it (condset.c, still so upstream on 2026-10-30). AddressSanitizer still
# covers it.
SANITIZE = -fsanitize=address,undefined -fno-omit-frame-pointer \
           -fno-sanitize-recover=undefined \
           -fsanitize-ignorelist=$(CURDIR)/tools/sanitize-ignore.txt
check-asan:
	@$(MAKE) --no-print-directory BUILD=build/asan check-cheevos \
	         CC="$(CC) $(SANITIZE)"

# ChaOS: fast-forward's clock released onto the launcher's floor (port/port_cpufreq.h)
check-cpufreq:
	@mkdir -p build
	$(CC) -std=gnu11 -Wall -Wextra -O1 -o build/cpufreq_test test/cpufreq_test.c
	@./build/cpufreq_test

# ChaOS: crt-lottes-fast on an interlaced frame (shaders/crt/crts.c)
check-crts-fields:
	@mkdir -p build
	$(CC) -std=gnu11 -Wall -Wextra -O2 -Ishaders -Ishaders/pt -o build/crts_fields_test test/crts_fields_test.c shaders/crt/crts.c -lm
	@./build/crts_fields_test

# ChaOS: crt-lottes-fast in whole numbers is the GLSL's picture, and the same
# one on the Brick's processor
check-crts-same:
	@mkdir -p build
	$(CC) -std=gnu11 -Wall -Wextra -O3 -fsanitize=address,undefined -Ishaders -Ishaders/pt -Ishaders/crt -o build/crts_same_test test/crts_same_test.c shaders/crt/crts.c -lm
	@./build/crts_same_test

# ChaOS: the other shaders made faster draw what they drew
check-shaders-same:
	@mkdir -p build
	$(CC) -std=gnu11 -O2 -DMMPX_ALL -Dmmpx_line=mmpx_line_all $(SHADER_I) -c -o build/mmpx_all.o shaders/mmpx/mmpx.c
	$(CC) -std=gnu11 -Wall -Wextra -O2 -fsanitize=address,undefined $(SHADER_I) -o build/shaders_same_test test/shaders_same_test.c build/mmpx_all.o shaders/mmpx/mmpx.c shaders/lcd/lcd3x.c shaders/tv/tv.c -lm
	@./build/shaders_same_test

# ChaOS: the Brick Pro's codec let go while no game plays (port/port_audio_idle.h)
check-audio-idle:
	@mkdir -p build
	$(CC) -std=gnu11 -Wall -Wextra -O1 -o build/audio_idle_test test/audio_idle_test.c
	@./build/audio_idle_test
	@python3 test/aidle_same.py

# ChaOS: the page on the panel never drawn into after a handover (port/port_pages.h)
check-pages:
	@mkdir -p build
	$(CC) -std=gnu11 -Wall -Wextra -O1 -o build/pages_test test/pages_test.c
	@./build/pages_test

# ChaOS: the DualShock's ANALOG button from the game menu (src/analog_press.h)
check-analog-press:
	@mkdir -p build
	$(CC) -std=gnu11 -Wall -Wextra -O1 -o build/analog_press_test test/analog_press_test.c
	@./build/analog_press_test

# ChaOS: the Brick Pro's sticks, uncalibrated and calibrated (port/port_sticks.h)
check-sticks:
	@mkdir -p build
	$(CC) -std=gnu11 -Wall -Wextra -O1 -o build/sticks_test test/sticks_test.c -lm
	@./build/sticks_test

# Rewind (ChaOS): a fake core run forward and stepped back, offline
check-cheats:
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -O2 -Iinclude -Isrc -o $(BUILD)/cheats_test test/cheats_test.c src/cheats.c
	@$(BUILD)/cheats_test

# ChaOS: a game in a .zip or a .7z, opened as at the start of a game
check-zip:
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -O2 -Iinclude -Isrc -o $(BUILD)/zip_test test/zip_test.c src/zip.c lib/7z/chaos_7z.c lib/zstd/zstddeclib.c -lz -w
	@$(BUILD)/zip_test

# ChaOS: PT at Aspect and Stretch, Integer's picture scaled (cpu_shader.c)
CS_SRC := $(SHADER_SRC)
check-ptpre:
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -O2 -fsanitize=address,undefined $(SHADER_I) -o $(BUILD)/pt_pre_test test/pt_pre_test.c $(CS_SRC) -lm -lpthread
	@$(BUILD)/pt_pre_test
	$(CC) -std=gnu11 -O1 -g -fsanitize=thread $(SHADER_I) -o $(BUILD)/pt_pre_tsan test/pt_pre_test.c $(CS_SRC) -lm -lpthread
	@$(BUILD)/pt_pre_tsan > /dev/null && echo "ok: no race between the bands"

# ChaOS: every shader but PT (check-ptpre's), at the sizes games come in and
# some they don't; each console's own styles; and what the Brick's processor
# draws by hand against the C (test/shaders_test.c says what each holds)
SH_T := -std=gnu11 -Wall -Wextra -Iinclude -Isrc $(SHADER_I) test/shaders_test.c src/shading.c $(SHADER_SRC) -lm -lpthread
check-shaders:
	@mkdir -p $(BUILD)
	$(CC) -O2 -g -fsanitize=address,undefined -fno-sanitize-recover=all -o $(BUILD)/shaders_test $(SH_T)
	@$(BUILD)/shaders_test
	$(CC) -O1 -g -fsanitize=thread -o $(BUILD)/shaders_tsan $(SH_T)
	@$(BUILD)/shaders_tsan threads
	@if ! command -v $(ARM_CC) > /dev/null || ! command -v $(ARM_RUN) > /dev/null; then \
		echo "  skip check-shaders' ARM half: needs $(ARM_CC) and $(ARM_RUN)"; exit 0; fi; set -e; \
	$(ARM_CC) -static -O2 -o $(BUILD)/shaders_arm $(SH_T); \
	$(ARM_CC) -static -O2 -DCS_NO_NEON -o $(BUILD)/shaders_armc $(SH_T); \
	$(ARM_RUN) $(BUILD)/shaders_arm hashes > $(BUILD)/shaders_arm.txt; \
	$(ARM_RUN) $(BUILD)/shaders_armc hashes > $(BUILD)/shaders_armc.txt; \
	diff $(BUILD)/shaders_armc.txt $(BUILD)/shaders_arm.txt; \
	echo "ok: Sharp Pixels, Smooth and Dot by hand draw the C's bytes ($$(wc -l < $(BUILD)/shaders_arm.txt) pictures)"

# ChaOS: PT's last step at Aspect and Stretch, by hand for the Brick (NEON),
# against the C: the same bytes, nothing read past a row, and check-ptpre
# again on it. Built for the Brick's processor and run under emulation.
ARM_CC ?= aarch64-linux-gnu-gcc
ARM_RUN ?= qemu-aarch64
CS_ARM := $(ARM_CC) -static -std=gnu11 -Wall -Wextra -O2 $(SHADER_I)
CS_NEON_T := $(CS_ARM) -DCS_COUNT -Wl,--wrap=malloc,--wrap=realloc,--wrap=free test/cs_neon_test.c $(CS_SRC) -lm -lpthread
check-ptneon:
	@mkdir -p $(BUILD)
	@if ! command -v $(ARM_CC) > /dev/null || ! command -v $(ARM_RUN) > /dev/null; then \
		echo "  skip check-ptneon: needs $(ARM_CC) and $(ARM_RUN)"; exit 0; fi; set -e; \
	$(CS_NEON_T) -o $(BUILD)/cs_neon; \
	$(CS_NEON_T) -DCS_NO_NEON -o $(BUILD)/cs_plain; \
	$(CS_ARM) test/pt_pre_test.c $(CS_SRC) -lm -lpthread -o $(BUILD)/pt_pre_arm; \
	$(ARM_RUN) $(BUILD)/cs_neon > $(BUILD)/cs_neon.txt 2> $(BUILD)/cs_neon.how; \
	$(ARM_RUN) $(BUILD)/cs_plain > $(BUILD)/cs_plain.txt 2> $(BUILD)/cs_plain.how; \
	grep -qx 'by hand: both' $(BUILD)/cs_neon.how || { echo "FAIL: the by-hand step didn't draw"; exit 1; }; \
	grep -qx 'by hand: none' $(BUILD)/cs_plain.how || { echo "FAIL: the C wasn't what drew"; exit 1; }; \
	diff $(BUILD)/cs_plain.txt $(BUILD)/cs_neon.txt; \
	$(ARM_RUN) $(BUILD)/pt_pre_arm > /dev/null; \
	echo "ok: PT's last step by hand draws the C's bytes ($$(wc -l < $(BUILD)/cs_neon.txt) pictures)"

# ChaOS: PT's drifting light, swapped in whole every 4 frames
check-ptdrift:
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -O3 -fno-trapping-math -fno-math-errno -ffp-contract=off -Ishaders/pt -o $(BUILD)/pt_drift_test test/pt_drift_test.c shaders/pt/pt_shader.c -lm
	@$(BUILD)/pt_drift_test

# ChaOS: the game's battery save, game after game in one resident process
check-save:
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -O2 -Iinclude -Isrc -o $(BUILD)/save_test test/save_test.c src/save.c -lpthread
	@$(BUILD)/save_test

check-rewind:
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -O2 -Iinclude -Isrc -o $(BUILD)/rewind_test test/rewind_test.c src/rewind.c -lpthread
	@$(BUILD)/rewind_test

# Does a RetroAchievements address reach the byte it names? Offline, needs no
# core and no ROM, and links only cheevos.c plus the vendored runtime - so it
# belongs in `check` rather than beside the conformance suite. It is also the
# only thing that fails if the vendored library is updated and the mapping
# stops agreeing with it.
CHEEVOS_TEST := $(BUILD)/cheevos-test

check-cheevos: $(CHEEVOS_TEST)
	@./$(CHEEVOS_TEST)

$(CHEEVOS_TEST): test/cheevos_test.c src/cheevos.c $(RC_OBJ)
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -Wno-unused-parameter -O2 \
	      -Iinclude -Isrc -I$(RC_DIR)/include -DRC_DISABLE_LUA \
	      -o $@ test/cheevos_test.c src/cheevos.c $(RC_OBJ) -lm

# Deliberately NOT part of `check`. It needs a build and it runs in real time -
# Diatom paces to the core's frame rate, so 300 frames costs five seconds of
# wall clock and the suite costs about twenty. `check` is what runs before every
# commit and it stays instant and offline; this is what runs before a release or
# after touching the frame loop, and it is named in README so it does not
# quietly stop being run.
conform-check: $(BIN)
	@python3 test/conform.py
.PHONY: conform-check check-stateplane

# The state plane is a promise to a launcher in ANOTHER repository, and no
# compiler here can see it: a verb can be in the enum, parsed and dispatched and
# still never reach a socket. So this one speaks the protocol.
#
# It is in `check` despite starting a process, because it costs about a second
# and needs no core, no ROM and no network - and it SKIPS rather than builds
# when build/desktop/diatom is absent, so `check` keeps its promise of being
# instant and offline for someone who has not built yet.
#
# But a build that IS there is brought up to date first. These run the binary
# as it sits in build/desktop, and nothing else rebuilt it: on 2026-10-07
# check-stateplane failed on a DISPLAY field added five days earlier, against a
# binary from the day before that.
FRESH_IF_BUILT = @if [ -e $(BIN) ]; then $(MAKE) --no-print-directory $(BIN) $(STUB); fi

# ChaOS: rewinding past the oldest save, then letting go (test/rewind_end.py)
check-rewind-end: $(STUB)
	@python3 test/rewind_end.py

# ChaOS: the sound device while no game plays, through the host (test/audioidle.py)
check-audioidle: $(STUB)
	$(FRESH_IF_BUILT)
	@python3 test/audioidle.py

# ChaOS: the volume keys while muted (test/levels_test.c)
check-levels:
	@mkdir -p build/desktop
	@$(CC) -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Iinclude -Isrc -o build/desktop/levels-test test/levels_test.c
	@./build/desktop/levels-test

# ChaOS: the state chords and Undo Load (test/statekeys.py)
check-statekeys: $(STUB)
	$(FRESH_IF_BUILT)
	@python3 test/statekeys.py

check-proto:
	$(FRESH_IF_BUILT)
	@python3 test/proto.py

# The state plane, end to end against the stub core. On the same terms as
# check-proto: a second of wall time, no core, no ROM, no network.
#
# IT WAS NOT IN `check` UNTIL 2026-09-17, and the cost of that showed the day it
# was added: it had been asserting `proto=3` since the audio state bumped the
# number to 4, and nothing noticed because nothing ran it. A test outside the
# suite is a test that rots while looking like coverage.
check-stateplane:
	$(FRESH_IF_BUILT)
	@python3 test/stateplane.py

# ChaOS: a game Diatom can't open is said, in words (test/romerror.py)
check-romerror:
	$(FRESH_IF_BUILT)
	@python3 test/romerror.py

# ChaOS: RUN's corelog=1 keeps a core's own messages for that game, and only
# that game (test/corelog.py): ChaOS's Logging > Emulator Details
check-corelog:
	$(FRESH_IF_BUILT)
	@python3 test/corelog.py

# ChaOS: a core's DualShock id doesn't outlive it (test/padreset.py)
check-padreset: $(STUB)
	$(FRESH_IF_BUILT)
	@python3 test/padreset.py

# ChaOS: a core's disc tray lasts across its games (test/discs.py)
check-discs: $(STUB)
	$(FRESH_IF_BUILT)
	@python3 test/discs.py

# ChaOS: square pixels at the screen's height, and a crop changed in a game
# (test/shape.py)
check-shape: $(STUB)
	$(FRESH_IF_BUILT)
	@python3 test/shape.py

# ChaOS: a PlayStation game's black boot frames keep the launcher's
# "Loading..." up (test/holddark.py)
check-holddark:
	$(FRESH_IF_BUILT)
	@python3 test/holddark.py

# The port's audio contract: falls back, is idempotent, and ALWAYS returns.
# The last one is the reason this exists - a close that joins a stuck audio
# thread is a hang, not a wrong answer, so the test arms an alarm and lets the
# timeout be the failure. Driven against port/desktop.c with SDL's dummy
# drivers: no device, no display, no sound. Also the clock arithmetic both
# ports share, which is the one piece of the Brick's port this can reach.
PORT_TEST := $(BUILD)/port-test

check-port: $(PORT_TEST)
	@./$(PORT_TEST)

$(PORT_TEST): test/port_test.c port/desktop.c port/shade.c $(SHADER_SRC) \
              port/port_clock.h port/shade.h include/diatom_port.h
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -Wno-unused-parameter -O1 -g \
	      -Iinclude -Isrc -Iport $(SHADER_I) -o $@ test/port_test.c port/desktop.c \
	      port/shade.c $(SHADER_SRC) $(SDL_CFLAGS) $(SDL_LIBS) -lm

# ChaOS: upstream's check-save, under another name (check-save here is
# ChaOS's own): the save writer against a card that fails, save.c built into
# the test with fsync swapped for one that fails on request
SAVEFAIL_TEST := $(BUILD)/savefail-test

check-savefail: $(SAVEFAIL_TEST)
	@./$(SAVEFAIL_TEST)

$(SAVEFAIL_TEST): test/savefail_test.c src/save.c
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -Wno-unused-parameter -O2 \
	      -Iinclude -Isrc -I$(RC_DIR)/include -o $@ test/savefail_test.c -lpthread

# One table of options for every core the registry can hold: the two were
# sized apart and drifted, and the ninth core lost its options.
OPTIONS_TEST := $(BUILD)/options-test

check-options: $(OPTIONS_TEST)
	@./$(OPTIONS_TEST)

# A zipped game staged for a core that wants a path: named after the zip, one
# at a time, gone when the game stops, and a save under the old name kept.
CORE_TEST := $(BUILD)/core-test

check-core: $(CORE_TEST)
	@./$(CORE_TEST)

$(CORE_TEST): test/core_test.c src/core.c src/diatom.h
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -Wno-unused-parameter -O2 \
	      -Iinclude -Isrc -I$(RC_DIR)/include -o $@ test/core_test.c -lpthread -ldl

$(OPTIONS_TEST): test/options_test.c src/options.c src/diatom.h
	@mkdir -p $(BUILD)
	$(CC) -std=gnu11 -Wall -Wextra -Wno-unused-parameter -O2 \
	      -Iinclude -Isrc -I$(RC_DIR)/include -o $@ test/options_test.c src/options.c

check-seam:
	@if grep -nE '^[[:space:]]*#[[:space:]]*include.*libretro\.h' \
	        port/*.c include/*.h 2>/dev/null; then \
		echo "FAIL: a port or the port header includes libretro.h"; \
		exit 1; \
	else \
		echo "ok: no port includes libretro.h"; \
	fi
	@# Keeping achievements in the frontend made rcheevos a second thing on
	@# the frontend's side of the seam, and this is the check that guards
	@# it. A port reaching for it would be reaching past the frontend for
	@# the core's memory.
	@if grep -nE '^[[:space:]]*#[[:space:]]*include.*(rc_|rcheevos|rhash)' \
	        port/*.c include/*.h 2>/dev/null; then \
		echo "FAIL: a port or the port header includes rcheevos"; \
		exit 1; \
	else \
		echo "ok: no port includes rcheevos"; \
	fi

clean:
	rm -rf build

# The conformance build: identical to $(BIN) but with its own allocations
# counted. Separate target rather than a flag, so nothing test-shaped is linked
# into what ships. --wrap is a GNU ld feature; Apple's ld64 has no equivalent,
# which makes this a Linux and device check. That is the platform the memory
# thesis is actually about.
TOOLS_DIR := $(BUILD)/tools
$(TOOLS_DIR)/allocwatch.o: tools/allocwatch.c
	@mkdir -p $(TOOLS_DIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(CONFORM): $(OBJ) $(RC_OBJ) $(TOOLS_DIR)/allocwatch.o
	$(CC) -o $@ $^ $(LDFLAGS) \
	  -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=free

conform: $(CONFORM)
.PHONY: conform

# At the END, after `all:` is established: an included .d file's first rule
# would otherwise become the default goal, and `make` would silently build one
# object and stop - which it did, on 2026-08-26, and looked exactly like the
# docker mtime staleness it was added to prevent.
-include $(OBJ:.o=.d) $(RC_OBJ:.o=.d)

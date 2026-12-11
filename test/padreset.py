"""A core's DualShock id doesn't outlive it (ChaOS, the review of 2026-12-10).

On a device with sticks (the Brick Pro), Diatom plugs a PlayStation game's
DualShock in (diatom_env_analog_device). The id came from the core's own
controller list (note_controllers), and diatom_env_bind didn't clear it, so a
game on a core that declares no controllers, after a PlayStation game, was
plugged with PCSX's DualShock id instead of an ordinary pad.

The desktop build told it has sticks (DIATOM_TEST_STICKS=1), and the stub core
declaring a DualShock while a file exists (STUBCORE_DUALSHOCK): a game with
the DualShock, then one without, on the same Diatom. A few seconds; skipped
with no desktop build."""
import os, socket, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN, STUB = f"{ROOT}/build/desktop/diatom", f"{ROOT}/build/desktop/stubcore.so"
if not (os.path.exists(BIN) and os.path.exists(STUB)):
    print("padreset: no desktop build, skipped"); sys.exit(0)
SOCK = "/tmp/diatom-padreset.sock"
DUALSHOCK = (1 + 1) << 8 | 5  # RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_ANALOG, 1)
fails = []


def ck(ok, what):
    print(("  ok    " if ok else "  FAIL  ") + what)
    if not ok: fails.append(what)


tmp = tempfile.mkdtemp(prefix="padreset-")
flag, log = f"{tmp}/dualshock", f"{tmp}/log"
if os.path.exists(SOCK): os.unlink(SOCK)
env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_RENDER_DRIVER="software",
           SDL_AUDIODRIVER="dummy", DIATOM_TEST_STICKS="1", STUBCORE_DUALSHOCK=flag)
lf = open(log, "w")
p = subprocess.Popen([BIN, "--socket", SOCK], env=env, stdout=lf, stderr=lf)
try:
    for _ in range(100):
        if os.path.exists(SOCK): break
        time.sleep(0.05)
    s = socket.socket(socket.AF_UNIX); s.connect(SOCK); s.settimeout(0.1)

    def send(m): s.sendall((m + "\n").encode())

    def wait(t):
        end = time.time() + t
        while time.time() < end:
            try:
                if not s.recv(65536): break
            except socket.timeout:
                pass

    def pads():
        lf.flush()
        return [int(l.split()[-1]) for l in open(log) if "stub: port 0 pad " in l]

    wait(0.4)
    open(flag, "w").close()
    send(f"RUN\tcore={STUB}"); wait(1.0)
    got = pads()
    ck(len(got) == 1 and got[0] == DUALSHOCK,
       f"a core with a DualShock gets it plugged in ({got})")
    send("STOP"); wait(0.8)
    os.unlink(flag)
    send(f"RUN\tcore={STUB}"); wait(1.0)
    got = pads()
    ck(len(got) == 2 and got[1] == 1,
       f"the next core, with none, gets the ordinary pad ({got})")
    send("STOP"); wait(0.8)
    send("QUIT"); wait(0.5)
finally:
    try:
        p.wait(timeout=5)
    except subprocess.TimeoutExpired:
        p.kill(); ck(False, "Diatom quit when asked")
    if fails: print(f"padreset: log {log}")
if fails:
    print(f"padreset: {len(fails)} failed"); sys.exit(1)
print("ok: a core's DualShock id is its own")

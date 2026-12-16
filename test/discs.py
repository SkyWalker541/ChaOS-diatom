"""A game's disc tray outlives the game before it (ChaOS, 2026-12-16).

What broke: a player's Disc row showed for the first multi-disc game after a
boot, then never again until a power cycle ("it disappears when you play
another game"). PCSX ReARMed hands its disc tray over in retro_init only
(frontend/libretro.c), and Diatom calls retro_init once per core per boot:
its cores stay resident. diatom_env_bind wiped the tray at every game, so
from the second game on the core had a tray Diatom no longer knew of: DISC
answered count=0, the launcher hid the row, SETDISC failed, and a disc-2
state no longer started the game on disc 2.

The stub core, told to (STUBCORE_DISCS), hands over a two-disc tray in
retro_init as PCSX does. A second copy of it, loaded with the file gone, has
none, to show one core's tray never answers for another. A few seconds;
skipped with no desktop build."""
import os, shutil, socket, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN, STUB = f"{ROOT}/build/desktop/diatom", f"{ROOT}/build/desktop/stubcore.so"
if not (os.path.exists(BIN) and os.path.exists(STUB)):
    print("discs: no desktop build, skipped"); sys.exit(0)
SOCK = "/tmp/diatom-discs.sock"
fails = []


def ck(ok, what):
    print(("  ok    " if ok else "  FAIL  ") + what)
    if not ok: fails.append(what)


tmp = tempfile.mkdtemp(prefix="discs-")
flag, log = f"{tmp}/discs", f"{tmp}/log"
other = f"{tmp}/other_libretro.so"
shutil.copy(STUB, other)
if os.path.exists(SOCK): os.unlink(SOCK)
env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_RENDER_DRIVER="software",
           SDL_AUDIODRIVER="dummy", STUBCORE_DISCS=flag)
lf = open(log, "w")
p = subprocess.Popen([BIN, "--socket", SOCK], env=env, stdout=lf, stderr=lf)
try:
    for _ in range(100):
        if os.path.exists(SOCK): break
        time.sleep(0.05)
    s = socket.socket(socket.AF_UNIX); s.connect(SOCK); s.settimeout(0.1)
    buf = b""

    def send(m): s.sendall((m + "\n").encode())

    def wait(t, want=None):
        global buf
        end = time.time() + t
        while time.time() < end:
            try:
                d = s.recv(65536)
                if not d: break
                buf += d
            except socket.timeout:
                pass
            while b"\n" in buf:
                line, buf = buf.split(b"\n", 1)
                line = line.decode(errors="replace")
                if want and line.startswith(want):
                    return line
        return None

    def disc(cmd="DISC"):
        send(cmd)
        l = wait(2.0, "DISC\t")
        if not l: return None, None
        f = dict(kv.split("=", 1) for kv in l.split("\t")[1:] if "=" in kv)
        return int(f.get("count", -9)), int(f.get("index", -9))

    def game(core):
        send(f"RUN\tcore={core}"); wait(1.0)
        send("PAUSE"); wait(0.3)

    def done():
        send("STOP"); wait(0.8)

    wait(0.4)
    open(flag, "w").close()
    game(STUB)
    ck(disc() == (2, 0), "the first game after boot has its two discs")
    ck(disc("SETDISC\tindex=1") == (2, 1), "and disc 2 goes in")
    done()
    game(STUB)
    n = disc()
    ck(n is not None and n[0] == 2,
       f"the same core's next game still has its tray ({n}; count=0 before the fix)")
    ck(disc("SETDISC\tindex=0")[1] == 0, "and its disc can still be changed")
    done()
    os.unlink(flag)
    game(other)
    ck(disc() == (0, -1), "another core, with no tray, isn't answered for by the last one's")
    done()
    game(STUB)
    ck(disc()[0] == 2, "back on the first core, after the other, its tray is back")
    done()
    send("QUIT"); wait(0.5)
finally:
    try:
        p.wait(timeout=5)
    except subprocess.TimeoutExpired:
        p.kill(); ck(False, "Diatom quit when asked")
    if fails: print(f"discs: log {log}")
if fails:
    print(f"discs: {len(fails)} failed"); sys.exit(1)
print("ok: a core's disc tray lasts as long as the core")

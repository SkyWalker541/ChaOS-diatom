"""The picture's shape (ChaOS, 0.9.35, 2026-12-25).

Square: Aspect with square pixels, whatever shape the core asks for (the
launcher's Aspect Shape, NES and SNES). And what broke: a core option that
takes lines off the picture (Crop Overscan), changed in a game more than three
seconds in, left the picture the old shape, stretched, until the game ended:
the rect is locked then so that a hires menu can't move it. It follows an
option now, and a hires menu still can't move it.

The desktop build and the stub core, whose option crops 8 lines at the top and
bottom (STUBCORE_CROP), and which goes hires by itself 300 frames in. About
forty seconds; skipped with no desktop build."""
import os, re, socket, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN, STUB = f"{ROOT}/build/desktop/diatom", f"{ROOT}/build/desktop/stubcore.so"
if not (os.path.exists(BIN) and os.path.exists(STUB)):
    print("shape: no desktop build, skipped"); sys.exit(0)
SOCK = "/tmp/diatom-shape.sock"
fails = []


def ck(ok, what):
    print(("  ok    " if ok else "  FAIL  ") + what)
    if not ok: fails.append(what)


log = tempfile.mktemp(prefix="shape-")
if os.path.exists(SOCK): os.unlink(SOCK)
env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_RENDER_DRIVER="software",
           SDL_AUDIODRIVER="dummy", STUBCORE_CROP="1")
lf = open(log, "w")
p = subprocess.Popen([BIN, "--socket", SOCK], env=env, stdout=lf, stderr=lf)
try:
    for _ in range(100):
        if os.path.exists(SOCK): break
        time.sleep(0.05)
    s = socket.socket(socket.AF_UNIX); s.connect(SOCK); s.settimeout(0.05)

    def send(m): s.sendall((m + "\n").encode())

    def rects(t):
        """The rects said in the next t seconds: (w, h, x, y, surface w, h)"""
        got, end = b"", time.time() + t
        while time.time() < end:
            try:
                b = s.recv(65536)
                if not b: break
                got += b
            except socket.timeout:
                pass
        return [tuple(int(v) for v in m) for m in re.findall(
            r"rect=(\d+)x(\d+)\+(-?\d+)\+(-?\d+)\tsurface=(\d+)x(\d+)", got.decode())]

    def fit(w, h, sw, sh):
        a = w / h
        return (sw, int(sw / a + 0.5)) if sw / a <= sh else (int(sh * a + 0.5), sh)

    rects(0.4)
    t0 = time.time()
    send(f"RUN\tcore={STUB}"); rects(0.8)
    send("SETDISPLAY\tmode=aspect"); r = rects(0.3)
    W, H = r[-1][4:]
    ck(r[-1][:2] == fit(4, 3, W, H), f"aspect is the core's 4:3 ({r})")
    send("SETDISPLAY\tmode=square"); r = rects(0.3)
    ck(len(r) == 1 and r[0][:2] == fit(256, 224, W, H), f"square is 256x224 with square pixels ({r})")
    rects(max(0, t0 + 4.3 - time.time()))    # past the three seconds a boot's change is taken in
    send("SETOPT\tkey=stub_crop\tvalue=on"); r = rects(0.5)
    ck(len(r) == 1 and r[0][:2] == fit(256, 208, W, H), f"cropped in the game, the shape is the lines left ({r})")
    r = rects(max(0, t0 + 8.0 - time.time()))
    lf.flush()
    ck(r == [], f"and going hires by itself later moves nothing ({r})")
    send("PAUSE"); rects(0.3)
    send("SETOPT\tkey=stub_crop\tvalue=off"); r = rects(0.3)
    ck(r == [], f"from the menu: nothing until the game goes on ({r})")
    send("RESUME"); r = rects(0.5)
    ck(len(r) == 1 and r[0][:2] == fit(256, 224, W, H), f"then the lines are back, and the stub being hires is still not taken ({r})")
    send("STOP"); rects(0.5)

    # Sent again unchanged, as the launcher does with every shader or display
    # change, just as a game goes hires: nothing to answer, nothing moves
    # (the separate review: the rect took the hires size, for good). And one
    # that did change, just then: its own lines, not the hires width.
    for mode, one, two in (("square", "off", "off"), ("integer", "off", "off"), ("square", "off", "on")):
        t0 = time.time()
        send(f"RUN\tcore={STUB}"); rects(0.8)
        send(f"SETDISPLAY\tmode={mode}"); before = rects(0.3)[-1]
        send(f"SETOPT\tkey=stub_crop\tvalue={one}"); rects(0.2)
        rects(max(0, t0 + 4.5 - time.time()))
        r = []
        while time.time() < t0 + 7.5:
            send(f"SETOPT\tkey=stub_crop\tvalue={two}"); r += rects(0.02)
        want = [] if one == two else [fit(256, 208, W, H)]
        ck([x[:2] for x in r] == want, f"{mode}, the option sent over and over ({one} to {two}) as it goes hires ({before[:2]}, {r})")
        send("STOP"); rects(0.5)
    send("QUIT"); rects(0.3)
finally:
    try:
        p.wait(timeout=5)
    except subprocess.TimeoutExpired:
        p.kill(); ck(False, "Diatom quit when asked")
    if fails: print(f"shape: log {log}")
if fails:
    print(f"shape: {len(fails)} failed"); sys.exit(1)
os.unlink(log)
print("ok: square pixels, and a crop changed in a game")

"""The state chords and Undo Load (ChaOS, 2.8.5-test).

MENU+R1 saves, MENU+L1 loads, MENU+Left and MENU+Right change the slot. Diatom
says which with HOTKEY and the launcher answers with SAVE or LOAD, because the
slots are the launcher's. What this holds Diatom to:

- each chord says its key, once, and letting go of MENU after one opens no menu;
- L1, R1, Left and Right never reach the game while MENU is down (a chord
  pressed in a fighter must not throw a punch), Up does, and each is the
  game's again on its own once MENU is let go;
- MENU alone still opens the menu;
- SAVE's preview= writes the frame beside the state;
- UNDOLOAD goes back to the moment before the last LOAD, and again goes
  forward to where it was undone; with no LOAD this game it says so.

Against the stub core on the desktop build, buttons held by a file
(DIATOM_TEST_BUTTONS), the game's view of them from STUBCORE_INPUT. The stub's
state is its frame number, so where a state puts the game is read back by
saving it. A few seconds; skipped with no binary."""
import os, re, socket, struct, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN, STUB = f"{ROOT}/build/desktop/diatom", f"{ROOT}/build/desktop/stubcore.so"
if not (os.path.exists(BIN) and os.path.exists(STUB)):
    print("statekeys: no desktop build, skipped"); sys.exit(0)
SOCK = f"/tmp/diatom-statekeys-{os.getpid()}.sock"


def bits():
    """Each button's place in the enum, read from the header, which differs
    by branch (the Brick Pro's L3 and R3 are on testing only)"""
    src = open(f"{ROOT}/include/diatom_port.h").read()
    body = src[src.index("DIATOM_BTN_UP = 0"):src.index("DIATOM_BTN_COUNT")]
    body = re.sub(r"/\*.*?\*/", "", body, flags=re.S)
    names = [n.split("=")[0].strip() for n in body.split(",") if n.strip()]
    return {n[len("DIATOM_BTN_"):]: 1 << i for i, n in enumerate(names)}


B = bits()
fails = []


def ck(ok, what):
    print(("  ok    " if ok else "  FAIL  ") + what)
    if not ok: fails.append(what)


def frame_of(path):
    """The stub's frame number, from a Diatom state: 112 bytes of header
    (save.c's state_header), then the core's payload"""
    with open(path, "rb") as f:
        d = f.read()
    return struct.unpack_from("<I", d, 112)[0]


tmp = tempfile.mkdtemp(prefix="statekeys-")
btn = f"{tmp}/buttons"
log = f"{tmp}/log"
open(btn, "w").write("0\n")
if os.path.exists(SOCK): os.unlink(SOCK)
env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_RENDER_DRIVER="software",
           SDL_AUDIODRIVER="dummy", DIATOM_TEST_BUTTONS=btn, STUBCORE_INPUT="1")
lf = open(log, "w")
p = subprocess.Popen([BIN, "--socket", SOCK], env=env, stdout=lf, stderr=lf)
got = []                                   # every line Diatom sent, in order
try:
    for _ in range(100):
        if os.path.exists(SOCK): break
        time.sleep(0.05)
    s = socket.socket(socket.AF_UNIX); s.connect(SOCK); s.settimeout(0.1)
    buf = b""

    def send(m): s.sendall((m + "\n").encode())

    def drain(t):
        """Lines that arrive within t seconds"""
        global buf
        out, end = [], time.time() + t
        while time.time() < end:
            try:
                d = s.recv(65536)
                if not d: break
                buf += d
            except socket.timeout:
                pass
            while b"\n" in buf:
                l, buf = buf.split(b"\n", 1)
                out.append(l.decode(errors="replace"))
        got.extend(out)
        return out

    def hold(*names, t=0.25):
        v = 0
        for n in names: v |= B[n]
        # whole or not at all: read between being emptied and written, it
        # was every button let go of, and a check failed now and then
        with open(btn + ".new", "w") as f: f.write(f"{v}\n")
        os.replace(btn + ".new", btn)
        return drain(t)

    def game_saw():
        """The stub's input lines so far, as the sets of buttons it was given"""
        lf.flush()
        return re.findall(r"stub: input \[([^\]]*)\]", open(log).read())

    drain(0.8)
    send(f"RUN\tcore={STUB}"); drain(1.0)
    ck(any(l.startswith("RUNNING") for l in got), "the stub game runs")

    print("statekeys: chords")
    hold("R1"); hold()
    ck("R" in game_saw(), "R1 alone is the game's")
    n0 = len(game_saw())
    hold("MENU")
    out = hold("MENU", "R1") + hold("MENU") + hold()
    ck([l for l in out if l.startswith("HOTKEY")] == ["HOTKEY\tkey=save"],
       "MENU+R1 says save, once")
    ck(not any(l.startswith("PAUSED") for l in out),
       "and letting go of MENU after it opens no menu")
    out = hold("MENU") + hold("MENU", "L1") + hold("MENU") + hold()
    ck([l for l in out if l.startswith("HOTKEY")] == ["HOTKEY\tkey=load"], "MENU+L1 says load")
    out = hold("MENU") + hold("MENU", "LEFT") + hold("MENU") + hold("MENU", "RIGHT") + hold()
    ck([l for l in out if l.startswith("HOTKEY")] == ["HOTKEY\tkey=prev", "HOTKEY\tkey=next"],
       "MENU+Left and MENU+Right say prev and next")
    ck(not any(l.startswith("PAUSED") for l in out), "neither opens the menu")
    seen = "".join(game_saw()[n0:])
    ck(not any(c in seen for c in "LR<>"),
       "none of L1, R1, Left or Right reached the game while MENU was down")

    # START beside SELECT: a slip on MENU+SELECT paused the game itself, which
    # looked frozen (the maintainer, 2027-01-01). Hidden with MENU down.
    n6 = len(game_saw())
    hold("MENU"); hold("MENU", "START"); hold("START"); out = hold()
    ck("s" not in "".join(game_saw()[n6:]).lower(), "START never reaches the game while MENU is down, nor after until let go")
    send("RESUME"); drain(0.5)
    n6 = len(game_saw())
    hold("START"); hold()
    ck("s" in "".join(game_saw()[n6:]).lower(), "and is the game's on its next press")

    # MENU+F1, the launcher's player over the game: said once, and no rewind
    n4 = len(got)
    out = hold("MENU") + hold("MENU", "F1", t=1.5) + hold("F1", t=1.0) + hold()
    ck([l for l in out if l.startswith("HOTKEY")] == ["HOTKEY\tkey=player"], "MENU+F1 says player, once")
    ck(not any(l.startswith(("REWINDING", "PAUSED")) for l in got[n4:]), "and neither rewinds, held on after MENU, nor opens the menu")

    # The Brick Pro's Home, as SETHOME has it: nothing to begin with, and never
    # the game's
    n5, g5 = len(got), len(game_saw())
    out = hold("HOME") + hold()
    send("SETHOME\tvalue=player")
    out2 = hold("HOME", t=1.0) + hold()
    send("SETHOME\tvalue=ff")
    out3 = hold("HOME") + hold() + hold("HOME") + hold() + hold("HOME") + hold() + hold("HOME") + hold()
    send("SETHOME\tvalue=none")
    out4 = hold("HOME") + hold()
    ck(not [l for l in out + out4 if l.startswith(("HOTKEY", "SPEED", "PAUSED", "EXIT"))], "Home does nothing until it is given something, and after it is taken away")
    ck([l for l in out2 if l.startswith("HOTKEY")] == ["HOTKEY\tkey=player"], "Home as the mini player says so, once")
    ck(len([l for l in out3 if l.startswith("SPEED")]) == 4, "Home as fast forward steps it, and back to normal")
    ck(not any(l.startswith("PAUSED") for l in got[n5:]), "and never opens the menu")

    # Held through MENU's release: still hidden until let go, then the game's
    n1 = len(game_saw())
    hold("MENU"); hold("MENU", "L1"); hold("L1")
    ck("L" not in "".join(game_saw()[n1:]), "L1 held past MENU's release stays hidden")
    hold(); hold("L1"); hold()
    ck("L" in "".join(game_saw()[n1:]), "and is the game's on its next press")

    n2 = len(game_saw())
    out = hold("MENU") + hold("MENU", "UP") + hold("MENU") + hold()
    ck("^" in "".join(game_saw()[n2:]), "Up is the game's with MENU down")
    ck(not any(l.startswith("HOTKEY") for l in out), "and is no chord")
    ck(any(l.startswith("PAUSED") for l in out), "MENU let go after Up still opens the menu")
    send("RESUME"); drain(0.5)

    out = hold("MENU") + hold()
    ck(any(l.startswith("PAUSED") for l in out), "MENU alone opens the menu")
    send("RESUME"); drain(0.5)

    print("statekeys: SAVE's preview, and Undo Load")
    send("UNDOLOAD")
    ck(any(l.startswith("ERROR\tcode=undo_failed") for l in drain(0.4)),
       "UNDOLOAD with no load this game says there is nothing to undo")
    a, pv = f"{tmp}/a.state", f"{tmp}/a.bmp"
    send(f"SAVE\tpath={a}\tpreview={pv}")
    ck(f"SAVED\tpath={a}" in drain(0.4), "SAVE answers SAVED")
    ck(os.path.exists(pv) and open(pv, "rb").read(2) == b"BM",
       "and writes the frame beside it, as a BMP")
    fa = frame_of(a)
    drain(1.5)                                  # play on: ~90 frames past a
    send(f"LOAD\tpath={a}")
    ck(f"LOADED\tpath={a}" in drain(0.4), "LOAD answers LOADED")
    send(f"SAVE\tpath={tmp}/b.state"); drain(0.4)
    fb = frame_of(f"{tmp}/b.state")
    ck(fa <= fb < fa + 50, f"the load put the game back at a (frame {fa}, now {fb})")
    send("UNDOLOAD")
    ck("UNDONE" in drain(0.4), "UNDOLOAD answers UNDONE")
    send(f"SAVE\tpath={tmp}/c.state"); drain(0.4)
    fc = frame_of(f"{tmp}/c.state")
    ck(fc >= fa + 80, f"and the game is where it was before the load (frame {fc})")
    send("UNDOLOAD")
    ck("UNDONE" in drain(0.4), "UNDOLOAD again answers UNDONE")
    send(f"SAVE\tpath={tmp}/d.state"); drain(0.4)
    fd = frame_of(f"{tmp}/d.state")
    ck(fa <= fd < fc, f"and goes forward to the load again (frame {fd})")
    send(f"LOAD\tpath={tmp}/missing.state")
    ck(any(l.startswith("ERROR\tcode=state_rejected") for l in drain(0.4)),
       "a LOAD that fails says so")
    send("UNDOLOAD"); drain(0.4)
    send(f"SAVE\tpath={tmp}/e.state"); drain(0.4)
    ck(frame_of(f"{tmp}/e.state") >= fc,
       "and keeps nothing: Undo Load still goes back past the load that worked")

    # A new game starts with nothing to undo
    send("STOP"); drain(1.0)
    send(f"RUN\tcore={STUB}"); drain(1.0)
    send("UNDOLOAD")
    ck(any(l.startswith("ERROR\tcode=undo_failed") for l in drain(0.4)),
       "the next game has nothing to undo")
    send("STOP"); drain(0.8)

    # Home as Go Home: the game ends, saved, as MENU+SELECT ends it
    send(f"RUN\tcore={STUB}\texit_state={tmp}/exit.state"); drain(1.0)
    send("SETHOME\tvalue=home"); drain(0.2)
    out = hold("HOME", t=1.0) + hold()
    ck([l for l in out if l.startswith("EXIT")] == ["EXIT\treason=user"], "Home as Go Home ends the game, once")
    ck(os.path.exists(f"{tmp}/exit.state") and frame_of(f"{tmp}/exit.state") > 0, "and it is saved")
finally:
    p.terminate(); p.wait()
    lf.close()
    if os.path.exists(SOCK): os.unlink(SOCK)

if fails:
    print(f"statekeys: {len(fails)} failed (log: {log})")
    sys.exit(1)
print("statekeys: all passed")

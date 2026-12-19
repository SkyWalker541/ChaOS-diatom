"""The sound device while no game plays, through the host (ChaOS, 2026-12-10).

The Brick Pro squelched with nothing playing: Diatom held the codec open from
the launcher's first frame (PREMAP) to power-off. Its port now lets the
default device go while no game plays (port/port_audio_idle.h). What this
holds the HOST to, on the desktop build told to behave as the Pro's port
(DIATOM_TEST_AUDIO_RELEASES=1):

- PREMAP with no game opens nothing;
- a game opens the device, and PREMAP DURING a game (a game resumed at
  power-on starts before the launcher draws) leaves that game's sound alone;
- the device is let go when the game ends, and the next game opens it again;
- the default asked for between games is noted, not opened, and a headset
  that won't open then leaves the codec let go (not the default at once);
- a game paused in its menu lets it go too, PREMAP in the menu leaves it
  let go (a game resumed at power-on is paused before the launcher draws),
  and the game takes it back as it resumes (2026-12-11: the squelch in the
  pause menu, and seconds after a restart into a paused game);
- without the switch, as every port but the Pro's: PREMAP opens the device
  and it stays open after a game, and through its menu, as before.

Against the stub core, SDL's dummy audio. A few seconds; skipped with no
binary."""
import os, socket, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN, STUB = f"{ROOT}/build/desktop/diatom", f"{ROOT}/build/desktop/stubcore.so"
if not (os.path.exists(BIN) and os.path.exists(STUB)):
    print("audioidle: no desktop build, skipped"); sys.exit(0)
SOCK = "/tmp/diatom-audioidle.sock"
OPENED, LETGO = "audio: opened", "audio: the default device let go"
fails = []


def ck(ok, what):
    print(("  ok    " if ok else "  FAIL  ") + what)
    if not ok: fails.append(what)


def out_samples(txt):
    """the last session's 'audio OUT ... N of M samples non-zero': N"""
    import re
    m = re.findall(r"audio OUT .*?, (\d+) of \d+ samples non-zero", txt)
    return int(m[-1]) if m else -1


def run(releases):
    tmp = tempfile.mkdtemp(prefix="audioidle-")
    log = f"{tmp}/log"
    if os.path.exists(SOCK): os.unlink(SOCK)
    env = dict(os.environ, SDL_VIDEODRIVER="dummy", SDL_RENDER_DRIVER="software",
               SDL_AUDIODRIVER="dummy")
    if releases: env["DIATOM_TEST_AUDIO_RELEASES"] = "1"
    lf = open(log, "w")
    p = subprocess.Popen([BIN, "--socket", SOCK], env=env, stdout=lf, stderr=lf)
    got = []
    try:
        for _ in range(100):
            if os.path.exists(SOCK): break
            time.sleep(0.05)
        s = socket.socket(socket.AF_UNIX); s.connect(SOCK); s.settimeout(0.1)
        buf = b""

        def send(m): s.sendall((m + "\n").encode())

        def drain(t):
            nonlocal buf
            end = time.time() + t
            while time.time() < end:
                try:
                    d = s.recv(65536)
                    if not d: break
                    buf += d
                except socket.timeout:
                    pass
                while b"\n" in buf:
                    l, buf = buf.split(b"\n", 1)
                    got.append(l.decode(errors="replace"))

        def text():
            lf.flush()
            return open(log).read()

        def count(what): return text().count(what)

        drain(0.5)
        if releases:
            print("audioidle: as the Brick Pro's port")
            send("PREMAP"); drain(0.4)
            ck(count(OPENED) == 0, "PREMAP with no game opens nothing")
            send("SETAUDIO\tdevice="); drain(0.3)
            ck(count(OPENED) == 0, "the default asked for between games is noted, not opened")
            # The review of 2026-12-10: a headset that won't open at the shelf
            # (bluealsa not ready yet, or Muse still holding it) fell back to
            # the default at once, and held the codec open there
            send("SETAUDIO\tdevice=no such sink anywhere"); drain(0.3)
            ck(count(OPENED) == 0,
               "a headset that won't open between games leaves the codec let go")
            ck(any(l == "AUDIO\tdevice=" for l in got),
               "and Diatom says it is on the default")

            send(f"RUN\tcore={STUB}"); drain(1.0)
            ck(any(l.startswith("RUNNING") for l in got), "the stub game runs")
            ck(count(OPENED) == 1, "the game opens the device")
            send("PREMAP"); drain(0.4)
            ck(count(LETGO) == 0, "PREMAP during a game leaves its sound alone")
            send("SETAUDIO\tdevice="); drain(0.3)
            ck(count(LETGO) == 0 and count("audio: closed") == 0,
               "and so does the default asked for during it")

            send("PAUSE"); drain(0.6)
            ck(any(l.startswith("PAUSED") for l in got), "the game pauses for its menu")
            ck(count(LETGO) == 1, "the device is let go in the game's menu")
            send("PREMAP"); drain(0.4)
            ck(count(OPENED) == 1, "PREMAP in the game's menu leaves it let go")
            send("SETAUDIO\tdevice="); drain(0.3)
            ck(count(OPENED) == 1, "and so does the default asked for in it")
            send("RESUME"); drain(0.6)
            ck(count(OPENED) == 2, "the game takes it back as it resumes")
            send("PAUSE"); drain(0.6)
            send("RESUME"); drain(0.6)
            ck(count(LETGO) == 2 and count(OPENED) == 3, "and again, each pause")

            send("STOP"); drain(0.8)
            ck(count(LETGO) == 3, "the device is let go when the game ends")
            # A game resumed at power-on: RUN, and PAUSE behind the launcher's
            # other lines on the same socket (seven on a Brick Pro's log), read
            # one a frame. Opening the codec for it
            # only to let it go as the menu came up popped (2026-12-11).
            send(f"RUN\tcore={STUB}"); [send("SETIDLE\tms=300000") for _ in range(7)]; send("PAUSE"); drain(1.2)
            ck(any(l.startswith("PAUSED") for l in got[-20:]), "a game resumed at power-on pauses")
            ck(count(OPENED) == 3, "and opens nothing before it is resumed")
            send("RESUME"); drain(0.6)
            ck(count(OPENED) == 4, "it opens as the game resumes")
            send("STOP"); drain(0.8)
            ck(count(LETGO) == 4, "and is let go when it ends")
            send("PREMAP"); drain(0.3)
            ck(count(OPENED) == 4, "and nothing opens it again between games")

            send(f"RUN\tcore={STUB}"); drain(1.0)
            ck(count(OPENED) == 5, "the next game opens it again")
            send("STOP"); drain(0.8)
            ck(count(LETGO) == 5, "and lets it go when it ends")
        else:
            print("audioidle: every other port, as before")
            send("PREMAP"); drain(0.4)
            ck(count(OPENED) == 1, "PREMAP opens the device")
            send(f"RUN\tcore={STUB}"); drain(1.0)
            send("PAUSE"); drain(0.6)
            send("PREMAP"); drain(0.3)
            send("RESUME"); drain(0.6)
            ck(count(OPENED) == 1 and count(LETGO) == 0,
               "a game keeps it through its menu")
            send("STOP"); drain(0.8)
            ck(count(OPENED) == 1 and count(LETGO) == 0,
               "a game keeps it, and it stays open after")
            send("SETAUDIO\tdevice=no such sink anywhere"); drain(0.3)
            ck(count(OPENED) == 2,
               "a headset that won't open between games falls back to the default, as before")
        # Every port: a game resumed at power-on, stopped from its menu,
        # played no sound (the frame before the pause was heard under the
        # menu, on the plain Brick too: the maintainer, 2026-12-11)
        send(f"RUN\tcore={STUB}"); [send("SETIDLE\tms=300000") for _ in range(7)]; send("PAUSE"); drain(1.2)
        send("STOP"); drain(0.8)
        ck(out_samples(text()) == 0,
           "a game resumed at power-on is silent until resumed (%d samples)" % out_samples(text()))
        send("QUIT"); drain(0.5)
    finally:
        try:
            p.wait(timeout=5)
        except subprocess.TimeoutExpired:
            p.kill(); ck(False, "Diatom quit when asked")
        if fails: print(f"audioidle: log {log}")


run(True)
run(False)
if fails:
    print(f"audioidle: {len(fails)} failed"); sys.exit(1)
print("ok: the device is let go between games where the port releases (every Brick since 0.9.31), and kept where it does not")

"""The Brick Pro's sound-device code is only driven end to end through the
desktop port's copy (test/audioidle.py, DIATOM_TEST_AUDIO_RELEASES=1): the
Brick's can't run here. So the two copies, between their "aidle: begin" and
"aidle: end" marks, must stay the same, or a change to one goes untested
(the review of 2026-12-10)."""
import os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def blocks(path):
    src = open(f"{ROOT}/{path}").read()
    return {m.group(1): m.group(0) for m in
            re.finditer(r"/\* aidle: begin (\w+).*?/\* aidle: end \*/", src, re.S)}


b, d = blocks("port/brick.c"), blocks("port/desktop.c")
want = {"defer", "fallback", "idle"}
bad = [n for n in sorted(want) if n not in b or n not in d or b[n] != d[n]]
if bad:
    print("FAIL: port/brick.c and port/desktop.c differ in aidle " + ", ".join(bad))
    sys.exit(1)
print("aidle: port/brick.c and port/desktop.c the same")

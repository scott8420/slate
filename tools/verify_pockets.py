#!/usr/bin/env python3
"""verify_pockets.py -- assert the drawn pocket void starts AT the mouth chord.

NEW IN s7, and it exists because a bug got past every other channel.

The renderer drew each pocket throat as a disc pushed only part-way out along
the mouth's normal, so the dark opening reached 34 mm INSIDE the chord at a
corner and 36 mm at a side -- further than a ball radius (28.6 mm). Balls that
were resting legitimately on the cloth were therefore drawn sitting inside a
hole that does not exist in the model, and they looked exactly like pots the
solver had failed to take.

Nothing caught it. The selftest asserts the SOLVER's boundary and passes,
because the solver was right: across 200 breaks, of 3164 balls left at rest,
zero finished with their centre past a mouth line. verify_render.py asserts
that balls are drawn where the core says they are, and passes, because they
were. The disagreement was between what the picture IMPLIED about the
geometry and what the geometry was -- a channel neither check covers, and one
only a human noticed (RULES: convergent evidence; the trace saying ok means
the verb dispatched, not that anyone saw the right thing).

WHAT IT DOES

Reads the pocket chords from the app's OWN log -- TableView publishes them at
startup -- so this file keeps no copy of core/Table's construction. A checker
carrying its own geometry would agree with a stale boundary and pass while the
picture was wrong, which is the drift that made the rack scenery until s3 and
the pocket scenery until s6.

Then, for each pocket, it walks pixels along the outward normal from well
inside the chord to well outside and finds where the near-black throat starts.
Inside the chord is a failure: that is table the solver will not pot from.

USAGE
  verify_pockets.py FRAME.png SLATE.log
"""
import re
import sys

try:
    from PIL import Image
except ImportError:
    sys.exit("verify_pockets: needs python3-pil")

sys.path.insert(0, __file__.rsplit("/", 1)[0])
from verify_render import find_cloth, TABLE_LENGTH        # noqa: E402

# How far inside the chord a drawn void is tolerated. Not zero: the throat is
# antialiased and the sample step is finite, so the chord pixel itself may be
# part dark. One millimetre is far below the scale of the bug this catches
# (34 mm) and far below a ball radius.
TOLERANCE_M = 0.001
STEP_M = 0.001
THROAT_LUMA = 30.0


def parse_pockets(logtext):
    """Pocket chords, as the APP published them. [(index, ax, ay, bx, by, nx, ny)]"""
    out = []
    pat = re.compile(
        r"pocket (\d+) chord "
        r"(-?\d+\.\d+) (-?\d+\.\d+) (-?\d+\.\d+) (-?\d+\.\d+) "
        r"normal (-?\d+\.\d+) (-?\d+\.\d+)")
    for m in pat.finditer(logtext):
        out.append(tuple([int(m.group(1))] + [float(m.group(i)) for i in range(2, 8)]))
    return out


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    img = Image.open(sys.argv[1]).convert("RGB")
    with open(sys.argv[2], errors="replace") as fh:
        pockets = parse_pockets(fh.read())

    if not pockets:
        sys.exit("verify_pockets: no pocket geometry in the log -- "
                 "is this an s7 or later build?")

    box = find_cloth(img)
    if not box:
        sys.exit("verify_pockets: could not find the cloth")
    x0, y0, x1, y1 = box
    scale = (x1 - x0) / TABLE_LENGTH
    cx, cy = (x0 + x1) / 2.0, (y0 + y1) / 2.0
    px = img.load()
    w, h = img.size

    def to_px(mx, my):
        return int(round(cx + mx * scale)), int(round(cy - my * scale))

    def luma(c):
        return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]

    fails = 0
    worst = None
    for idx, ax, ay, bx, by, nx, ny in pockets:
        mx, my = (ax + bx) / 2.0, (ay + by) / 2.0
        edge = None
        d = -0.060
        while d <= 0.060:
            ix, iy = to_px(mx + nx * d, my + ny * d)
            if 0 <= ix < w and 0 <= iy < h and luma(px[ix, iy]) < THROAT_LUMA:
                edge = d
                break
            d += STEP_M

        if edge is None:
            print(f"  FAIL  pocket {idx}: no drawn void found along its normal")
            fails += 1
            continue

        if worst is None or edge < worst:
            worst = edge

        if edge < -TOLERANCE_M:
            print(f"  FAIL  pocket {idx}: the drawn void reaches "
                  f"{edge * 1000:.1f} mm INSIDE the mouth chord -- "
                  f"balls will look potted where the solver has slate")
            fails += 1
        else:
            print(f"  ok    pocket {idx}: void starts {edge * 1000:+.1f} mm "
                  f"from the chord")

    print(f"\n{len(pockets)} pocket(s) checked, worst edge "
          f"{worst * 1000:+.1f} mm, {fails} failure(s)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

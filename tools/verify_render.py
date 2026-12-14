#!/usr/bin/env python3
"""verify_render.py -- assert the framebuffer agrees with the solver.

REBUILT IN s6. The original was written in s3 and has now failed to arrive in
the session zip four times running (s4, s5, s6, and the s3->s4 handoff that
first noticed). Each time it was rebuilt by hand as a throwaway; this copy is
checked in under tools/ so the next session inherits it instead of rewriting
it. If you are reading this in s7, it worked.

WHAT IT PROVES, and why it is not a screenshot diff:

  A screenshot diff tells you the picture changed. It cannot tell you whether
  the picture is RIGHT, and it fails the moment a font or a theme moves. This
  asserts the thing that actually matters -- that the renderer drew each ball
  where the CORE said it was -- by recovering the viewport from the drawn cloth
  and then checking pixels at solver-reported coordinates.

  That exercises the whole chain: core -> solver -> viewport -> Cairo ->
  framebuffer. A viewport bug, an axis flip, a stale copy of the ball list, a
  ball drawn from a private duplicate of the geometry -- all of them show up
  here and none of them show up in the trace (CANON: convergent evidence; the
  trace saying "ok" means the verb dispatched, not that anyone saw it).

INPUTS
  a PNG of the app window, and the app's own log. The log carries the final
  positions the solver produced, published by TableView::shoot, so this script
  never restages a demo -- restaging would put the shot's definition in two
  places and let them drift, which is the bug that made the rack scenery until
  s3 and the pockets scenery until s6.

USAGE
  verify_render.py FRAME.png SLATE.log
"""
import sys
import re

try:
    from PIL import Image
except ImportError:
    sys.exit("verify_render: needs python3-pil")

# Table geometry, mirrored from core/Units.hpp. The ONLY duplicated constants
# in this file, and they are the two that define the mapping being recovered.
TABLE_LENGTH = 2.54
TABLE_WIDTH = 1.27
BALL_RADIUS = 0.028575


def find_cloth(img):
    """Recover the cloth rectangle: the largest green-dominant region.

    The cloth is the one large area where green clearly leads red and blue.
    Rails are brown (red leads), pockets near-black, HUD text grey.
    """
    w, h = img.size
    px = img.convert("RGB").load()

    def is_cloth(c):
        r, g, b = c
        return g > 60 and g > r + 25 and g > b + 25

    # DENSITY, not presence. A bounding box over every green-ish pixel is
    # wrong: the HUD text and the button highlights contribute a handful of
    # stray pixels well outside the cloth, and they drag the box out far enough
    # to break the aspect check by five percent. A row belongs to the cloth
    # only if a good fraction of it IS cloth.
    row_counts = [sum(1 for x in range(0, w, 2) if is_cloth(px[x, y]))
                  for y in range(h)]
    col_counts = [sum(1 for y in range(0, h, 2) if is_cloth(px[x, y]))
                  for x in range(w)]
    if not row_counts or max(row_counts) < 20:
        return None

    def span(counts):
        thresh = 0.5 * max(counts)
        idx = [i for i, c in enumerate(counts) if c >= thresh]
        return (min(idx), max(idx)) if idx else None

    rs, cs = span(row_counts), span(col_counts)
    if not rs or not cs:
        return None
    return cs[0], rs[0], cs[1], rs[1]


def parse_finals(logtext):
    """Pull the last shot's final ball positions out of the app log."""
    pat = re.compile(r"final ball (\d+) (POCKETED|ON) (-?\d+\.\d+) (-?\d+\.\d+)")
    shots = []
    current = []
    for line in logtext.splitlines():
        if "shot:" in line:
            if current:
                shots.append(current)
            current = []
        m = pat.search(line)
        if m:
            current.append((int(m.group(1)), m.group(2) == "POCKETED",
                            float(m.group(3)), float(m.group(4))))
    if current:
        shots.append(current)
    return shots[-1] if shots else []


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    frame, logpath = sys.argv[1], sys.argv[2]

    img = Image.open(frame)
    box = find_cloth(img)
    if not box:
        sys.exit("verify_render: FAIL -- could not find the cloth in the frame")
    x0, y0, x1, y1 = box

    # The cloth is measured cushion-nose to cushion-nose, so its drawn extent
    # IS the playing surface. Two independent scales fall out of it, and their
    # agreement is the first assertion: if the viewport ever stopped preserving
    # aspect, these would part company.
    sx = (x1 - x0) / TABLE_LENGTH
    sy = (y1 - y0) / TABLE_WIDTH
    aspect = (x1 - x0) / (y1 - y0)
    print(f"cloth px: ({x0},{y0})-({x1},{y1})  scale {sx:.2f}/{sy:.2f} px/m  "
          f"aspect {aspect:.3f} (true {TABLE_LENGTH / TABLE_WIDTH:.3f})")

    fails = 0
    if abs(aspect - TABLE_LENGTH / TABLE_WIDTH) > 0.05:
        print("  FAIL  the drawn cloth is not the table's aspect ratio")
        fails += 1

    scale = 0.5 * (sx + sy)
    cx, cy = 0.5 * (x0 + x1), 0.5 * (y0 + y1)

    def to_px(mx, my):
        # +x toward the foot rail (right), +y toward the left rail (UP on
        # screen), so the y axis flips.
        return cx + mx * scale, cy - my * scale

    finals = parse_finals(open(logpath, errors="ignore").read())
    if not finals:
        sys.exit("verify_render: FAIL -- no final positions in the log")

    rgb = img.convert("RGB").load()
    w, h = img.size

    # WHAT MARKS A BALL. The first version of this check asked "is this patch
    # something other than cloth", and it failed on ball 6 -- the GREEN ball,
    # RGB (20,112,58) against cloth (25,107,71). Two colours that close are not
    # separable by a threshold, and the failure looked exactly like a render
    # bug: one ball out of sixteen not drawn where the solver put it.
    #
    # It was the harness. TableView::draw_ball puts a bright core on EVERY ball
    # -- a white number patch at 0.42R for the numbered ones, and a near-white
    # body for the cue -- so brightness at the centre is the marker that does
    # not depend on the ball's colour at all. Cloth sits near luminance 87, the
    # rails and pocket throats lower, the amber pocket ring at 195; a ball's
    # core is above 240.
    def luminance(c):
        r, g, b = c
        return 0.2126 * r + 0.7152 * g + 0.0722 * b

    def ball_core_pixels(px_, py_, rad):
        n = 0
        step = max(1, rad // 4)
        for dy in range(-rad, rad + 1, step):
            for dx in range(-rad, rad + 1, step):
                if dx * dx + dy * dy > rad * rad:
                    continue
                x, y = int(px_ + dx), int(py_ + dy)
                if 0 <= x < w and 0 <= y < h and luminance(rgb[x, y]) > 210:
                    n += 1
        return n

    on_table = potted = 0
    for bid, pocketed, mx, my in finals:
        px_, py_ = to_px(mx, my)
        if not (0 <= px_ < w and 0 <= py_ < h):
            print(f"  FAIL  ball {bid} maps outside the frame")
            fails += 1
            continue

        rad = max(3, int(BALL_RADIUS * scale * 0.38))
        core = ball_core_pixels(px_, py_, rad)
        drawn = core >= 2

        if pocketed:
            potted += 1
            # A pocketed ball must NOT still be drawn. This is a real assertion,
            # not a note: draw_balls() skips pocketed balls, and if that skip
            # were ever lost the ball would go on being painted at the mouth it
            # left through, which is precisely the renderer showing something
            # the solver does not believe.
            if drawn:
                print(f"  FAIL  ball {bid} is POCKETED but is still drawn at "
                      f"({mx:.3f}, {my:.3f})")
                fails += 1
            else:
                print(f"  ok    ball {bid} POCKETED at ({mx:.3f}, {my:.3f}) "
                      f"-- correctly not drawn")
        else:
            on_table += 1
            if drawn:
                print(f"  ok    ball {bid} drawn at solver position "
                      f"({mx:.3f}, {my:.3f}) -> px ({px_:.0f}, {py_:.0f})")
            else:
                print(f"  FAIL  ball {bid} NOT drawn at solver position "
                      f"({mx:.3f}, {my:.3f}) -> px ({px_:.0f}, {py_:.0f})")
                fails += 1

    print(f"\n{on_table} ball(s) on the table, {potted} pocketed, {fails} failure(s)")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())

# Slate

A pool game for GNOME, built the house way: an exact, deterministic physics
core with no toolkit on its link line, and heads that draw it.

A slate is the bed of a pool table — the flat truth under the cloth. That is
what `slate_core` is. Everything else is surface.

## Why it exists

There is no modern pool game in the GNOME catalogue. The prior art is all one
era — FooBillard, BillardGL, nongnu Billiards — OpenGL projects from roughly
2001 to 2012, unmaintained, nothing GTK4, nothing in Circle. Meanwhile the
physics of pool is genuinely interesting and almost entirely solvable in closed
form, which makes it a better engine project than most games.

## The shape

Four layers, three seams, and the seams are the design:

```
  slate_core  (physics)   no gtkmm on the link line, headless-testable
       |
       |  an ORDERED EVENT LIST  <-- the seam the rules read
       v
  slate_rules (8-ball)    turn order, groups, fouls, called pocket, win
       |                  touches no coordinate, structurally
       v
  slate_game  (a match)   a rack seed + a list of (Strike, Call), replayed
       |                  where the rules and the coordinates finally meet.
       |                  ONE step() plays a turn: a live game and a replayed
       |                  file are the same computation, not two of them
       |
       |  slate_cue       pointer -> aim, drag -> speed, ball face -> tip.
       |                  The arithmetic of a head, with no toolkit in it.
       v
  ui          (GTK4)      Cairo diagnostic head today, GLArea head later
```

Each seam is enforced by the build graph rather than by review: `slate_core`
has no gtkmm on its link line, `slate_rules` links the core and the core does
not link back, and `slate_game` links both while neither links it. The rules
module can still be trusted not to have grown a coordinate because it has
nowhere to get one from.

The physics knows nothing about 8-ball. The rules never touch a coordinate.
"The cue ball struck the 3 before it touched a cushion" is a fact about
*order*, and order only survives if the physics publishes it — so the contract
is an event list, not a state diff.

## Build & run

```
./build.sh
./build/slate_selftest     # the GTK-free core: 490 pass / 0 fail
./build/slate              # the app
./tools/smoke.sh           # build + selftest + headless render check
```

Install for your user (`~/.local`, no sudo), with a launcher and icon in the
GNOME overview; `--system` puts it in `/usr/local` instead:

```
./install.sh               # builds ./build, skips the selftest, installs
./uninstall.sh             # removes exactly what install.sh wrote
./uninstall.sh --purge     # ...and your saved match
```

Deps for the app: `libgtkmm-4.0-dev libspdlog-dev cmake g++`.
Extra deps for `tools/smoke.sh`: `xvfb xdotool imagemagick python3-pil`.

The core deliberately builds and tests **without them**. If gtkmm is absent
CMake skips the app target and says so; the seam being real is what makes that
possible, and it is the same property that will let an AI player call the
engine with no screen attached.

## What s1 is

One ball, solved exactly.

- Closed-form solver over the motion states: sliding is a parabola, rolling is
  a straight line, and the transition time between them is exact. No
  integrator, no timestep, nothing that reads a clock.
- 58 headless assertions against **analytic** results — including the 5/7 stun
  ratio, which holds independent of every constant in the project.
- A Cairo table view that samples the same closed form off the frame clock and
  draws the predicted path and transition markers alongside the moving ball.

The three buttons — Stun, Draw, Follow — are the same three shots three
selftest sections assert numerically. The suite proves them; the view lets you
see them. Neither channel validates alone.

## What s1 is not

No cushions, no collisions, no pockets, no english, no jumps. Those are named
in the vocabulary (`MotionState`, `EventType`) and assert rather than
pretending. `docs/physics-notes.md` states each as a decision with its reason.

The demo shot runs down a lane clear of the rack on purpose: drawing a ball
travelling *through* fifteen others would be the renderer showing something the
solver does not model, which is the failure this project exists to catch.

## What s2 m1 adds

Balls that hit each other.

- **The quartic.** Both implemented motion states have constant acceleration,
  so a ball's centre traces a quadratic and a pair's squared separation is a
  quartic in `t`. Contact is its earliest root on the closing side.
- **The impulse.** Frictionless, along the line of centres, with restitution.
  From which the **90-degree tangent rule** falls out exactly at `e = 1`,
  independent of mass, radius, friction and cut angle — the collision-world
  counterpart of the 5/7 stun result, and asserted the same way.
- **The n-ball solver.** `simulate()` finds the earliest event across all balls
  and all pairs. `roll_out()` is now a four-line wrapper around it rather than
  a second implementation, so all 58 of s1's assertions became the regression
  net for the new solver.
- **A timeline.** Every ball's state at every event, so the renderer keeps
  sampling a pure function of `t` and still does not own time.

Follow and draw survive a collision without being modelled: the impulse leaves
spin alone, so a cue ball arrives off the rolling manifold and its own friction
curves it. The tangent line is a momentary truth in Slate for the same reason
it is one on a real table.

## What s3 m1b adds

The view on the multi-ball solver — and with it, the first shot Slate can draw
that s1's architecture could not have drawn at all.

- **The rack is live.** It was previously a private copy inside `TableView`
  that the solver never saw: scenery that could not be hit, and free to drift
  from whatever the core actually simulated. Both the drawn arrangement and the
  simulated one now come from `core/Rack`, extracted at its second occurrence.
- **Sampling is `Shot::state_at(t)`** over a timeline of every ball, not
  `evolve(launch, t)` over one. The cue ball no longer has a privileged path
  through the renderer, and the s1 property survives intact: what is on screen
  is a pure sample, never stored back.
- **A Break button**, which is the visual counterpart of the selftest's break
  section — 195 events and 69 collisions, on screen.
- **`tools/smoke.sh`**, which builds, runs the headless selftest, launches the
  app under a virtual X server, fires every shot, and then asserts that the
  rendered framebuffer agrees with the solver's own final positions. Not a
  substitute for a human looking at it; a way to catch the disagreements a
  human would have to be lucky to notice.

The break is deliberately soft (2 m/s). At a realistic 7 m/s the same shot runs
for 37.9 simulated seconds and puts a ball 71 metres from the table, because
without cushions the only thing that stops a ball is rolling friction. Even at
2 m/s one ball still leaves the table — the render check reports it rather than
quietly passing. That is the argument for what comes next, made visible.

## What s4 m2a adds

English — live, decaying, and for the first time able to change what a shot
*is*.

- **`w.z` is a real quantity.** It drains under spinning friction in every
  motion state, exactly, with a floor at zero so a spent ball cannot spin back
  up the other way. `classify()`'s assert against english is gone; the
  `Spinning` state it was guarding is now implemented rather than a hole.
- **A shot can outlive the ball.** A rolling ball reaching `v == 0` with
  english left publishes `RollToSpin`, not `RollToStop`, and the shot runs on
  until the spin is spent. That distinction is the one enum member added to
  the event vocabulary since it was designed, and it is added rather than
  folded in because the rules module reads "stop" as "this ball is finished".
- **English still bends no path, and the suite proves it.** Two shots
  identical but for their side spin agree in position, velocity and rolling
  spin **bit for bit**. That is not a tolerance check; `w.z` is mathematically
  decoupled from the slide/roll dynamics, and the assertion is written to fail
  if it ever stops being.
- **`mu_spin = 0.044` was checked against the paper before being trusted.** It
  is Marlow's measured value, carried through Leckie & Greenspan. It had sat
  unused and unverified since s1. The same check found that `mu_roll` does
  *not* match its source — see `docs/physics-notes.md`.
- **An English demo**, which is a *stop shot* — because on a free table the
  Spinning state turns out to be unreachable from a cue strike at any speed,
  by a factor of 8.8 that is independent of how hard the ball is hit. Only a
  collision can park a ball while leaving its spin.

**199 pass / 0 fail.**

## What s5 m2b adds

Cushions — the table boundary, and the end of balls rolling a hundred metres
into free space.

- **The rail is a rigid-body impulse.** `resolve_ball_cushion` applies Han
  2005's frictional-restitution contact at a point `ε` above the ball centre,
  derived from first principles rather than transcribed. Kiefl's *published*
  closed form of Han injects energy — a no-spin ball rebounds at `(1+e)v`
  instead of `ev` — which the plane-detection assert caught on the first run.
  The impulse form is self-checking: energy cannot increase, and the selftest
  asserts it does not across a sweep of angle and spin.
- **English transmits at the rail.** Unlike the frictionless ball-ball impulse,
  the rail contact reads spin: a ball's `ω.z` deflects its rebound sideways and
  the deflection reverses with the english. That is the whole reason the model
  is Han and not a sign flip on the normal component, and it is the first place
  `ω.z` changes an outcome rather than merely decaying.
- **Detection is the collision *plane*** — a quadratic, which `core/Poly` eats
  as a degenerate quartic with no new machinery. For a ball on the cloth the
  plane is exact, not an approximation, because the only case it gets wrong
  (an airborne ball clearing a rail) asserts if reached.
- **`core/Cushion` is a list of segments.** Four rails as data; m3 adds the six
  pocket jaws as more entries with no change to the detection code.
  `simulate()` gained a rails parameter — which table the shot is on — so the
  free-space analytic assertions run on an infinite plane while the break and
  demos run on the real one.
- **The break is firm again.** At 7 m/s the balls now stay on the table
  (before cushions the same break put a ball 71 m into free space). A **Bank**
  demo banks a ball with english off two rails, and the rendered rail-hit
  markers were verified to land at the solver's contact points.

**225 pass / 0 fail.** The into-slate `v_z` Han produces is discarded — the
planar answer, "the slate absorbs it," named rather than silent.

## What s6 m3 adds

Pockets — and with them a table edge that is finally a **closed boundary**
rather than four walls.

- **The boundary is one loop.** `core/Table` holds the playing surface's
  outline as twelve edges that strictly alternate cushion and pocket mouth:
  six rails (the short ones whole, the long ones cut in two by their side
  pockets) meeting at twelve vertices. `core/Cushion` and `core/Pocket` derive
  every normal, offset, extent and jaw tip from it, so a rail cannot disagree
  with the pocket that ends it — consecutive edges share an endpoint by
  construction, and the selftest asserts the closure anyway.
- **The plan said the detection code would not change. It was wrong, twice.**
  `Cushion` had no extent, so a segment could not be expressed at all: a ball
  fired dead at a side pocket rebounded off an unbroken rail plane. And the
  jaw tips turned out to be genuinely exposed — 20.2 mm at a corner, 28.6 mm
  at a side — where the handoff expected the capture region to swallow the
  ball first. Both were measured before the milestone was spent, which is the
  m2b lesson applied on schedule.
- **A jaw tip is a cushion whose normal turns with the contact.** Kiefl's
  zero-radius circular segment, detected as `|r(t) − tip| = R` — a quartic,
  which `core/Poly` eats with the same bracketing that finds ball-ball
  contact — and resolved by the unchanged Han impulse. So a clipped ball
  deflects by an angle that depends on where it was clipped, and rattling in
  the jaws falls out rather than being modelled.
- **The effective pocket is geometry, not a parameter.** Because the tips are
  real, a ball centre can only cross a mouth through the stretch they leave
  open — the mouth less one ball diameter. At a corner that is *exactly* one
  ball diameter, because the WPA corner mouth (4.5 in) is exactly two. The
  suite asserts the number rather than computing it.
- **Nothing leaves the table.** Every shot now ends with the ball potted or on
  the cloth; there is no third outcome, because there is no gap for one to
  happen through. 144 shots swept from the centre: 30 potted, 114 up, 0 escaped.
- **A Pot demo**, and pocket geometry the renderer reads from the core.
  `TableView` had carried its own six hand-written pocket positions since s1 —
  scenery that could not be hit, exactly the shape s3 removed from the rack.
  It is gone; the rails, mouths and jaw tips on screen are the solver's.

**261 pass / 0 fail.** `tools/` is rebuilt and checked in.

The view got the legibility pass that a table full of balls needed: the cloth
is a centre-bright gradient with a fixed-seed noise tile for tooth (a flat fill
gives a ball's edge nothing to be measured against), balls have a soft radial
drop shadow and a proper specular highlight instead of a flat pale disc, and
**potted balls appear in a tray along the top rail** — solids left, stripes
right, the 8 between them, a scratch named separately. The grouping is by
GROUP, not by player: `slate_core` has no concept of a player until the rules
module lands, and a renderer that invented an owner would be showing something
the solver does not know.

## What s7 adds so far

**A rack a person made.** Every rack until now was a lattice — fifteen centres
placed analytically, every pair the same fifth of a millimetre apart, the back
row exactly parallel to the foot rail. `RackSpec` now carries a per-ball
placement error, an offset off the foot spot and a rotation out of parallel,
and `human_rack(seed)` supplies plausible magnitudes. It is not decoration:
which pairs are actually touching is what decides how a break propagates, and
that is a property of the arrangement rather than of the physics.

- **The no-overlap invariant holds by construction.** Two neighbours displaced
  towards each other close their gap by up to twice the jitter, so the row
  spacing carries `2 * jitter` and the worst case any pair can reach is the
  floor. Which forces the model's one honest consequence: a rack cannot be both
  randomly placed and everywhere touching. **Imperfection and tightness are the
  same axis** — a badly racked triangle is a loose triangle, which is exactly
  why it breaks badly.
- **Determinism is not spent, because the seed is an input.** The core still
  never reads a clock and never draws a number it was not handed. Randomness
  lives one layer up, which picks a seed per rack and *logs* it — so every
  break is different and every break is replayable. The generator is a written
  -out splitmix64, because the standard leaves
  `std::uniform_real_distribution` implementation-defined and the same seed
  could otherwise build two different racks on two toolchains.
- **The Break button breaks a different rack every press**, numbered on the HUD
  and recorded in the log.
- **A prediction, falsified.** Rack variance was predicted not to make the
  break pot, on the arithmetic that a millimetre cannot bridge loose end 6's
  185 mm shortfall to the nearest mouth. Of fifty human racks, **seven potted
  an object ball and none scratched** — because a break is not a linear
  perturbation of one trajectory, and "the break pots nothing" was a fact about
  the symmetric test case rather than about breaks. See
  `docs/physics-notes.md`.

**The rules module.** `slate_rules` — a second GTK-free library that links
against the core, while the core does not link against it, so the seam the
diagram draws is enforced by the build graph rather than by review. It reads
`core::ShotResult` and touches no coordinate, because `ShotResult` does not
*contain* one.

- **Two halves, not one pass.** `read_shot()` turns an event list into a
  `ShotReport` — first contact, how many distinct balls reached a cushion
  after it, pots in order, scratch, the 8 — and knows nothing about players or
  groups. `adjudicate()` reads that report against a `GameState` under a
  `RuleSet` and returns a `Verdict`. The reader is game-agnostic; only the
  adjudicator knows it is playing 8-ball.
- **WPA ships as the default, with the ruleset as data.** House rules are a
  `RuleSet` value, not a fork through the module: slop counts, the 8 on the
  break wins, the break assigns groups, ball in hand anywhere. The suite plays
  the same scripted game through both and asserts the outcomes differ.
- **Order is the whole thing.** A legal break needs four *distinct* balls to a
  cushion, so the report carries the count rather than a flag; a cushion
  *before* contact does not satisfy the rail rule; the 8 is judged before
  groups are assigned, because a game that ended does not care what the shot
  would have assigned.
- **A game is a fold.** `adjudicate()` is pure — a game is a list of
  (call, `ShotResult`) pairs and a replay is a fold over it, which is the
  physics' replayability carried up one layer intact.

**A pocket that was 34 mm too big, on screen only.** Reported from play: balls
that look like they sit over a pocket's opening do not drop. The solver was
right — across 200 breaks, zero of 3164 resting balls finished with a centre
past a mouth line — and the renderer was drawing the dark throat as a disc that
reached 34 mm back across the mouth chord at a corner and 36 mm at a side,
further than a ball radius. Balls resting legitimately on the cloth were drawn
inside a hole. The throat is now clipped to the chord, so the drawn edge of the
void and the capture test are the same line, and `tools/verify_pockets.py`
asserts it from the app's own published geometry every smoke. A ball
overhanging a mouth with its centre still on cloth is a *hanger*, and it stays:
a rigid ball is supported by the point beneath its centre.

It does **not** fix the symmetric-break defect; it stops the degenerate case
being the one on screen. That distinction is asserted in the suite rather than
left in a comment.

**324 pass / 0 fail.**

## What s8 adds

**The strike.** The one moment where a person meets the table, as a value.

Every shot in Slate used to be a hand-staged pair of `Vec3`s in
`TableView::shoot()` — which made the single most important input to the whole
system the one input that was neither a value, nor checkable, nor reproducible,
nor expressible by anything but a recompile.

- **`core/Strike` is `{ aim, speed, vert, side }`.** An impulse along the cue at
  a point on the ball, and everything else falls out of those two facts. Aim is
  an *angle*, so an invalid strike is inexpressible rather than merely rejected,
  and "perturb the aim by a degree" is addition. Tip offsets are in fractions of
  the ball radius, which makes every bound a pure number.
- **`speed` is the ball's, not the cue's** — going the other way needs cue mass
  and tip mass, which are not in this project. **Squirt** lives in that same
  missing model and is named as a decision rather than left as a silence.
- **Natural roll is exactly 2/5 of a radius**, independent of mass, radius,
  friction and speed: the third member of the family that holds the 5/7 stun
  ratio and the 90-degree tangent rule.
- **The model reproduces a number from four sessions ago.** s4 recorded maximum
  english as ≈ 43.7 v rad/s, derived from a cue model that did not exist in the
  code. `5/(4R)` is 43.7445. Two derivations, one number, now asserted.
- **`strike_of()` is the inverse**, because round-trip fidelity is
  non-negotiable and a forward map without its inverse is half a pump. Worst
  round-trip error over a 324-point sweep: 8.9e-16.

**A cue strike cannot make the cue ball come back — and three of six demos were
never shots.** The post-slide rolling velocity is `(5J/7m)(1 + vert)`, so it is
non-negative *everywhere on the ball* and reaches zero only at the very bottom,
where the impulse is tangential. Real draw is a post-collision phenomenon: the
object ball takes the velocity, the frictionless impulse leaves the backspin.

Recovering the strike behind each staged demo found that **draw needed the tip
two radii below centre** — not past the miscue limit, off the ball — and that
follow and english were both past it too. Nothing could have noticed: the
selftest asserted what those shots *do* (correctly), `verify_render.py` asserted
they are drawn where the solver says (correctly), and both were green while the
picture showed a shot no cue can make, because no check owned the question of
whether an initial condition was *reachable*. All six demos are strikes now, the
draw demo draws off an object ball the way a real one does, and the audit is in
the suite rather than in a comment.

This is the same shape and the same fix as s4's English demo, which was
restaged as a stop shot when the arithmetic said `MotionState::Spinning` was
unreachable from a cue strike. Second instance of one lesson: **a state can be
implemented, correct, and still unreachable through the path you assumed.**

**The game file.** `slate_game` — a third GTK-free library, because a match
needs both halves and neither existing one will take it: the core knows no game,
and the rules deliberately know no coordinate, while a rack seed and a
ball-in-hand placement are coordinates.

```
a rack seed  +  an ordered list of (Strike, Call)  =  the entire match
```

- **A match stores what was done and recomputes what happened.** No `ShotResult`
  is ever written down — that would be storing a derived quantity beside the
  thing it derives from, free to drift, which is the shape of bug that made the
  rack scenery until s3 and the pockets scenery until s6. A stored result can
  disagree with the solver; a recomputed one cannot.
- **A four-turn match is 393 bytes** of readable, diffable text, and it replays
  bit for bit — every event of every shot.
- **The counterfactual is free.** Perturb one strike by a degree and replay:
  the same rack, the same everything, one aim moved. A 135-event break becomes
  a 76-event break. A real table can never do that.
- **Malformed matches are refused, not repaired.** Ball in hand owed with no
  placement recorded, a placement the rules never granted, a tip that is not on
  the ball — each stops the replay with a reason, because a match that invented
  a coordinate would replay cleanly and silently be a different game.
- Doubles are written at 17 significant digits. At 15 a match would replay
  *almost* identically, which is worse than failing: the divergence would
  surface thirty collisions into a break looking exactly like a physics bug.

**The break is illegal 22% of the time.** Of 200 human racks broken dead centre
at 7 m/s, 44 drive fewer than the four *distinct* balls to a cushion that WPA
requires; 32 pot something. Nothing is wrong — it is a statement about the
staging, not the solver — but it is the first number that could only have come
from the two halves of the architecture reading each other.

**373 pass / 0 fail.**

## What s9 adds

**A cue.** A person can finally produce a `Strike`, which is the one thing eight
sessions of physics had no way to receive.

Point at the table to aim, drag back along the aim line to set the speed, let go
to strike. A ball-face widget beside the table places the tip. The three controls
are independent because that is what a cue is: aim is a DIRECTION and says
nothing about power, the backswing is a DISTANCE and says nothing about
direction, and the tip is the one control that is not about the table at all.

- **`slate_cue` is a fourth GTK-free library**, and it exists for the same
  reason the other three do: a seam worth putting in the build graph. It holds
  the arithmetic between a pointer and a `Strike` -- and `Viewport`, which moved
  out of `TableView.hpp`. That struct spent five sessions as the one place the
  px-per-metre factor lives AND the one place the suite could not reach, because
  its *header* included gtkmm even though nothing in it ever did. It was checked
  by an assert that runs only when a window is open. **The arithmetic of a head
  is not the head.**
- **The aim line is the solver's own answer.** `core::simulate_to_first_contact`
  is `simulate()` told where to stop, and `cue::play(..., Extent)` makes the
  difference between what the player is SHOWN and what HAPPENS a single
  parameter. The alternative -- a ray and a circle in the renderer -- is a
  second model of the table, which is the exact shape that made the rack scenery
  until s3, the pockets scenery until s6 and the pocket throat 34 mm too wide
  until s7. Here the picture cannot disagree with the physics, and the suite
  states it as a number: the preview's events are a strict prefix of the shot's
  and the ghost ball is bit-identical to the shot's own position.
- **The path before first contact is exactly straight**, which is why the aim
  line can be drawn as a polyline through keyframes. Not an approximation: for a
  level cue strike the contact-point velocity `u = v + R(z x w)` is parallel to
  the aim for *every* legal tip offset, so sliding friction has no lateral
  component. Worst measured deviation over a sweep: 3.3e-16 m.
- **The table persists.** Where the balls stop is where the next shot starts.
  One line, and everything it needed was already built -- the shot is
  deterministic, the final positions are a value, and the renderer never stored
  anything back that could disagree with them. A scratch respots on the head
  spot: the crude version, named as one. What is on screen is a practice table,
  not an adjudicated game.
- **The head cannot produce a miscue**, because the outcome of one is not
  modelled. A tip past the limit is projected onto it, keeping its direction --
  and landing *inside* it, since "on the limit" and "never past the limit" are
  not the same requirement in floating point. The suite found that: the
  assertion that the clamp lands ON the limit passed while the assertion that no
  face point miscues failed. Two assertions, two properties, and the
  disagreement was the signal.

**412 pass / 0 fail.**

Two things the smoke learned, both structural:

- **Actions have accelerators now**, because the harness had always clicked
  pixel coordinates guessed from the window width. Adding one row to the body
  re-seated every button, the click meant for Reset landed on Pot, and the step
  after it aimed across a table it believed had just been re-racked. A key is an
  address; a pixel is a guess about where an address is drawn.
- **`SLATE_TRACE=view,physics` turns an area up from outside.** The runtime
  toggle was a menu item, which is the right affordance for a person mid-session
  and useless to a script: by the time it could click, the thing it wanted to
  watch has happened.

## What s10 adds

**A game you can play, save, reopen and watch back.** The strike a person makes
is now a recorded turn, and the file it goes into is the same few hundred bytes
s8 designed.

The architecture is one sentence: **the live game IS the replay.** There is
exactly one function that plays a turn --
`step(Position&, const Turn&, const RuleSet&)` -- and `replay()` is a fold over
it while `Session::play()` is one call plus an append. The obvious build would
have been a session that keeps the game as a person plays and a replay that
reconstructs it from a file; that is two implementations of one thing, and this
project has paid for that shape four times (the rack was scenery until s3, the
pockets until s6, the drawn pocket throat was 34 mm too wide until s7, and the
aim preview was one refactor from being a straightedge in s9).

- **No match containing a scratch could ever be replayed, and s10 is what
  noticed.** The inherited `replay()` applied a ball-in-hand placement by
  overwriting an existing cue ball -- and after a scratch there is none, so it
  failed with "no cue ball on the table". The one situation ball in hand exists
  for was the one situation it did not work in. Nothing caught it because both
  inherited placement assertions measured a REFUSAL (a missing placement, an
  ungranted one) and neither measured the feature working. Nothing had ever
  played a real game, so the happy path had never been walked. Same family as
  s8's "three of six demos were never shots": correct-looking, asserted-about,
  and unreachable through the path everyone assumed.
- **The scratch respot is gone rather than improved** (loose end 11). s9's head
  put a scratched cue ball back on the head spot -- a view holding an opinion
  about a rule, and the opinion was wrong, because a scratch is ball in hand.
  The fix was not a better rule in the head; it was no rule in the head.
- **Undo is free and is the fold run one turn shorter** (loose end 12). Nothing
  is remembered, so nothing can be remembered wrongly.
- **The 8 respots clear of an occupied foot spot** (loose end 9), on the long
  string, towards the foot rail first, which is what WPA says.
- **The ghost cue ball is coloured by the predicate that refuses the turn.**
  `check_placement()` is what the head draws with and what `step()` refuses on,
  so the picture the player places by cannot disagree with the answer they get
  -- s9's aim-line argument, one layer up.
- **The called ball is the solver's own answer**: the preview already knows
  what the cue ball meets first, so the head cannot show you aiming at the 3
  and record a call on the 5.
- **The demos are disabled during a match** (loose end 13), because a demo
  stages an arrangement directly and would leave the drawn table and the
  recorded match describing different games.
- **A player with no screen.** `naive_turn()` aims at the nearest legal ball
  and places the cue ball when it is owed. It is a bad player and that is not
  the point: it is a player by the only definition this codebase has ever used
  -- a function that ends in a `Turn` -- and the suite plays 40 whole games
  with it, which is the first time anything in Slate has been tested over
  inputs nobody staged.

**461 pass / 0 fail.**

A second lesson for the harness, and it is s9's own, one session later:

- **A widget that cannot be addressed by key must PUBLISH where it is.** s9
  gave the actions accelerators after a click meant for Reset landed on Pot.
  s10 added one row to the shell's body, every widget re-seated again, and the
  smoke's guessed coordinate for the ball-face widget landed *below* the face
  centre instead of above it: a correct build reported "that is not follow".
  The widget now publishes its face in root coordinates, and the harness
  measures the window-to-widget inset from the app's own numbers rather than
  hardcoding one -- which is `verify_render.py`'s discipline (recover the
  mapping, never assume it) applied to input instead of output.
- **A check that reads a stale value is worse than one that fails.** The first
  corrected click was aimed 1.5 radii above centre, which is off the top of the
  widget; it hit a sibling, the face reported nothing, and the comparison
  silently used the previous line and PASSED on a five-pixel artifact. The
  address and the mapping are now two assertions, because they are two
  properties.

## What s11 adds

**A player that is actually trying** — and the discovery that potting everything
you can see is not the same skill as running out.

s10's `naive_turn()` aims at the nearest legal ball and calls nothing, so under
WPA it can never keep the table. `game::plan()` is the same seat with a
different occupant: it aims at a POCKET and NAMES it. On the same eight seeds,
under the same rules and the same turn cap:

|  | naive | planner |
|---|---|---|
| games finished | 4 of 8 | **8 of 8** |
| turns to do it | 320 | **127** |
| pockets named | none | **89 named, 89 filled** |

- **Geometry proposes, the solver disposes, the rules judge.** The obvious build
  is the one every pool-AI tutorial describes: compute the ghost ball,
  intersect two lines against every other ball, shoot. That is a second model of
  the table living inside the player — a ray-and-circle copy of the contact
  condition, free to disagree with the one that decides what actually happens.
  So the ghost ball is a PROPOSAL and is trusted about nothing;
  `simulate_to_first_contact` (the same call the head draws its aim line with)
  answers "is the line clear", because that question MEANS "does the cue ball
  arrive at that ball"; and a full `simulate` piped through `read_shot()` and
  `adjudicate()` answers "is it legal, does it drop, does it scratch". The
  player has no opinion of its own about a foul. The call on the `Turn` is a
  call the simulation MADE.
- **The ghost ball agrees with the solver to 1.24e-16 m**, asserted rather than
  assumed, because it is the one piece of geometry the player is allowed to
  believe.
- **Which makes it an oracle, and that is named rather than hidden.** The engine
  is exact and the player has the engine, so at zero aim error it never misses a
  shot it chose to take — a fine test instrument and a poor opponent. The honest
  fix is not to blunt the search but to give the hand a tremor:
  `PlanOptions::aim_error`, applied AFTER the candidate is chosen, which is
  where a real miss happens. The player still commits to the call it planned, so
  a shaky player MISSES CALLED POTS — and that is the branch of the rules
  ("you called it and it did not drop") that nothing in Slate had ever walked.
  At 0.010 rad it makes 72 of 124, and every miss costs it the table.
- **It cannot break.** Its first turn of every game reports *"no pot found —
  could not find a legal shot"* and fouls. A rack is a wall: no pot exists, and
  the safety search cannot satisfy WPA's four-distinct-balls-to-a-cushion
  because nothing in the player knows what a break IS. Found by watching it
  play, not by the suite, which asserts what the games DID rather than how they
  started.
- **The longest run is six.** It pots everything it can see and still cannot run
  out, because it never chooses where the cue ball FINISHES — after each pot the
  next shot is luck. Potting and position are different skills, and only one of
  them is in this session.
- **`Ctrl+T`: one path, two players.** The opponent's turn is played by
  `TableView::take_turn()`, extracted unchanged from the human strike path. A
  head with two ways to play a turn is a head that can draw one game while
  recording another; `who` is a label, not a branch.

**490 pass / 0 fail**, and the suite went from **6.2 s to 10.0 s** on the same
machine — s10 reported 8.4 s on Scott's, so the honest number is the RATIO and
not either total. Almost all of the increase is the two game sweeps, and it is
the second session running in which the suite's cost is worth naming. The first
measurement of it was 15.3 s, taken while a build was still running: a timing
taken on a busy machine is a measurement of the machine.

Two findings that are about assertions rather than about pool:

- **s10's sweep never walked the game-ending turn.** Its turn-order equivalence
  — the player changes if and only if the rules did not keep the shooter there —
  `break`s on `game_over` before judging. A won game has no next shooter, so
  `continues` is false AND the player does not change: both halves true, the
  equivalence false, and nothing wrong. The naive player wins too rarely to have
  met it. A player that wins eight of eight met it on the first run, which is
  the s7 rack sweep's lesson again — **a fact about the sample, mistaken for a
  fact about the code.**
- **An address that was never registered is silence, and silence is
  indistinguishable from a dead verb.** `win.opponent-turn` shipped with an
  accelerator, a button and a handler and no `add_action`, so `Ctrl+T` did
  nothing and the log said nothing, because the code that would have logged
  never ran. s9 and s10 both learned that a key is an address; s11 learned that
  an address has to EXIST, and the window now publishes the action list it
  actually holds. One line, and it turns "the verb is dead" into "the verb is
  not there" — different bugs, different fixes.

## What s12 adds

**Where the cue ball finishes.** s11's planner took the first candidate that
confirmed and broke out of the loop, so it chose WHICH pot and never where the
cue ball ended up; its longest run was six. s12 confirms up to `max_confirms`
candidates, scores each by the position it leaves, and takes the best.

The change turned out not to be a scoring function. `judge()` -- the planner's
private confirm -- was half a copy of `Session::step()`: it ran `simulate`,
`read_shot` and `adjudicate` against a copy of the game state, and did not do
the four other things `step()` does (drop potted balls, respot the 8,
canonicalise, carry `ball_in_hand` forward). So s12 does not extract
`final_balls` from the shot. It plays the candidate through `step()`, the one
place a turn is played, against a COPY of the position, and the table the turn
leaves is what the call returns.

    GEOMETRY PROPOSES, THE SOLVER DISPOSES, THE RULES JUDGE,
    AND THE SESSION SAYS WHAT IS LEFT.

The suite asserts the join: the position the search predicted during CONFIRM is
the position the session actually reached, ball for ball, over every scored turn
of forty games. That is the assertion that would catch the copy coming back.

**Scoring is one ply of the search the player already has.** `propose()` was
lifted out of `plan()` so the lookahead and the search are two callers of one
loop, and the lookahead runs PROPOSE and SCREEN against the resting table:
is there a pot from there, and how straight is it. No new mechanism, and no
second opinion about what a clear line is -- the same
`simulate_to_first_contact` the head draws its aim line with.

A third budget, `max_lookahead`, for the reason there were already two: a screen
is cheap but a SWEEP is seventeen of them. `max_lookahead == 0` is s11's player
exactly, kept reachable because it is the baseline the sweep compares against.

**Measured, on forty seeds, the same code with one number changed:**

| | turns | longest run | ms/turn |
|---|---|---|---|
| s11's search (`max_lookahead = 0`) | 691 | 6 | 8.1 |
| s12 (`max_lookahead = 4`) | **657** | **7** | 12.4 |

It leaves itself another pot on 407 of 475 called pots, and passes over a pot it
had already confirmed 172 times. Every pocket it names, it still fills: 475/475.

**Forty seeds, restored from the eight s11 cut it to.** The same change reads as
127 -> 132 turns at eight seeds and 691 -> 657 at forty: at the smaller size the
sweep does not merely fail to see the improvement, it points the wrong way. The
effect first becomes visible at twelve seeds and grows to -4.9% at forty.

**A rules bug the player found by playing.** `adjudicate()` credited a called
pot by BALL and ignored the POCKET -- twelve lines below a branch that checks
the 8 by both. A shaky hand called the 9 in pocket 5, the tremor put it in
pocket 4, and the shooter kept the table. One function, two definitions of the
same word, and the suite's own definition of "made the call" had been
pocket-aware since s11 with nothing comparing them. `ShotReport::potted_in()`
now exists beside `potted()`.

**500 pass / 0 fail.** Suite 19.5 s Debug, 3.4 s Release -- bit-identical
results at both optimisation levels.

## What s13 adds

**A cue a person can actually work.** Twelve sessions of physics and two of a
player, and the head had not moved since s10 -- which is what this session was
opened to say out loud: no visible change and nothing to test.

The last two handoffs and this README all named the same loose end first: "the
head has no armed strike -- no engage, no power control, no discrete fire verb."
**Read against the code, that was wrong**, and it had been carried forward twice
without anyone opening the file. `cue::Aim` already held a stroke machine,
`TableView` already drove it on press-drag-release, and the aim was already
locked mid-stroke. What was true is the other half of the sentence: **there was
no fire ACTION**, so a strike was reachable only as a pointer gesture -- a
harness could not script one and a keyboard could not take one.

The rest was the case the handoff flagged itself: *"Scott named this from use,
not from reading the code."* Trace says worked, eyes say didn't, and RULES says
the disagreement IS the signal. The answer was not a second stroke machine
beside the working one. It was that a drag is the wrong input model, because the
pointer was carrying the aim AND the power AND the trigger, so none of the three
had a moment of its own.

**Three controls, three surfaces, one verb:**

- **Ctrl + pointer aims.** Bare motion changes nothing. A player chooses a line
  and it stays chosen -- which is the whole of the report this session opened
  on.
- **A power slider**, squared law retained, defaulting to 50% (2.25 m/s). Half
  the slider is a quarter of the speed, so three quarters of the travel sits
  below break pace where the shots are.
- **The ball-face widget**, unchanged.
- **`win.fire`, on a Shoot button and on Space.** One address for the person,
  the keyboard and the harness, the way `Ctrl+T` has been for the opponent since
  s11.
- **A click places the cue ball** when the rules allow, snapped to the nearest
  legal centre by `nearest_placement` -- the rules layer's own function, the one
  the AI already places with -- and says why it moved. Loose end 2, closed
  against a capability that had existed since s10.

The drag retires. `Aim::cancel()` retires with it, and so does the `Stroke`
enum: **each control now has exactly one writer**, and none of them is the view.

**Three bugs, all found by the smoke, all the same shape.** Every one was a
control's POSITION and the model's VALUE disagreeing:

1. The slider was set to 50% in `build_body()` and its handler connected later
   in `bind_actions()`, so the initial value was set to nobody. The widget read
   half power; `cue::Aim` read zero; the first Shoot refused. **Initialisation
   order is not agreement.**
2. `cancel()` zeroed the power on every reset, so the slider said 50% and the
   cue said 0% -- the same disagreement from the opposite direction. That is why
   there is no `cancel()` any more.
3. A placement edit briefly left the drawn ball at the click while the record
   took the snapped point -- the picture-versus-record split this project has
   now paid for five times.

**515 pass / 0 fail.** Smoke green, including two new steps: that `win.fire`
exists in the published action list AND that Space reaches it (s11's lesson --
a missing address and a dead verb are different bugs), and a game driven past
five turns by key alone, which loose end 9 said the harness could not reach.

**And a timing lesson, which is the session's real finding.** The suite measured
18.6 s at session open and 22.3 s at the end, and the 3.7 s regression was
nearly written up as a cost of the milestone. Building the **pristine inherited
tree on the same machine at the same moment** gave 21.9-22.6 s: identical. s13
cost the suite nothing. The baseline was a measurement of a faster machine forty
minutes earlier. s12 learned that a threshold can belong to the build type;
s13 adds that **a baseline belongs to the moment it was taken**, and the only
honest comparison is same-machine, same-hour, both trees built.

## Next

**The game bar should own the window.** The seven demo buttons from s4-s8 are
diagnostics whose physics is now asserted in the suite, and retiring them is
most of what "looks like a game" means. They are still there because building
the bar and deleting the buttons belong in one milestone -- doing the second
first leaves a window that looks emptier for a ship.

**Free placement is in; a chooser is not.** There is still one save path, and a
second save overwrites the first.

**A break**, which the planner cannot play: a rack has no pot in it and no
safety that satisfies the four-ball rail rule, so it fouls the opening turn of
every game. The cheapest honest fix is a break as a NAMED SHOT rather than a
search.

**A difficulty story.** The opponent is unbeatable at `aim_error = 0` -- 40 of
40, 475/475 calls. The tremor is the knob and nothing chooses its value.

**Depth.** One ply moves the longest run from six to seven and no further.
Whether seven is the ceiling of one ply or the ceiling of this scalar is the
open question, and the honest way to answer it is a second ply rather than a
better weight.

**Throw**, which is the next physics and what the break needs before it pots
realistically. **Squirt** is the more conspicuous absence of the two, because
the cue is on screen and a real one with side offset deflects the ball off the
aim line by a degree or three -- and s8's one-degree counterfactual says exactly
what a degree is worth on a break.

## License

MIT. See [LICENSE](LICENSE).

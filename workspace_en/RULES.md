# NIREN · Rules

You write a program that controls one ninja in the arena. Everyone has three throwing knives: a thrown knife flies straight, and whoever it hits is out. Knives do not come back by themselves; you call them back with skills. There are two: **Recall** (calls one of your knives back to your hand; it is dangerous on the way back too) and **Rewind** (you go back along the path you walked to where you were 3 seconds ago, and all your thrown knives come with you). You can also kick and dash. All characters are identical.

**Your program sees everyone else as they were 0.1 seconds (2 steps) ago** (section 7), and **you cannot see an opponent behind an obstacle or smoke at all**.

The only authoritative implementation of the rules is `ninja.hpp` (`Game::step`, `Game::observe`). Where this document and the code disagree, the code is right.

## 1. In one sentence

A top-down arena with 2 or 4 ninjas. Anyone hit by a knife or fallen into a pit (outside the arena counts as a pit) is out; there are no hit points. The last one alive wins, but **ranking goes by points**: kills earn points, and kills made with a recalled knife or a kick earn more.

## 2. Events and scoring

| Event | Players | Result |
|---|---|---|
| 1v1 (MODE=0) | 2 | the last one alive wins; both out in the same step, or both alive when time runs out = draw |
| Four-player free-for-all (MODE=1) | 4 | placed by order of elimination |

- A game lasts at most 1800 steps (20 steps per second, 90 seconds) and ends as soon as it is decided.
- There is no randomness within a game. The seed only decides a small spawn offset (at most 1 meter). The same map, seed and actions give bit-identical results.
- Programs are restarted for every game; nothing carries over between games.

**Points per game = kill points + placement points.**

Kill points: 2 for each kill, plus a bonus for the technique (only the highest one counts):

| Technique | Bonus | Definition |
|---|---|---|
| Straight throw | 0 | a thrown knife hits directly |
| Recall | 1 | a knife called back with Recall hits on its way back |
| Rewind | 1 | a knife flying back with your Rewind hits |
| Kick into pit | 1 | someone you kicked slides into a pit or out of the arena |
| Kick → throw | 2 | your straight throw hits an opponent still in the stun from your kick (including being stunned by hitting an obstacle) |
| Kick → recall | 3 | the same, but with a knife flying back to you (from Recall or brought along by Rewind) |

"Still in the stun" is judged by their state when knives are resolved, and **the last step of the stun does not count**: in the 12th step after a kick, or the last step of being stunned by an obstacle, they are free again before knives are resolved, so a hit in that step counts only as the plain technique (exact timing in 5.5). Kick into pit is not affected: it only depends on where they stop in the last step.

Placement points:

- 1v1: 2 for winning, 0 for losing or a draw.
- Free-for-all: 3, 2, 1, 0 for 1st to 4th place. Players eliminated in the same step tie, and each gets the average of the places they occupy (rounded down).
- **If time runs out, everyone gets 0 placement points** (kill points still count). Stalling until time runs out helps nobody.
- **Anyone who falls on their own gets no placement points**: into a pit or out of the arena without being kicked there. If you were kicked in, you get your placement points as usual.

In free-for-all you can steal kills: if your knife hits someone who was kicked by another player, the points are yours and the technique is judged by what you did (you did not kick them, so it is a straight throw or a recalled knife).

## 3. Units and coordinates

- Length: 1000 = 1 meter. The map is W cells wide and H cells high, and a cell's side is `ninja::CELL` (500, that is 0.5 m); **do not hard-code it**. Cell (x, y) is the square `[x*CELL, (x+1)*CELL] × [y*CELL, (y+1)*CELL]` (including its borders).
- x goes right and y goes down (like the columns and rows of the map text); the top left corner is (0, 0).
- **What terrain a point is on**: look at the cells it touches (usually 1; 2 if exactly on a grid line; 4 at a grid corner). If they are all the same kind, that is the terrain; if they differ, it counts as **floor**. So "standing on a pit" = every cell the center touches is a pit.
- Time: one step is 0.05 seconds. Speeds are in millimeters per step.
- Directions are always integer vectors (x, y) of any length (the engine scales them to unit vectors of length 1000). Facing angle `face`: 0..35999 in units of 0.01 degrees, 0 = +x, 9000 = +y.
- All calculations use 64-bit integers.

## 4. The arena

There are four kinds of cells: **floor**, **obstacle** (called wall in the code), **pit**, and **smoke** (called grass in the code). Everything outside the map is void and counts as a pit.

- **Obstacle**: blocks people, knives and sight. **Knives can destroy it** (4.1).
- **Pit**: you are out if your center is on a pit (except while moving in a dash, sliding from a kick, or rewinding; see section 5). Knives fly over pits.
- **Smoke**: you can stand and walk in it and it cannot be destroyed; it hides people and blocks sight (section 7).
- Spawn points are given by the map file; read `info().spx[k]`, `spy[k]`. Do not assume that you start in a corner or that seats are equivalent. At the start you face the center of the map and hold all three knives.
- There is no collapse.

### 4.1 Obstacles can be destroyed

- Connected obstacle cells form **one obstacle** (a machine, a stretch of pipe wall). Which obstacle a cell belongs to: `info().M().object(cx, cy)` (negative if it is not an obstacle).
- Durability: blocks (machines) have 1 point; thin ones (containing no 2×2 square) have 2; beyond 4 cells, add 1 for every further 4 cells or part of them. `wall_max_hp(cfg, map, id)` gives the full durability.
- When a flying knife hits an obstacle (thrown or coming back), the knife drops as usual and the obstacle loses 1 point. At 0 the whole obstacle breaks, and **from the next step on** it is floor: people and knives can pass and it no longer blocks sight.
- The knife that breaks it also drops on the spot and does not go through. If several knives hit the same obstacle in one step, each takes 1 point.
- Kicks, dashes and people bumping into obstacles do not damage them.
- The remaining durability of every obstacle is public in the observation (`o.whp[id]`), without delay. When an obstacle breaks, `info().M()` switches to the current map automatically.

### 4.2 The Overload device

- 10 seconds into the game (step 200), one appears at the exact center of the map (`M().width() / 2`, `M().height() / 2`).
- **You get it only by standing within 0.8 m of it, alone, for a full second (20 steps).** Progress goes up by 1 per step while your center is in range and you are the only one there. With two or more people in range, nobody's progress moves (and nobody's is reset); leaving the range resets your progress; it does not move while you are in kick stun; someone who is rewinding does not count as being in range.
- Whoever gets it is in **Overload** for 15 seconds (300 steps):
  - **Invincible** for the first second (20 steps): knives and kicks do not hit you, and you can move, throw, kick and use skills as usual.
  - Running speed 5 → 7.5 m/s; acceleration is also multiplied by 1.5 (250 → 375 per step). Dash speed does not change.
  - **Cooldowns are halved**: throw 1 → 0.5 s, dash 1 → 0.5 s, Recall 3 → 1.5 s, Rewind 10 → 5 s. Cooldowns still running when you get it are halved immediately. Odd numbers round up (for example 9 steps left → 5 steps).
  - No extra vision.
- 5 seconds after the Overload ends, another device appears at the center (that is, 20 seconds after it was taken), whether or not the holder is still in the game. If someone is eliminated during Overload, the effect disappears.
- Whether the device is there (`o.amp_on`) and the step the next one appears (`o.amp_next`) have no delay. Each player's remaining Overload steps (`amp`) and steps stood at the device (`hold`) are in that player's row.

## 5. Characters and actions

### 5.1 Body and movement

- The body is a circle with a radius of 0.4 m. Running speed is 5 m/s (250 per step) and acceleration is 250 per step: full speed in one step, turning around in two.
- Movement direction (MX, MY): a length ≥ 1000 means full speed, shorter means proportionally slower, (0, 0) means stop.
- People push each other apart and can push someone into a pit. Anyone moving in a dash or rewinding takes no part in this.
- Obstacles block people; you can walk into pits and out of the arena (and are then out).

Each step you give **one action** (throw, kick, dash, or nothing) and **one skill** (Recall, Rewind, or nothing). They do not get in each other's way and can be given in the same step. Exception: if you give Rewind and it takes effect, the action in that step is void (rewinding starts in that step); Recall can take effect in the same step as an action.

### 5.2 Throw (ACT = 1)

- Conditions: you are free, have a knife in hand, the throw cooldown is 0, and you are not in the invincibility after landing (5.4).
- Direction (AX, AY); (0, 0) means your current facing. The direction is fixed when the throw is accepted and can be neither changed nor cancelled.
- 5 steps of windup and 2 steps of recovery; during these 7 steps you can move only at half speed. **Two throws are at least 1 second apart** (20 steps from the step in which the first was accepted).
- Timeline: you give the throw in step t (you enter the windup when this step is resolved; the observation of step t+1 is the first to show it) → the knife is released when step t+4 is resolved (it appears at your position, does not move and cannot hit in this step) → from step t+5 on it flies 0.75 m per step.
- The knife released is the one with the lowest number in your hand. If your body overlaps an obstacle in the release step, the throw is cancelled.
- **Flight: a straight line at a constant 15 m/s** (750 per step). It flies at most 9 m and then drops; it also drops when it hits an obstacle. After hitting a person it keeps flying, so one knife can hit several people.
- **Knives do not come back by themselves and cannot be picked up.** A dropped knife stays where it is, and only its owner can call it back (5.3, 5.4). A knife that comes down on a pit or outside the arena also stays at that position and can be called back as usual. Knives on the ground are harmless.
- Once you have thrown all three, you cannot throw until you get one back with a skill.

### 5.3 Skill one: Recall (SKILL = 1, ARG = which knife)

- Conditions: you are free and the Recall cooldown is 0. Name one of your own knives (0, 1 or 2); it must be on the ground or flying out, and must not already be marked for recall.
- **Cooldown 3 seconds** (60 steps from the step you use it). Using it takes no action time, and you can move freely afterward. It exposes you for 1 second (section 7).
- After a **delay of 0.5 seconds (10 steps)** the knife takes off and flies back to your hand. During the delay, a knife on the ground stays there and is harmless; a knife still in flight keeps flying, stays dangerous, and turns around when the time is up. If it lands during the delay, it still takes off on time.
- **It chases your current position**: each step it flies 0.7 m toward where you are now (14 m/s), so you can steer it by moving. **While you are rewinding (5.4), knives on their way back speed up to 30 m/s** (1500 per step) and return to normal as soon as you land.
- **It is dangerous on the way back. It does not go through walls**: if it hits an obstacle it drops (the obstacle loses 1 point), and you can call it again later.
- Within 0.6 m of you it is caught: it is back in your hand. You can catch while stunned or dashing too.
- If it is knocked down on the way back (by a wall or another knife), it does not reach your hand and stays where it dropped until you call it again. If in the same step it comes within catching range and also hits an obstacle or someone's knife, the collision comes first: the knife drops and is not caught.

### 5.4 Skill two: Rewind (SKILL = 2)

- **Rewinding starts in the step you press it.** You go backward along the path you walked in the last 3 seconds (60 steps) to the position you were in 3 seconds ago, **which takes 0.5 seconds (10 steps)**. Stretches where you dashed or slid from a kick are played backward as they were.
- **Cooldown 10 seconds (200 steps), counted from the step you land. It cannot be used in the first 5 seconds** (you start with a cooldown of 100 steps). There is no limit on the number of uses.
- **You can use it while stunned**: during the windup and recovery of a throw, a dash, the windup and recovery of a kick, sliding from a kick, and being stunned by an obstacle. It interrupts whatever you are doing. You cannot use it while rewinding or after you are out.
- **It brings your knives along**: in the step rewinding starts, all your knives that are not in your hand (on the ground, in flight, or marked for recall but not yet flying) turn into returning knives that chase you, flying 1.5 m per step while you rewind. This does not use the Recall cooldown and has no 0.5 second delay. They are still dangerous on the way, still do not go through walls, and go back to your hand when caught.
- **You are invincible while rewinding and for another 0.3 seconds (6 steps) after landing; in those 6 steps you cannot throw or kick** (`safe > 0`). Invincible = knives and kicks do not hit you. In those 6 steps you can move, dash and use Recall.
- While rewinding you are not in control, do not push or get pushed, and cannot fall. If you rewind while sliding from a kick, you will not fall into the pit.
- Only your position is restored: other cooldowns are not reset and the number of knives in hand does not change. In the landing step your speed is set to zero and you are free again; if someone is standing on the landing spot, you push each other apart in the next step.
- The landing spot is where you were exactly 3 seconds ago. If at that moment you were dashing or sliding over a pit, the landing spot is on the pit, and you fall in the landing step as usual.
- Invincibility is checked only in the step of the hit: a knife takes two or three steps to pass through a body, so if your invincibility ends before it is completely through, it still hits you in the remaining step.
- Where you would go if you pressed it now: `rwx`, `rwy` in your own row of the observation. You do not always know where others would go (section 7).

- In the landing step (step t+9), landing comes before knives are resolved: in this step your returning knives have already slowed from 1.5 m to 0.7 m per step. Knives still on their way after you land keep chasing you as usual, and hits still score as "Rewind".
- The observation does not tell whether a returning knife was called with Recall or brought along by Rewind (the engine has an internal mark that is not in the observation). In a simulation built with `Game(info(), obs)`, hits by knives brought along by Rewind are recorded as Recall. Both techniques add 1 point, so this only affects the technique statistics, not the score.

Timeline (pressed in step t):

| Step | What happens |
|---|---|
| t | rewinding starts: the current action is interrupted, you are invincible, all knives not in your hand fly back |
| t to t+9 | the path is played backward (10 steps); invincible, not in control. You land when step t+9 is resolved |
| t+10 | in this step's observation you are free and can act; the cooldown starts (200 steps) |
| t+10 to t+15 | invincible after landing; cannot throw or kick (6 steps) |
| t+210 | can be used again |

### 5.5 Kick (ACT = 2)

- Conditions: you are free and not in the invincibility after landing. You can kick with or without knives in hand.
- Direction (AX, AY); (0, 0) means your current facing. The windup is 2 steps, and the hit is judged when the second one is resolved: everyone whose center is within 1.7 m of yours and no more than 60 degrees off the kick direction is hit (at point-blank range, centers no more than 0.4 m apart, the angle does not matter). An obstacle between you means the kick does not reach. One kick can hit several people. Recovery is 5 steps. During the 7 steps of windup and recovery you cannot move on your own and slow down to a stop at the normal acceleration.
- If several people kick the same person in the same step, the slide direction is the sum of the kicks (the speed limit stays the same), and the kill and combo are credited to the kicker with the lowest seat number.
- A kick does no damage. The person kicked is interrupted and slides about 2.8 m over 12 steps in the direction from you to them (600 in the first step, multiplied by 0.8 every step). In these 12 steps they cannot move, attack or use Recall (they can use Rewind). Being kicked exposes you for 1 second.
- **A combo counts only in the first 11 steps**: if the kick lands in step t, a hit by your knife in steps t+1 to t+11 counts as "Kick → throw" or "Kick → recall". In step t+12 they are free again before knives are resolved, so a hit in that step counts only as the plain technique (they still cannot act in this step and are free from the next one).
- **Nobody falls while sliding; only where they stop in the last step matters**: if that is a pit or outside the arena, they are out and the kicker gets the kill.
- **Hitting an obstacle while sliding stuns them**: it counts if the impact takes away at least 125 of speed per step, and the rest of the slide is void. If they hit it in step s: in steps s+1 to s+15 they cannot move, attack or use Recall (free from step s+16); a hit by your knife in steps s to s+14 counts as a kick combo, but not in step s+15. Knives hit them while stunned.
- While in kick stun (sliding or stunned) they cannot be kicked again, and they are also immune to kicks in the step after the stun ends (seen in the observation as free with `timer = 1`).
- Kicks do not hit anyone invincible.

### 5.6 Dash (ACT = 3)

- Conditions: you are free and the dash cooldown is 0. Any direction (AX, AY); (0, 0) means your current facing.
- 2 steps of windup standing still, then 4 steps of 0.75 m each (3 m in all), then 2 steps of recovery standing still. Once you start you cannot change direction. **Cooldown 1 second** (20 steps from the step in which it was accepted).
- You cannot fall while moving in a dash; falling is judged only in the last moving step, so you can cross narrow pits.
- **Knives and kicks hit you throughout the dash**; there is no invincibility.
- During the moving part you can kick directly: the dash ends there and the kick's windup starts in that step. Actions are resolved before movement, so if you kick in the first moving step, the dash does not move at all; in any later step, you keep sliding forward with the dash speed during the 2 steps of windup (slowing by 250 per step, about 0.5 + 0.25 m).
- Dashing exposes you for 1 second (section 7).

### 5.7 Hit detection in detail

- **Knife hits**: if the center of a knife comes within 0.65 m of someone's center (body radius 0.4 + knife radius 0.25), they are out, judged by the relative motion of the two in this step. The knife's owner is excluded. People are hit while stunned or dashing; the invincible are not. A newly released knife cannot hit in its release step, only from the next step on.
- **Knives colliding**: if two flying knives with **different owners** (thrown or coming back) come within 0.5 m of each other, center to center, by relative motion in this step, both drop. Two knives of the same person pass through each other. The part of the flight before the collision can still hit people. If two knives are already less than 0.5 m apart at the start of the step (for example released at the same time at point-blank range), they do not collide in this step and pass through each other.
  - When three or more knives touch in the same step: first all colliding pairs are found from each knife's complete path in this step (cut short only by obstacles), and then each knife stops at its own earliest collision. One pair dropping earlier does not undo another pair's collision, so a knife may collide with one that "should have dropped earlier".
- **Same step**: all eliminations take effect at once, and knives you threw and kicks you made in the same step still count, so both sides can go out together.
- **After you are out**: knives in your hand and on the ground disappear; a **knife flying out** finishes its flight (still dangerous) and then disappears; a **returning knife disappears in that step**.

## 6. Order of resolution in each step (`Game::step`)

1. Record everyone's starting point for this step.
2. Take the actions: skills first, then start actions (throw, kick, dash). Someone whose Rewind took effect in this step does not start an action.
3. Movement: running, dash movement, playing Rewind backward, sliding from kicks (including hitting an obstacle and being stunned).
4. Push each other apart (not those moving in a dash or rewinding).
5. State timers: release knives when the windup is over, judge kicks, land from Rewind, become free when stuns end.
6. Knives: marked knives count down and take off; work out where each knife flies from and to in this step (including hitting obstacles); judge knife collisions; judge hits, landing and catching; obstacles lose durability and break.
7. Those who were kicked start sliding.
8. Falling into pits.
9. All eliminations take effect together; scoring.
10. Cooldowns and timers go down by 1; the Overload device (taken, appears); check whether the game is over.

Within a phase, players are handled in order of seat number. The rules are designed to be independent of seats; only a few ties favor the lower seat (for example several people kicking the same person in the same step, see 5.5).

## 7. What you can see

### 7.1 Reaction delay

- Every step you receive the state of all people and knives, but **other people and their knives are as they were 2 steps (0.1 s, parameter DELAY) ago**; precisely, the state at the start of step max(0, t − 2). **You and your own knives are current.** The arena (obstacle durability, Overload device) and the step number are current.
- Whether you can see someone (7.2) is also judged for the moment 2 steps ago.
- Example: an opponent gives a throw in step t and is in the windup state from the start of step t+1, so the earliest you see the windup is in the observation of **step t+3**. The knife is released when step t+4 is resolved and flies from step t+5. From seeing the windup to the knife flying you have only 2 steps.

### 7.2 Line of sight

Whether you can see an opponent is decided in the following order (all for the moment 2 steps ago, using the line between the two centers). A point is taken on the line about every 0.1 m (not including the ends), and its cell type is checked; a point exactly on a grid line counts as floor as described in section 3. So **a line of sight grazing the edge of an obstacle is clear**, unlike in `wall_between` (used for knives and kicks, where touching the edge counts as blocked). For an exact answer use `Game::can_see(viewer, target)`.

1. They are out: visible.
2. **There is an obstacle on the line: not visible.** This is a hard block; attacking or rewinding does not reveal them. A destroyed obstacle no longer blocks.
3. They are exposed (`expose > 0`), or have a knife in the air (flying out, coming back, or marked for recall and not yet flying), or are rewinding: visible.
4. There is smoke on the line **more than 2.5 m from you**: not visible. You can see through smoke that is close.
5. They are standing in smoke themselves and are more than 2.5 m from you: not visible.
6. Otherwise: visible.

- **Exposed**: starting any action (throw, kick, dash), using Recall, or being kicked sets `expose` to 20 steps, and it goes down by 1 at the end of every step.
- Obstacles block symmetrically: if you cannot see them, they cannot see you. Smoke depends on each side's own distance from it, so one side may see the other but not the reverse.
- **Someone you cannot see, in the observation**: `vis = 0`; only `alive` and `kills` are real, and all other fields are 0 (no position, state or cooldowns). **Note that `wcd = 0` does not mean their Rewind is ready; check `vis` first.**
- **Knives are not limited by sight**: the state and position of everyone's knives are always public (also 2 steps late). The only exception: knives in the hand of someone you cannot see have position 0 (otherwise they would give the position away). So you can tell how many knives an unseen player still holds and where their thrown knives lie.
- **Other people's "position 3 seconds ago"** (where they would go if they pressed Rewind): `rwx`, `rwy` in the row of an opponent you can see. **It is given only if you could already see them at that moment 3 seconds ago; otherwise it is 0, 0.** While they are rewinding and no obstacle blocks the line (someone rewinding behind an obstacle is still not visible), the landing spot is always given. Everyone knows the spawn points, so in the first 3 seconds, as long as you can see them now, you get a position near their spawn point.
- **Someone you cannot see, in a simulation**: `Game(info(), obs)` treats them as not there (`unknown = 1`): they do not move, attack, get hit or push. To guard against them, estimate where they are yourself and put them back into the simulation (set `unknown = 0` and a position).

### 7.3 Messages

Each step can carry an integer MSG (0..65535) that only teammates receive. There are no teammates in 1v1 and free-for-all; use 0.

## 8. Program interface (standard input / output, text)

Write one `.cpp` in C++17 that includes `ninja.hpp`, define a struct with `Action decide(const Obs&)`, and end with `NINJA_MAIN(StructName)`; `ninja.hpp` handles all protocol I/O (see `template.cpp`). Optionally add `void init(const GameInfo&)`, called once at the start. `info()` returns the fixed information of this game at any time (parameters, map, seat, spawn points).

Below is the protocol itself (already implemented in `ninja.hpp`; usually you can ignore it).

**Start** (once):

```
NINJA 2
CFG MODE=0 STEPS=1800 DELAY=2 ... (all parameters as KEY=VALUE)
SEAT <my seat> <players> <CPU ms per step> <CPU ms for step 0>
TEAMS <team number of each player>
(map)
SPAWN <x0> <y0> <x1> <y1> ... (everyone's spawn point in this game, in mm)
```

**Every step**:

```
<t>
one line per player (by seat), 26 integers:
  alive vis x y vx vy face st timer ax ay cd tcd rcd wcd hand rw_on rwx rwy rw_left safe expose kills msg amp hold
one line per knife (the 3 of seat 0 first, then seat 1 ...), 8 integers: st x y vx vy left prime age
last line, the arena: amp_on amp_next nobj followed by the durability of nobj obstacles
```

Player fields (`o.p[k]`; you are `o.me()`):

| Field | Meaning |
|---|---|
| `alive` | 1 = still alive |
| `vis` | 1 = you can see them (always 1 for yourself) |
| `x y` | position of the center |
| `vx vy` | internal velocity after resolution (used for further movement, not equal to the actual displacement in this step; for that, take the difference between two consecutive positions) |
| `face` | facing angle |
| `st` | state: 0 free 1 throw windup 2 throw recovery 3 kick windup 4 kick recovery 5 dash 6 kick stun (sliding; also used when stunned by an obstacle, with speed 0) 7 rewinding 8 out |
| `timer` | steps left in the current state (including the next one); 1 while free means immune to kicks in the next step |
| `ax ay` | direction of the current action (unit vector × 1000), 0 while free |
| `cd` `tcd` `rcd` `wcd` | steps left on the cooldowns of dash, throw, Recall, Rewind |
| `hand` | knives in hand |
| `rw_on` | 1 = rewinding (from pressing Rewind until landing) |
| `rwx rwy` | where they would go if they pressed Rewind now (for others see 7.2) |
| `rw_left` | unused, always 0 |
| `safe` | steps of invincibility left after landing (cannot throw or kick meanwhile) |
| `expose` | steps they remain exposed |
| `kills` | number of kills |
| `msg` | a teammate's message from the previous step |
| `amp` | steps of Overload left; while `amp > 280` (= AMP_DUR − AMP_SAFE) they are in the invincibility at its start |
| `hold` | steps they have stood alone at the Overload device |

Knife fields (`o.kn[k][i]` = knife i of seat k; your own are `o.my_knives()[i]`):

| Field | Meaning |
|---|---|
| `st` | 0 in hand 1 flying out 2 on the ground 3 coming back 4 gone (owner is out) |
| `x y` | position (in hand = the owner's position; 0, 0 for knives in the hand of someone you cannot see) |
| `vx vy` | flying out = flight direction (unit vector × 1000); coming back = displacement in this step; in hand = the owner's displacement in this step |
| `left` | flying out = distance left before it drops |
| `prime` | marked for recall: steps until it takes off (0 = not marked) |
| `age` | steps it has flown on this trip |

**Your reply**: one line with 8 integers, `MX MY ACT AX AY SKILL ARG MSG`

- `MX MY` movement direction; `ACT` 0 none 1 throw 2 kick 3 dash; `AX AY` action direction; `SKILL` 0 none 1 Recall 2 Rewind; `ARG` the knife number for Recall (0..2), otherwise 0; `MSG` message 0..65535.
- Every number must have an absolute value of at most 1000000. There must be exactly 8 decimal integers, separated by spaces or tabs, in a line of at most 1000 bytes. In addition, `ACT` must be 0..3, `SKILL` 0..2, `ARG` 0..2 and `MSG` 0..65535; anything outside is invalid output, and the whole step is treated as all 0 (section 9).
- An action or skill that is in range but whose conditions are not met (cooldown running, no knife in hand, wrong state) is ignored and is not invalid.

## 9. Time and faults

- The CPU limit is 10 ms per step and 1000 ms for step 0 (including program start-up and `init`). There is also a wall-clock safety limit: 1000 ms per step and 5000 ms for step 0. The referee counts the CPU of the whole process (including protocol I/O, computation between steps and all threads).
- Over the CPU limit: the step is treated as all 0 (no new movement, action or skill; what was already going on is resolved as usual), and after 20 such steps the program is terminated.
- Over the wall-clock limit, crashing, not reading input, too much output, or failing to start: the program is terminated.
- Invalid output (not exactly 8 integers, out of range): the step is treated as all 0.
- After its program is terminated, a character makes no new actions: a dash or Rewind already under way is completed, a windup whose knife has not been released is cancelled, and then it stands still. It can still be pushed, kicked and fall into pits, and knives already in the air keep flying. The program is started again for the next game.
- Runtime restrictions: the program communicates with the referee only through standard input and output, and must not use the network or read or write files. The referee limits each program to 1 GB of memory and allows no child processes.

## 10. Parameters (the official contest uses these defaults throughout)

Read all values from `info().cfg`; do not hard-code them. The common ones:

| Parameter | Value | Meaning |
|---|---|---|
| `STEPS` | 1800 | maximum steps per game |
| `DELAY` | 2 | reaction delay (steps) |
| `BODY_R` | 400 | body radius |
| `RUN_V` / `ACC` | 250 / 250 | running speed / acceleration (per step) |
| `KNIVES` | 3 | knives per player |
| `KNIFE_V` / `KNIFE_R` / `RANGE` | 750 / 250 / 9000 | knife speed (per step) / knife radius / range |
| `THROW_PRE` / `THROW_POST` / `THROW_CD` / `THROW_MOVE` | 5 / 2 / 20 / 50 | throw: windup / recovery / cooldown (steps) / movement speed while throwing (%) |
| `RECALL_DELAY` / `RECALL_V` / `RECALL_CD` / `CATCH_R` | 10 / 700 / 60 / 600 | Recall: delay / return speed / cooldown / catching distance |
| `REWIND_BACK` / `REWIND_DUR` / `REWIND_CD` / `REWIND_START` | 60 / 10 / 200 / 100 | Rewind: how many steps back / steps it takes / cooldown / cooldown at the start of the game |
| `REWIND_SAFE` / `REWIND_KV` | 6 / 1500 | invincible steps after landing / speed of returning knives while rewinding |
| `KICK_PRE` / `KICK_POST` / `KICK_REACH` / `KICK_COS` | 2 / 5 / 1700 / 500 | kick: windup / recovery / reach / cosine of the half angle × 1000 |
| `KICK_V` / `KICK_KEEP` / `KICK_STUN` | 600 / 800 / 12 | being kicked: initial speed / speed kept per step (‰) / steps of stun |
| `DASH_PRE` / `DASH_T` / `DASH_POST` / `DASH_V` / `DASH_CD` | 2 / 4 / 2 / 750 / 20 | dash: windup / movement / recovery / speed / cooldown |
| `SEE_R` / `EXPOSE` | 2500 / 20 | visible distance in smoke / steps exposed |
| `WALL_DAZE` / `DAZE_V` | 15 / 125 | steps stunned after hitting an obstacle / minimum impact speed for it |
| `AMP_START` / `AMP_HOLD` / `AMP_R` / `AMP_DUR` / `AMP_SAFE` / `AMP_RESPAWN` | 200 / 20 / 800 / 300 / 20 / 100 | Overload device: step it appears / steps to stand / range / duration / invincibility / steps after the end until the next one |
| `SCORE_*` | see section 2 | scoring |

The `CFG` line of the opening protocol has all parameters.

## 11. Easy to get wrong

- A thrown knife does not come back. Once all three are gone, you can only call one back every 3 seconds, or bring them all back with one Rewind (cooldown 10 seconds).
- For an opponent you cannot see, all fields in the observation are 0. That does not mean "they are at the origin". Check `vis` first.
- Others are 2 steps late; you are not. Simulating directly from the observation treats their old positions as current.
- A returning knife chases its owner's **current** position; it does not fly straight back to where it was thrown. Walking and rewinding both make it turn.
- Rewind takes you to where you were 3 seconds ago, not to a place you choose. `rwx`, `rwy` in your own row are the answer.
- For 6 steps after landing from Rewind you cannot throw or kick.
- You do not fall when you slide across a pit after a kick; only where you stop matters, and you can escape with Rewind while sliding.
- Obstacles break. The machine that was covering you in the last step may be gone in this one (`o.whp` and `info().M()` are both current).
- If time runs out, everyone's placement points are 0, and jumping into a pit does not earn placement points either.
- Points are finer than wins: of two wins, the one made with a kick combo is worth 2 to 3 points more than the one made with a straight throw.

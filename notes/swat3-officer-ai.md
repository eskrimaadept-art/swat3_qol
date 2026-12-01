# How SWAT 3's SWAT AI works: notes for building a similar AI

Prepared for Marvin's own SWAT-style game (clear_your_corner). Three kinds of information are
mixed here, and each section says which it is:

- **[game]** what the game visibly does, from playing it and from reviews / guides of the time
- **[exe]** names and structures found inside SWAT 3's program (swat.exe, GOG Elite Edition) while
  building the SWAT 3 renderer / QoL mod. Internal names show how the developers split the AI up;
  the exact logic behind each name was not reverse-engineered
- **[suggestion]** how to rebuild it in a new game (my reading, not SWAT 3 facts)

---

## 1. The team

**[game]** The player leads an **element of five**: the leader (the player, "White"), **Red team**
(2 officers) and **Blue team** (2 officers). Orders go to the whole element or to one team; a key
switches which one you are commanding. Teams can be split up (e.g. Red holds one door while Blue goes
round to another) and each officer's helmet camera can be shown in a picture-in-picture window, from
which you can still give that team orders.

**[exe]** Each character has a *role* number: Red = 1, 2 (and 6, 7 for a second element), Blue = 3, 4
(and 8, 9). Characters also have a *kind* (1 = SWAT officer, 3 = suspect) and a *condition*:
`0 standing/crouching, 1 complying, 2 secured (cuffed), 3 down (wounded), 4 dead, 5 hiding`.

**[suggestion]** Model it as: Element → Teams → Officers, with a "current team" selection. Every order
is given to a team, and the team decides which of its officers does which part (who opens, who throws,
who goes first).

## 2. Giving orders: the context menu

**[game]** Orders come from a **branching menu driven by number keys**, opened with the right mouse
button. What is offered depends on **what the crosshair points at**: a door, a hallway, a person, an
object. Pointing at a door gives entry options such as "Open and Clear" or "Breach, Bang and Clear".

**[exe / observed in the mod]** The top level of the menu in-game is:

```
1 Element  >      (submenu: orders for the whole element)
2 Red      >      (orders for Red)
3 Blue     >      (orders for Blue)
4 Report   >      (reports to TOC, see section 6)
5 Area Cleared
6 Compromised
7 Compliance      (the leader shouts for compliance)
```

Menu items are rows in a table: each row has the menu it belongs to, the number key it sits on, the
command it runs, the submenu it opens, a "mode" (stealth / dynamic / both) and an "applies to what
the crosshair is on" flag. The game builds each menu by taking the rows whose conditions are true
**right now**, so the same key can mean different commands in different situations. (In dynamic mode
the original game hides "Stack Up"; the QoL mod puts it back on key 9.)

**Commands that exist internally [exe]** (developer names → what they are):

| Internal name(s) | Command |
|---|---|
| `FallInCmd`, `FALL_IN` | Fall in: follow the leader |
| `Move To`, `Move To Position`, `MOVETO <pathnode>` | Move to the pointed-at spot (on a navigation node) |
| `Move To Cover`, `CoverCmd` | Move to cover / cover an area or doorway (`Cover Entrance`, `Cover Exits`) |
| `Move To Open`, `Move To Clear` | Move to a door and then open it / clear through it |
| (Stack Up, menu item) | Line up on both sides of a door, ready to enter |
| `ClearCmd`, `Open To Clear`, `OPEN_DOOR_LEFT/RIGHT/CENTER` | Open and clear (which side the door is opened from) |
| `BreachCmd`, `BreachClear` | Breach (force the door) and clear |
| `BreachBangCmd`, `BreachBang` | Breach, flashbang, clear |
| `BreachGasCmd`, `BreachGasClear` | Breach, CS gas, clear |
| `BangCCmd`, `BangClear`, `GasClear` | Open, bang (or gas), clear |
| `DeployBang`, `DeployGas`, `DeployC2`, `DeployChem`, `DeploySlug` | Use one item only: flashbang, gas, C2 breaching charge, chem light, breaching shotgun slug |
| `MirrorCmd` | Check under/around a door with the Optiwand (mirror) and report |
| `I_LOCK_PICK`, `I_TRY_DOOR` | Pick a lock / try whether a door is locked |
| `DisableCmd`, `I_DISABLE` | Disable a trap or bomb |
| `I_RESTRAIN`, `ArrestSuspect` | Restrain (cuff) a complying person |
| `Securing Weapons` | Pick up / secure dropped weapons |
| `Evacuate` | Take a secured person out |

**[suggestion]** Keep the "table of rows with conditions" idea: it makes context-sensitive menus easy
(a door that is locked offers Pick Lock, an open door does not offer Breach, etc.).

## 3. Stealth and dynamic

**[game]** Every mission is played in one of two modes, and the player can switch:

- **Stealth**: officers move slowly and quietly, speak softly, mirror doors and corners with the
  Optiwand, pick locks instead of blowing doors, and do not use flashbangs. Suspects may not know the
  police are there.
- **Dynamic**: officers move fast, shout, and use breaching charges, shotgun breaching and flashbangs
  to clear quickly.

The game **switches to dynamic by itself when a suspect is encountered**.

**[suggestion]** Make the mode a property of the element that every behaviour reads: movement speed,
noise radius, which entry methods are allowed, whether officers shout commands.

## 4. Entering a room (the core of the AI)

**[game]** "Breach, Bang and Clear" on a door: the team **stacks up** on the door, one officer readies
a flashbang, the door is breached, the bang goes in, and the team enters and clears the room. In real
procedure (which the game follows loosely) the door is mirrored first, and then the leader picks the
entry: stealth (pick lock) or dynamic (C2 / shotgun, bang and clear).

**[exe]** The officer behaviour names that make up an entry, roughly in order:

```
Moving To Position  ->  (stack)  ->  Opening Door / Opening Away Door / Opening Towards Door
->  Banging (flashbang thrown, then a delay: FlashbangDelay)  ->  Opening To Clear
->  Moving to Pie / Pieing (slicing the pie: clearing a doorway angle by angle)  ->  Clearing
->  Covering / Covering Shooter  ->  Handling Suspect / Handling Civilian / Handling Hostage
```

Tuning values with names like `ClearRadius`, `ClearingDistance`, `CoverDistance`, `CoverRadius`,
`FlashbangAffectRange`, `GasAffectRange` show that clearing is done to a distance (officers move a set
way into the room and cover from there) and that flashbangs and gas work within a radius, which can
include your own officers.

Door **swing direction matters**: there are separate behaviours for doors that open away from or
towards the officer, and for opening from the left, right or centre.

**Known weaknesses [game, reviews]**: officers sometimes stand in the doorway instead of beside it,
and "Breach, Bang and Clear" can blind your own officers with the flashbang.

**[suggestion]** Build an entry as a scripted sequence per team with roles:

1. Pick stack positions on both sides of the door, on the hinge side and the handle side, based on
   which way the door swings. Never in front of it.
2. Optionally mirror (stealth) and report what is inside.
3. Opener opens / breaches; thrower throws; everyone waits for the bang to go off, keeping out of
   its radius.
4. Entry: the first officer crosses the threshold and turns toward the near corner; the second goes
   the opposite way ("cross" or "buttonhook"). Each officer clears their sector to their point of
   domination (a spot along the wall, `ClearingDistance` in), then holds.
5. Any person found: officers shout compliance, cover them, and the team restrains those who comply.
6. The team reports the room clear.

Each step is a small state with a timer and a "done" check; the team moves to the next step when all
its officers report done. That also gives you a clean place to cancel an order.

## 5. The suspects' and civilians' side

**[exe]** Suspect / civilian behaviour names:

```
Wandering, Patrolling, Sleeping, Looking, Walking, Running
Hunting, Hunting Gunfire (going toward shots), Hunting Rogue
Taking Cover, Taking Cover from Noise, Seeking Hiding Place, Hiding,
Hiding to Reload, Hiding to Recover
Readying To Attack, Trying To Attack, Attacking, Firing Blind, Shooting
Taking a Hostage, Moving To Hostage Taker, Fleeing with a Hostage, Shooting a Hostage
Fleeing, Waiting to Escape, Surrendering, Complying
Blowing a Bomb / Blowing semtex
```

Difficulty is tuned with modifiers per side: suspect **aggression** and **stress**, civilian
aggression and stress, officer **stress** and officer **"mark"** (aim). Reaction time for officers
and suspects is also a setting [game].

**[game]** Shouting for compliance raises pressure on a person; they comply (hands up, kneel) or
fight / flee. Suspects can move around and hide, so a room that was clear may not stay clear.

**[suggestion]** Give each non-officer a stress value that rises with shouting, flashbangs, gas,
officers aiming at them and shots nearby, and falls over time. Compare it with their aggression to
choose between complying, fleeing, hiding and attacking.

## 6. Reporting to TOC

**[game]** Every person encountered has to be reported to TOC (the command post), and reported
correctly; unreported people can keep a mission from ending.

**[exe / observed]** The Report submenu offers only the reports that apply to what you are looking
at, for example Contact, Down, Neutralized, Evacuate. There are separate report lines for suspects,
hostages and civilians (`SUS_SECURED`, `HOST_SECURED`, `CIVI_DOWN`, `HOST_EVAC_DONE` ...), plus
`Area Cleared`, `Compromised` and `OFFICER_DOWN`.

Optiwand (mirror) reports are structured: `MIRROR_CLEAR` (nothing), `MIRROR_SUS` (suspect),
`MIRROR_HOST` (hostage), `MIRROR_CIVI` (civilian), `MIRROR_THR_WEAP` (armed threat), with "+1" / "++"
versions for more than one person.

**[suggestion]** Keep a per-person record (seen, complied, secured, down, dead, evacuated, reported)
and drive both the report menu and the end-of-mission check from it.

## 7. Threat points and how officers pick what to look at (from the code)

**[exe, read from the disassembled swat.exe]** This section comes from reading the program's machine
code, not from guessing at names. Addresses are for swat_original.exe (GOG), in case anyone checks.

**The map's hidden AI layer.** A level is split into *cells* (roughly rooms / hall sections). Each
cell knows its doorways (to neighbouring cells) and holds a list of up to 100 placed points. The map
also contains `threatnode` objects; on load the game checks each one sits inside a valid cell.

**Each team gets its own "things to check" list per room** (cell code at 0x4ccc90). It is rebuilt
from where the team is standing and holds positions with an importance number. The higher the
number, the sooner it gets checked. Values from the game's AI settings:

| Entry | Importance |
|---|---|
| Doorway into a neighbouring room the team cannot see into | 7.0 (`ThreatOpenDoor`) |
| Placed points in the room (threat points) | 6.9 (`ThreatNode`) |
| Special door case | 6.8 (fixed in the program) |
| Doorway into a neighbouring room that can be seen into | 3.0 or 5.0 |
| The spot the order was given on, or a person seen | 3.0 (`Threat`) |
| Non-threat (e.g. a civilian) | 2.0 (`NonThreat`) |

Rules found in the list code:
- The list is kept **sorted**: highest importance first, nearer first when two are equal. No
  duplicates (points within a small distance of each other count as the same point).
- Points **too close to the team** when the list is built are left out (they count as already seen).
- Points along the path the team already walked are pre-marked as checked.
- Each officer takes **the first entry not yet checked**, goes to look at / cover it, and marks it
  done. The room is clear when nothing is left.

**Picking where to stand** (position scorer at 0x4cd430, cover picker at 0x4fb220). The game looks at
the small grid squares around the officer (within `ClearRadius`, `ViewRadius` or `CoverRadius`
squares) and gives each one a score (lower is better), roughly:

```
score = distance from the square to the thing to look at
        (halved if the square is on the preferred side)
      - 0.75 x distance the officer would move
      + big penalty if another officer is standing or heading within CharacterClearance
      + penalty if the square is very close to where the officer already is
```
Squares are skipped if the officer cannot see the target from there, if it is out of range, or if
it is farther away than the target itself. The best few are kept in a sorted list and the officer
takes the top one. `CoverDistance` (1200) limits how far an officer will go for cover.

**Where the variety between playthroughs comes from**

There is **no dice roll** in the officers' "what to check" list or in their choice of spot. The same
inputs would give the same clear. The inputs are what change:
1. **Where the team is when the list is built.** Distance breaks ties, and points too close are dropped,
   so stacking on the other side of a door or arriving a step later changes the order.
2. **Door states.** An unseen doorway is 7.0 but becomes 3.0 or 5.0 once it can be seen into, so who
   opened what, and when, reshuffles the list.
3. **Officers avoid each other's spots.** Whoever picks first takes the best spot, so the second officer's
   choice depends on timing.
4. **People.** A seen person goes on the list (3.0), and handling them interrupts clearing. Suspect and
   civilian placement is randomised, and the suspect AI uses the dice a lot (random hiding spots,
   random wander points, percentage rolls for reactions). That randomness ripples into what the
   officers do.

The officers' own random rolls that were found are almost all speech variety (which line they say),
plus a couple of small ones in movement and in suspect handling.

**AI settings and their default values** (read by the game at start; distances are multiplied by
2/3 into game units, times are in milliseconds):
`ClearingDistance 270, CoverDistance 1200, MinThreatRange 81, CharacterProximity 54,
CharacterClearance 36, PositionRatingCheckDistance 54, MaxViewRange 1000, LeanDistance 81,
FiringBlindRange 240, ThrowDistance 300, BangRoomThrow 40, FlashbangDelay 500, GasDelay 2000,
StateChangeDelay 10000, SeenDelay 2000, NotSeenDelay 10000, StressDelay 4000, RestraintWait 10000,
ClearRadius 5 / ViewRadius 4 / CoverRadius 3 (grid squares, limited to 2..7)`.
Noise loudness: `StealthOpenDoor 5, NormalOpenDoor 10, DynamicOpenDoor 25, BlowOpenDoor 200,
ShootOpenDoor 120, Flashbang 150, Gas 30, YellAtSuspect 45, Speak 15, Walk 3, Run 10`, fading by
`DecayPerSecond 5` and with distance (`UnitsPerSoundDecay 75`).

**[suggestion]** For a new game: give each room a list of threat points (hand-placed, or generated at
corners, doorways and behind furniture for procedural levels), sort them by importance and distance
from the team, and have each officer claim the top unclaimed one. Add a small random tiebreak if you
want more variety than SWAT 3 has.

---

Sources on the game's behaviour:

- GameSpot, SWAT 3 review: https://www.gamespot.com/reviews/swat-3-close-quarters-battle-review/1900-2533326/
- GameSpot, SWAT 4 review (describes the SWAT 3 team split and commands): https://gamespot.com/reviews/swat-4-review/1900-6121423/
- COMBATSIM.COM, SWAT 3 GOTY review: https://www.combatsim.com/memb123/htm/2002/03/swat3
- Codex Gamicus, SWAT 3 (stealth / dynamic, response time): https://gamicus.fandom.com/wiki/SWAT_3:_Close_Quarters_Battle
- Wikipedia, SWAT 3: https://en.wikipedia.org/wiki/SWAT_3:_Close_Quarters_Battle
- SimHQ, Using real world tactics (mirroring, stacking, entry): https://www.simhq.com/_land/fps_021b.html
- MobyGames player reviews (AI weaknesses): https://www.mobygames.com/game/2651/swat-3-close-quarters-battle-elite-edition/reviews/
- Cyberly walkthrough (reporting, stealth/dynamic): https://www.cyberly.org/game-cheats/pc-walkthroughs/swat-3-elite-edition.html

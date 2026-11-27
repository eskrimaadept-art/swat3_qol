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
| Stack (Stack Up) | Line up on both sides of a door, ready to enter |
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

## 7. What the QoL mod had to fix (useful lessons)

- The command menu opened at the top level; players wanted it to open straight at the selected team's
  orders, with the reports that apply right now listed first.
- Switching teams needed a quick key with a visible confirmation.
- Restraining needed a "look and press interact" shortcut instead of digging through the menu.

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

# Tactical team AI: behaviour specification

A description of how a SWAT-style police team AI should **behave**, written for a new game
(clear_your_corner, Godot). It is a clean-room hand-off:

- It describes **what the AI does**, as a player would see it, and the general ideas behind it.
- It contains **no code, no data, no internal names and no numbers** taken from any existing game.
  Every number in it is a fresh suggestion to tune by playtesting.
- Whoever implements it should build from this text only, in their own way, and should not look at
  any other game's program files or reverse-engineering notes.

Distances are in metres, times in seconds.

---

## 1. The team

- The player leads an **element** of five: the leader (player) plus two **teams** of two officers,
  called Red and Blue.
- Orders go to the whole element or to one team. One key switches which one is being commanded,
  with a clear on-screen confirmation.
- Teams can be split up: one team holds a door while the other goes round to a second door.
  A small camera view from a team's officer is useful when they are out of sight, and orders can
  still be given to them from it.
- Inside a team, the team decides who does what: who opens the door, who throws, who goes first.
  The player gives the order to the team, not to individual officers.

## 2. Giving orders

- A command menu opens on a key and is driven by **number keys**, with sub-menus.
- **What is offered depends on what the player is aiming at and the current situation:**
  - a closed door gives entry options
  - a locked door adds pick lock
  - an open doorway gives clear options without breaching
  - a person gives restrain options
  - open floor gives move and cover options
- A clean way to build this: a table of menu entries, each with conditions (target type, door
  state, movement mode, items the team carries). The menu shows only the entries whose conditions
  are true right now.

Orders the team should understand:

| Order | What happens |
|---|---|
| Fall in | Follow the leader in a loose file |
| Move to | Go to the aimed-at spot |
| Cover | Hold a position and watch an area, doorway or exit |
| Stack up | Line up on both sides of a door, ready to enter |
| Check door | Find out whether it is locked, without opening it |
| Look under / around | Use a camera or mirror at the door and report who is inside |
| Pick lock | Quiet, slow unlock |
| Open and clear | Open the door, enter and clear |
| Breach and clear | Force the door (charge or shotgun) and clear |
| Open or breach, then flashbang or gas, then clear | Same with a device thrown in first |
| Use one item | Throw a flashbang, gas or chemlight, or place a charge, without entering |
| Restrain | Handcuff a person who has complied |
| Secure weapons | Pick up dropped weapons |
| Disable | Deal with a trap or bomb |
| Report | Tell command about a person, an area cleared, an officer down, and so on |

## 3. Stealth and dynamic

The element is always in one of two modes, and the player can switch:

- **Stealth:** walk slowly, talk quietly, look under doors before opening, pick locks, no
  flashbangs. Suspects may not know the police are there.
- **Dynamic:** move fast, shout commands, breach doors, throw flashbangs.
- Switch to dynamic automatically when the team is spotted or shots are fired.
- Every behaviour reads the mode: movement speed, how much noise actions make, which entry methods
  are allowed, whether officers shout.

## 4. Entering a room

The procedure for one team on one door:

1. **Stack.** One officer on each side of the door frame, never standing in front of the door.
   Which side is the "hinge" side and which way the door swings decide who opens.
2. **Check** (optional, usually in stealth). Look under the door and report what is seen: nothing,
   a suspect, a hostage, a civilian, an armed person, or more than one.
3. **Open or breach.** The opener opens, picks or breaches. Everyone else stays out of the line of fire.
4. **Device** (optional). Throw the flashbang or gas into the room, wait for it to go off, and stay
   outside its effect radius. Own officers can be caught by it if they are careless, so make sure
   they are not.
5. **Enter.** The first officer goes through and turns toward one corner. The second goes the
   other way, crossing or hooking round the door frame. Each officer moves along the wall to a
   spot a few metres into the room.
6. **Clear** (see section 5). Look at every spot that needs checking, then hold.
7. **Handle people.** Shout compliance, cover anyone found, restrain those who comply.
8. **Report** the room clear.

Build each step as a small state with a timeout and a "done" check. The team moves to the next step
when all its officers are done, which also gives a clean point to cancel or change the order.

## 5. Clearing a room: threat points

This is the heart of it.

**Rooms and threat points.**
- Split each level into **areas** (rooms, hallway sections) that know their doorways and which areas
  they connect to.
- Give each area a set of **threat points**: spots where a person could be that an officer must
  look at before the area counts as clear. These go in corners, behind furniture and counters, in
  alcoves, under stairs and at doorways to other areas.
- For procedural levels, generate them: room corners, the far side of large objects, points just
  inside each doorway, and any spot not visible from the room's entrances.

**A "to check" list per team per area.** When a team starts clearing an area, build a list of
things to look at and give each an importance:

| Thing | Importance (highest first) |
|---|---|
| Doorway into a neighbouring area the team cannot see into yet | highest |
| The area's threat points | high |
| Doorway into a neighbouring area the team can already see into | medium |
| The spot the order was given on, or an armed or unknown person seen | medium |
| A known non-threat (a civilian who has complied) | low |

Rules for the list:
- Sort by importance, then by distance (nearer first).
- Merge points that are almost on top of each other.
- Leave out points the team is already standing next to, and mark points that were in plain view
  on the way in as already checked.
- Each officer **claims the top unclaimed entry**, moves where they can see it, looks at it, and
  marks it done. The area is clear when every entry is done.
- Rebuild or re-sort the list when something changes: a door opens, a person appears, an officer
  goes down.

**Choosing where to stand.** Don't use fixed spots. Look at candidate positions around the officer
(a small grid or sampled points) and score each one. Lower is better:

```
score = distance from the candidate to the thing being checked
      - a bonus for moving deeper into the room (so officers don't hang back in the doorway)
      + a large penalty if another officer stands or is heading within ~0.7 m
      + a penalty if the candidate is barely different from where the officer already is
      (optionally lower the score if the candidate is on the preferred side, e.g. the officer's own sector)
```
Throw out candidates that have no line of sight to the target or are out of range. Take the best
one. Reserve it so the other officer picks around it.

**Why this gives variety for free.** Nothing above is random, but the result depends on where each
officer is, which doors are open, who claimed what first, and where people are. So the same room
plays out differently from run to run. If more variety is wanted, add a small random amount to the
tie-break between equal entries or near-equal positions.

## 6. Suspects and civilians

Behaviours they can be in:
- **Idle:** wander, patrol, stand guard, sleep, look around.
- **Alerted:** hunt toward a noise or gunfire, take cover, hide, find a better hiding place.
- **Fight:** ready to attack, attack, fire blindly around a corner, reload or recover in cover.
- **Hostage:** take a hostage, move with a hostage, threaten or shoot the hostage.
- **Flee:** run, or wait for a chance to escape.
- **Give up:** surrender, comply (hands up, kneel), be restrained.

Driving values for each person:
- **Aggression** (fixed per person, raised on harder difficulty).
- **Stress**, which goes up when:
  - officers shout at them
  - a flashbang or gas goes off
  - they are aimed at
  - shots are fired nearby
  - officers are seen close by

  It goes down slowly over time.
- When stress beats aggression, the person tends to comply. Otherwise they flee, hide or attack.
  Roll some chance so it isn't predictable.

**Noise.** Every action makes a noise with a loudness (walking quietly < talking < running <
opening a door < shouting < kicking a door < shotgun breach < flashbang < explosive breach).
Noise fades with distance and over time, and suspects remember where they last heard something.
Stealth mode keeps the team's noises low.

**Placement.** Randomise where suspects and civilians start (from a set of allowed spots per level)
so every run is different. Their randomness then ripples into how the team clears.

## 7. Compliance, restraint and reports

- Officers shout compliance when they see a person, and the player can shout too. Repeated shouting
  raises stress.
- Only a complying person can be restrained. An officer covers while another cuffs.
- Every person met must be **reported** to command, as one of these:
  - seen (contact)
  - complied
  - secured
  - down
  - dead
  - evacuated

  Officer down and area cleared are reports too. A mission can't end until everyone is accounted for.
- Keep one record per person (seen, complied, secured, down, dead, evacuated, reported). Drive the
  report menu and the end-of-mission check from it.

## 8. Mistakes to avoid

Problems players complain about in this kind of game:
- Officers standing in the doorway or in front of the door instead of beside it.
- Officers walking into their own flashbang or gas.
- Officers entering before the flashbang has gone off, or waiting so long it no longer helps.
- Officers who won't take the far side of a room because the near corner already "looks" clear.
- Menus that need too many key presses for common things (restrain, switch team).

## 9. Starting values to tune

Fresh suggestions for a first version, not taken from any game:

| Setting | Start at |
|---|---|
| Distance officers move into a room when clearing | 3 m |
| Personal space between officers | 0.7 m |
| Points closer than this to the team count as already seen | 1.5 m |
| Max distance an officer will go to reach cover | 15 m |
| Search radius for standing positions | 2.5 m |
| Flashbang effect radius / wait before entering | 4 m / 1.2 s |
| Gas effect radius / wait before entering | 5 m / 3 s |
| Delay before reacting to something newly seen | 0.3 s on hard, 0.8 s on easy |
| Time a suspect remembers a noise | 20 s |
| Time a complying person stays complying without pressure | 15 s |

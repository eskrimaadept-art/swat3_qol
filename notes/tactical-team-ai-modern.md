# Tactical team AI: modern architecture version

A companion to `tactical-team-ai-spec.md`. That file says **what** the police team and the suspects
should do. This one says **how to build it** with present-day game AI techniques, for Godot 4.

It is clean-room like the spec. It holds no code, data, names or numbers from any existing game.
All numbers are suggestions to tune.

The behaviour stays the same as in the spec:
- stack, check, open, device, enter, clear, hold
- threat points and a per-team "to check" list
- stress against aggression for suspects

The difference is that each piece becomes a reusable system instead of one big hand-written state
machine.

---

## 1. The big picture: layers

```
  Player orders
       |
  ELEMENT COMMANDER   one per element; turns an order into a plan for each team
       |
  TEAM COORDINATOR    one per team; runs the plan, hands out roles, claims and positions
       |
  OFFICER BRAIN       one per officer; behaviour tree that carries out its current task
       |
  SHARED SERVICES     perception, memory, navigation, tactical queries, area knowledge
```

- Orders flow **down** as tasks, and results flow **up** as events (done, failed, contact,
  officer down).
- Each layer only talks to the layer next to it, so a team can work without the player watching.
- An AI-led second element is just the same commander driven by a script instead of the player.

## 2. Shared services

### 2.1 Perception (sight and hearing)

- **Sight:** each character has a view cone (wide and short when alert, narrow and long otherwise)
  and checks a few body points of each candidate (head, chest, hips) with ray casts. Spread the
  checks over several frames: each character re-checks each target a few times a second, not every
  frame.
- Visibility is not instant. Use a **detection meter** that fills faster when the target is close,
  lit, moving or in the centre of the view, and drains when the target is out of sight. Officers and
  suspects have different fill speeds, and difficulty scales the suspects' speed.
- **Hearing:** every action posts a **sound event** with a position, loudness and type. Listeners
  within range get it, muffled by walls (cheap version: halve loudness per closed door on the
  navigation path between them).
- Perception does not decide anything. It only writes facts into memory.

### 2.2 Memory (what each character believes)

- Each character keeps **beliefs**, not truth: "suspect last seen here, 4 s ago, armed, moving
  left". Beliefs fade, and a stale belief becomes a search area instead of a target.
- Each team keeps a **shared team memory** fed by its officers. Radio sharing to the other team can
  have a short delay, which reads well.
- The **blackboard** is the key-value store a behaviour tree reads. It holds the current task, target,
  claimed point, reserved spot and so on, and is filled from memory.

### 2.3 Area knowledge: what has been cleared

Replace "is this room clear?" flags with an **area knowledge map**:
- Divide the walkable space into small cells (a coarse grid at ~1 m, or the navigation mesh's
  polygons).
- Each cell holds:
  - `seen_time`: when an officer last had eyes on it
  - `danger`: a score, raised by contacts, gunfire and unknown doorways
- Officers' vision **paints** cells as seen, every perception tick.
- A room is clear when all its cells and threat points were seen recently enough and nothing hostile
  is known inside.
- Cells go "stale" again slowly (a suspect could have moved in). Each mission sets how fast, from
  "never" for easy to a few minutes for hard.

This also feeds the HUD (an optional "cleared areas" overlay) and the after-action screen.

### 2.4 Threat points, generated

Keep hand-placed threat points as an option, but generate them too. This is needed for procedural
levels:

1. For each room, sample candidate points across the floor (a grid, or random points on the navmesh).
2. From each room entrance, find which candidates **cannot be seen** from the doorway. Corners,
   behind furniture and alcoves fall out naturally.
3. Cluster the hidden candidates and keep one point per cluster. Add one point just inside each
   doorway to another room.
4. Store them on the room with a **kind** (corner, behind cover, doorway, stairs) and a **base
   importance**.

Do this when the level is generated or loaded, not every frame.

### 2.5 Navigation

- Godot's `NavigationServer3D` with a baked navigation mesh, and a `NavigationAgent3D` per character.
- Turn on avoidance for crowds. On top of that, officers **reserve** the spot they are going to
  (see 2.7) so two officers never pick the same place.
- **Doors are smart objects:** each door carries its own data:
  - stack slots on both sides
  - hinge side and swing direction
  - open, breach and throw points
  - lock state
  - an "occupied" flag

  The team reads these instead of working out geometry on the fly.
- Navigation links across doorways open and close with the door state.

### 2.6 Tactical position queries

This is the modern form of "score candidate positions". A small query system, used everywhere:

```
query  = generate candidates  ->  filter  ->  score  ->  pick best
```
- **Generators:** ring around a point, grid in a room, points along a wall, the door's slots,
  or the navmesh near a point.
- **Filters:** reachable, line of sight to the target, outside a flashbang radius, not reserved,
  inside the current room.
- **Scorers** (weighted, normalised 0..1, summed):
  - near the target
  - covers the most unchecked threat points
  - deeper into the room
  - away from the doorway's fatal funnel
  - in cover from known threats
  - short walk
  - inside the officer's own sector
- Tune the weights per query type, for example "clear position", "cover position", "stack slot",
  "restrain approach" and "hide spot" for suspects.
- Run queries spread over frames, and cache results for a moment.

One system then gives clearing spots, cover spots, suspect hiding spots and flee spots.

### 2.7 Claims and reservations

A small **claims board** per team:
- Threat points, positions and targets ("I'm covering suspect 3") can be claimed. Another officer
  skips or penalises claimed things.
- Claims time out if the claimer dies or is reassigned.
- Two officers wanting the same thing: the closer one wins.

## 3. The officer brain: behaviour trees

Use a **behaviour tree** per officer, with a small state machine above it for the officer's overall
condition (normal, flashed, wounded, down). For Godot, the LimboAI or Beehave add-ons give both, or
write a small one.

The root is a priority selector. The first branch that can run wins:

```
Selector
 |- Down / incapacitated            -> play state, call out
 |- Immediate threat in view        -> engage / order compliance (rules of engagement, section 5)
 |- Person to handle                -> cover, shout, restrain when complying (if this is my task)
 |- Current task from team          -> sub-tree for that task (stack, open, throw, enter, clear, cover, follow)
 |- Idle                            -> follow leader, watch the nearest unchecked direction
```

Each task sub-tree is short and built from reusable pieces:
- MoveTo(query)
- Face(point)
- WaitFor(event)
- Use(door action)
- Throw(device, point)
- Claim
- Report

For example, "clear room":

```
Sequence
 |- Claim next threat point from team list     (fails when none left -> success, room done)
 |- Run tactical query "clear position" for it
 |- MoveTo(result) while aiming at the point   (aim leads, body follows)
 |- Look at point until area-knowledge marks it seen
 |- Mark point checked, release claim
 |- Repeat
```

Interruptions are free with this layout: when contact appears, the higher branch takes over. When
it is dealt with, the officer drops back into the same clearing loop with the list intact.

**Aiming and attention:** keep head and gun aim separate from walking. Officers walk to their spot
while their muzzle sweeps the most important unchecked point. That one detail makes them look far
more professional.

## 4. Team coordinator: plans for multi-step orders

A door entry is a short **plan** with roles and steps. Two good options:

- **Data-driven playbooks (simplest):** each order is a list of steps with roles, written as
  resources. For example, breach, flash and clear:

  | Step | Who does it | Done when |
  |---|---|---|
  | 1. Stack | Both officers | Both are in their slots |
  | 2. Breach | Opener | The door is open |
  | 3. Throw | Thrower | The device has gone off |
  | 4. Enter | Both, one after the other | Both are inside |
  | 5. Clear | Both | The room's list is empty |
  | 6. Report | The team | Done |

  The coordinator assigns roles by position (who is on the hinge side, who carries a flashbang) and
  moves on when each step's "done" event arrives.

- **HTN planning (more flexible):** describe tasks as methods that break down into smaller tasks
  depending on the world. "Enter room" becomes "pick lock, then open" if the door is locked and the
  mode is stealth, or "breach" if dynamic, or "just enter" if already open. Good when there are many
  item and door combinations, or for an AI-led element that must choose its own entries.

Either way:
- The coordinator holds the team's **"to check" list** for the current room. It is built from the
  room's threat points plus doorways and known people, sorted by importance, then by distance.
  Officers claim from it.
- Failures go up as events. A jammed door, an officer down, or the team itself in a flashbang radius
  each lead to a re-plan, a report to the player, or a simpler fallback.
- Timeouts on every step, so the team never freezes.

## 4b. Element planner (HTN) in detail

The element commander uses a **hierarchical task network (HTN) planner**. It takes a high-level
goal ("clear this room", "clear this floor", "rescue the hostage in the office") and breaks it down,
step by step, into tasks the two teams can run as playbooks.

### What the planner knows: the world state

A small, plain snapshot, rebuilt from team memory whenever the planner runs:

- **Rooms:** cleared or not, when they were last seen, people known inside (armed, hostage, complying), threat level.
- **Doors:** which rooms each connects, open, closed or locked, whether it has been checked, whether it is trapped (if known), and which sides are stackable.
- **Teams:** where they are, status (ready, busy, hurt, down), what they carry (flashbangs, gas, charges, lockpicks, a camera for under doors).
- **Element:** mode (stealth or dynamic), the player's standing orders, any rooms or doors the player has reserved for himself.

The planner works on this copy, never on the live game, so planning is safe and cheap.

### Tasks

- **Primitive tasks** are the playbooks the team coordinator already runs: stack, check door, pick
  lock, breach, throw device, enter and clear, hold, cover, restrain, move to, report. Each has:
  - **conditions:** what must be true to use it
  - **effects:** what it makes true in the copied world state
  - **cost:** time, noise and risk
- **Compound tasks** are bigger goals with several **methods**, ways to break them down, tried in
  order of preference.

### Example methods

```
ClearRoom(R)
  method "already safe":    R cleared recently                    -> nothing
  method "open doorway":    a door to R is open                   -> EnterAndClear(team, door)
  method "stealth":         mode = stealth, door closed           -> CheckDoor; GainEntryQuiet; EnterAndClear
  method "dynamic":         mode = dynamic                        -> GainEntryLoud; [Device]; EnterAndClear
  method "two-door entry":  R has 2 usable doors, both teams free -> Team A takes door 1, Team B door 2,
                                                                     both stack, then a synchronised entry

GainEntryQuiet(door)
  method "unlocked":  not locked                    -> Open
  method "pick":      locked, has lockpick          -> PickLock; Open
  method "fallback":  locked, no lockpick           -> ask the player, or switch to GainEntryLoud if allowed

GainEntryLoud(door)
  method "kick / ram":  normal door                 -> Breach(manual)
  method "shotgun":     has breaching rounds        -> Breach(shotgun)
  method "charge":      has a charge, door is heavy -> PlaceCharge; Breach(explosive)

Device (optional step)
  method "bang":   people likely inside, has flashbang, no hostage near the door -> Throw(flashbang)
  method "gas":    barricaded suspect suspected, has gas                         -> Throw(gas)
  method "none":   room likely empty, or stealth                                 -> nothing

ClearArea(list of rooms)
  -> order the rooms by a route (nearest first, never leaving an uncleared room behind the team),
     then ClearRoom for each, alternating teams so one covers while the other enters
```

### Choosing between methods

- Methods are tried in a **preference order**, so the plan is predictable and readable.
- Add a **cost check** where it matters. Sum the cost of each method's steps (time, noise, risk to
  officers, risk to hostages) and pick the cheapest that works.
- The mode changes the weights. Stealth makes noise very expensive, dynamic makes time expensive.
- **Player standing orders** act as rules, not suggestions. "No explosives" removes those methods.
  "Red holds this door" keeps Red out of the plan.

### Running the plan

1. The planner outputs an ordered list of primitive tasks, each assigned to a team. Synchronised
   steps are marked ("both teams stacked → then entry on a go").
2. The element commander hands each team its next task and waits for **done** or **failed**
   events.
3. Before each task starts, its conditions are **checked again** against the current world. If they
   no longer hold, **re-plan** from the current state.
4. **Interrupts** also cause a re-plan:
   - contact
   - officer down
   - a door turns out locked or trapped
   - the player gives a new order
   - a hostage is spotted

   Plans are short, so re-planning costs almost nothing.
5. Keep a **plan cooldown** (e.g. at most once a second per element, unless something urgent
   happens) so the team doesn't flip-flop between plans.

### Working with the player

- **Player-led element:**
  - A direct order like "Red, breach, bang and clear this door" becomes a one-step goal. The planner
    only fills in the details: who stacks where, which breach the kit allows, and fallbacks if the
    door is locked.
  - The player can also give **bigger orders**, such as "Blue, clear the hallway rooms". The planner
    then builds the sequence and reports progress.
- **Show the plan:** a short readout ("Blue: checking door 2, then pick lock, then clear office"),
  plus markers on the map, so the player understands what the team is about to do and can
  cancel it.
- **Asking instead of guessing:** when a method needs something only the player should decide (use
  explosives near a hostage, split the element), the planner pauses and asks with a one-key prompt.

**AI-led element** (a second element, co-op stand-in or test bot):
- The same planner, given a mission-level goal: "clear the building", "reach the hostage",
  "secure the exits".
- It chooses entries, splits teams and orders rooms by itself.

### Performance

- The world snapshot holds a few dozen rooms and doors, and plans are a few levels deep, usually
  under 30 steps. Planning takes well under a millisecond.
- Plan only on events (new order, task done or failed, interrupt), never every frame.
- At most two elements are planning, so the planner adds nothing noticeable to the 50-character
  budget.

### Debugging

- Log every plan: the goal, which methods were tried and why each was rejected, the final steps
  and their costs.
- Have an on-screen plan view per element. Most "the AI did something dumb" reports end up being
  answered by reading this log.

## 5. Rules of engagement as a policy layer

Keep "may I shoot" out of the behaviour trees. A single **ROE check** that any branch calls:

- Inputs:
  - the target's belief (armed, aiming, firing, complying, fleeing)
  - the mode
  - the player's standing orders ("hold fire", "weapons free")
- Output: one of
  - **shoot**
  - **less-lethal**
  - **shout and cover**
  - **hold**
- Officers shout compliance first unless the threat is immediate. Log every decision. That gives the
  after-action report and penalties for free, and makes bugs easy to find.

## 6. Suspects and civilians: utility AI

Suspects have more open choices, so **utility scoring** fits better than a fixed tree:

- Each possible action is scored 0..1 from **considerations**, small curves over inputs:
  - **Comply:** stress high, aggression low, officers close and aiming, no weapon in hand.
  - **Attack:** aggression high, weapon in hand, has a line of fire, the officer isn't aiming at them.
  - **Take cover / reload:** under fire, low ammo, cover nearby (tactical query).
  - **Hide:** heard police, not yet seen, a hiding spot is reachable (tactical query).
  - **Flee:** stress high, aggression medium, an escape route exists.
  - **Take a hostage:** cornered, a civilian is close, high aggression.
  - **Investigate:** heard something, calm, curious personality.
  - **Idle routine:** nothing going on.
- Pick the best, with a little **randomness** (pick among the top few, weighted) and **momentum**: the
  current action gets a small bonus so they don't flicker between choices.
- Each chosen action runs as a small behaviour tree, the same as for officers.
- **Personality** sets the curves per person: nervous, fanatic, cowardly, veteran.
- **Difficulty** shifts aggression and reaction speed.

**Stress model:** one value per person.
- It rises from events: shouted at, flashbang, gas, aimed at, shot at, a friend down, officers in view.
- It decays over time.
- Short-term **shock** (flashbang) is separate from slower **morale**, so a flashbang gives a window of
  compliance that closes again if nobody acts.

Civilians use the same system with no attack options and a much higher chance to comply.

## 7. Director (optional)

A light **director** watches the whole mission, without cheating the rules:
- At level start it places suspects, hostages and civilians from the allowed spots, to keep
  variety without unfair setups (no suspect behind every door).
- It can nudge idle suspects to move around rooms the team hasn't reached, so stealth play stays
  tense and cleared rooms aren't permanently safe.
- It never teleports anyone or gives suspects knowledge they didn't perceive.

## 8. Variety, on purpose

- Officers: deterministic core, plus a small random tie-break in list order and position picking.
  Natural variety also comes from timing, door states and claims.
- Suspects: weighted-random choice among the best actions, random start positions, personalities.
- **Seeded randomness:** one seed per mission, saved with replays. Bugs become reproducible and
  players can share "seeds".

## 9. Debugging tools (build these early)

- Draw in the world:
  - view cones
  - detection meters
  - the area knowledge map (seen and stale cells)
  - threat points with their importance and claimed or checked state
  - query candidates coloured by score
  - reserved spots
- An on-screen panel per character showing:
  - the active behaviour tree branch
  - the current task
  - the top 3 utility scores
  - stress and aggression
- A **replay log** of AI decisions with timestamps and the seed.
- A test level per behaviour (each door type, an L-shaped room, a room with a pillar, a long hall
  with side doors), run automatically after changes.

## 10. Performance budget

**Scale to design for:** up to **50 AI characters** in a mission (officers, suspects, civilians,
hostages); the biggest levels will have about 35-40. Target: the whole AI under **~2 ms per frame**
at 50 characters on a mid-range PC.

**Thinking rate**
- Behaviour trees and utility scoring tick at ~10 Hz, staggered so characters don't all think on
  the same frame. Movement and aiming still update every frame.
- Re-plan and re-sort lists on events (door opened, contact, officer down), not on a timer.
- **Activity levels** per character, set by distance in rooms from the nearest officer:
  - Active (same or next room): full rate.
  - Nearby (2-3 rooms away): ~2-4 Hz, simplified perception.
  - Far: ~1 Hz, no sight checks, only sound events and scripted routines.

**Perception** (the costliest part, because it grows with characters x characters)
- Only consider targets in the same or neighbouring rooms (rooms know their neighbours).
- Cheap rejects before any ray: distance, outside view cone, behind a closed door.
- Each character re-checks each remaining target 3-5 times a second, spread across frames, with
  at most 2-3 rays per check (head, chest, hips; stop at the first hit).
- Use a spatial grid or the room lists to find nearby characters. Never loop over all 50 for all 50.

**Area knowledge and threat points**
- At level load or generation, precompute a **visibility table**: which floor patches and threat
  points can see each other. Store it per room, plus doorway links. At runtime "what does this
  officer see?" is a lookup plus a view-cone test, not ray casts.
- Only update rooms that contain or border an officer.

**Tactical queries**
- At most ~50-150 candidates per query. Filter cheap tests first (distance, reserved) and
  line-of-sight last, using the visibility table where possible.
- Spread a query across 2-3 frames. Cache results per room and reuse them until something changes.
- Limit to a few queries in flight at once, in a queue, with officers first.

**Navigation**
- Path requests go through Godot's navigation server, a handful per frame at most, queued.
- Re-path only when the destination or a door state changes.

**Language**
- Write decision logic (trees, playbooks, utility) in GDScript.
- Keep the hot loops (visibility precompute, query scoring, perception filtering) in small separate
  modules, so they can move to C# or C++ (GDExtension) if profiling shows they need to.

**Measure**
- Have a built-in profiler overlay: AI ms per frame split into perception, queries, trees and navigation.
- Keep a stress-test level with 50 characters all alerted at once. It must stay inside the budget.
- If a web export is ever wanted, assume half the budget (single core, slower). Lean on the
  activity levels and precomputed tables.

## 11. Suggested build order

1. Navigation, doors as smart objects, and sight and hearing perception, with debug drawing.
2. Officer behaviour tree with follow, move to and cover. Tactical queries.
3. Threat point generation, area knowledge map, and "clear room" for one team.
4. Team coordinator with playbooks: stack, open, enter, clear. Then the device steps.
5. Suspect utility AI with stress, then compliance and restraint.
6. Rules of engagement, reports and the after-action log.
7. Second team, element orders, and an AI-led element if wanted.
8. Director and difficulty tuning.

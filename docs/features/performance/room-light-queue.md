# Faster Room Lighting

Rooms light up much sooner when you enter a lot, change floors or switch lamps. The lot you are on and the floor you look
at go first, rooms reach their final look in fewer steps, and several small rooms are lit per frame. When you switch one
lamp or all the lights of a house, the rooms, the furniture, the ground and the trees change together, in a single
frame, once the new light is ready. The final lighting is the game's own.

## Status

| | |
|---|---|
| Availability | Released in 2.1.0 or earlier (on by default since its introduction). Lamp switches all at once and Quick update for lamp switches (Experimental until 2.15.0), an atrium's stories changing together and the quick return of empty light object removals: Released in 2.7.0. Lamp edits all at once (was *Lamp switches all at once*; every lamp edit, the lamp's own story shown first) and shorter waits for an edit's rooms: Released in 2.12.3. Classic: show all floors together (Lamp lighting Classic): Released in 2.13.0. Automatic lamps first and the step budget of the extra solves: Released in 2.14.0. A lamp edit resends only its own lot's rooms near openings: Released in 2.17.0 |
| Default | On |
| Menu | Game > Performance > Camera and lighting > *Faster room lighting* |
| Configuration | `[patches.RoomLightQueue]` in `ApexRadiance.toml` |
| Source | [`features/room_light_queue.{h,cpp}`](../../../features/room_light_queue.cpp), [`features/atrium_hold.{h,cpp}`](../../../features/atrium_hold.cpp), [`features/room_ambient_policy.h`](../../../features/room_ambient_policy.h), [`patches/performance_patches.cpp`](../../../patches/performance_patches.cpp) |

## The problem

The game solves room lighting one room at a time for the whole world, and picks the next room only on the next frame.
Its priority rule puts every pending first solve of every loaded lot ahead of any upgrade of the story being viewed, and
each room climbs a three-step detail ladder with one full solve per step. From entering a lot to the last room solve can
take many seconds, of which only a small part is solve work: the cause is the queue, not the solve itself.

## How Apex Radiance solves it

Six changes to the queue, each checked against the Steam bytes and left off when they differ:

1. **Viewed lot first.** Rooms of the priority lot on the camera's story get the game's priority x4000, rooms below it
   x2000. While Night Lighting's full-detail-all-floors policy is on, every floor of the priority lot gets x4000.
   A roofed room no solve has ended in yet draws black, so its first solve, a few milliseconds, goes before all others.
2. **No middle step.** A finished class-0 solve steps straight to the room's target detail class.
3. **Requeues keep the class.** A room solved before goes straight to its target class when it is invalidated.
4. **Several rooms per frame.** After the game's scheduler makes a room of the priority lot current, Apex solves it at
   once and picks the next, until 4 ms are used (1 ms while the camera moves; with the camera still, 1 to 4 ms by the
   frame-time pacing of [Lot Lighting While Moving](lot-lighting-motion.md#how-apex-radiance-solves-it)) or a room does
   not finish.
5. **Stranded rooms.** A room waiting at a class above its current target (its story left the camera's view) gets the
   lowest priority instead of zero, so it is solved last rather than never.
6. **Empty light maps.** An object removal from a level's five light maps returns at once when the five maps are
   empty (the game walks them for twelve levels per removal).

Two further parts handle lamp edits, *Lamp edits all at once* and *Quick update for lamp switches* (below), and
the stories of an atrium (a double-height room is one room per story) always change together.

## Settings

| Menu label | TOML key | Type | Default | Range | Effect |
|---|---|---|---|---|---|
| Faster room lighting | `[patches.RoomLightQueue] enabled` | bool | on | | Turns all six changes and the lamp switch parts on. A missing key reads as on |
| Lamp edits all at once (was *Lamp switches all at once*) | `[patches.RoomLightQueue] switchAllAtOnce` | bool | on | | After any lamp edit the lamp's own story shows its new light when solved, and the other stories change in one frame once their final light is ready (see "Lamp edits all at once" below); the quick pass is not used meanwhile. With Lamp lighting Classic every story, the lamp's own included, changes in the same frame ("Classic: show all floors together" below). Needs the solve hooks of Night Lights' *Outdoor light between floors* |
| Quick update for lamp switches (shown only while the row above is off) | `[patches.RoomLightQueue] quickPass` | bool | on | | An approximate light first, refined room by room |

### Lamp edits all at once

An approximate light first can never match the final one: class 0 samples 1 point per tile and class 2 four
(`0xFF36AC`), so rooms shown with a quick light correct themselves afterwards, by up to 17 levels, over about 2 s. This
part shows one change per story group instead, once the final light is ready. Before 2.12.3 it held only switches, and held
the lamp's own story too; moves and value edits then showed the stories one at a time over 1 to 20 s. With
`switchAllAtOnce` on (`AtriumHold`, `features/atrium_hold.{h,cpp}`):

- Every player edit starts or extends a hold (`LampMarkFilter::EditLastTick` / `EditSerial`): a switch, a value change,
  a move or drag step, a lamp moved into another story, and a lamp added or removed (`LevelLightShare::AfterChangedWalk`,
  `NoteEdit`; not while the loaded lots settle after a load, never at dusk or dawn). Entering a lot is no edit: its
  rebuilt stories give each lamp a new tree level with the same story number, which is no move (`LampMarkFilter`,
  status *rebuilt lamps not taken as moves*), and a room whose lamps are seen for the first time is still sent at once
  but starts no hold (status *first sights not taken as edits*). The hold is on in the very frame of
  the edit, before the next Present. The quick pass is off (`QuickPassRoom`); the drain gives the edit's rooms 16 ms a
  frame (6 ms while a lamp is dragged).
- **The lamp's own story is never held** (`LevelLightShare::OnEditStory`: the story of an edited lamp's own room, tier 0,
  for 5 s after its latest mark): its maps show as soon as its rooms are solved and follow a dragged lamp live.
- Every map an urgent room of **another** story writes (the rooms taking the lamp's light, tier 1, and the rooms the
  edit's safety net sends, tier 2) waits at the game's UnlockRect, as an atrium's maps do. A map is taken only when the
  game locks it in step 1 of the room's solve (`0x0069FA40`, its call `0x006A3D26` hooked by `LevelLightShare`,
  `InMapLockStep`), never another texture the render thread locks while a room is mid-solve; at most 192 maps and 96 MB
  of copies. For a switch, the furniture of those stories keeps its rig lights (`lot_light_bridge.cpp`, `HoldRig`; the
  own story's furniture waits only for its own room's solve), the ground keeps its smoothed chunk maps (`LightmapSmooth`)
  and the per-pixel lamps (roofs, water, outdoor objects, trees) keep their list (`LotLightBridge`).
- It ends, releasing every held map in one frame, when every room the edits marked on another story (hidden stories
  above the camera included) has ended a solve begun after its latest mark (`LevelLightShare::EditRoomsPending`,
  `RoomLightQueue::SolvedSince`; solve starts are stamped with `EditSerial`), no lot's safety net is due within 600 ms,
  and for a switch the ground's chunks are re-rendered; at least 150 ms after the latest edit, at most 2.5 s after it or
  4 s after the first (`RoomAmbientPolicy::EditHoldOutcome`). A drag is never released while it goes on: its other
  stories keep their maps from before it, and its hold ends after it is let go (one hold per settled drag; 2.5 s after
  the release at most; 30 s in all). If the 192 maps or 96 MB are reached, everything held is released at once ("cap").
- **A room that has never ended a solve is never held** (`LevelLightShare::RoomNeverSolved`: "shown" class `+0x100` is
  still 4, which only the end of a solve changes, `0x0069EA70`). Its maps were never written (RGBA 0, black), so there is
  nothing on screen to keep, and holding them showed a black story for up to 8 s after entering a lot (the lamps
  switching on at entry count as an edit). Such a room's edit wait also ends at its first solve, class 0 included, instead
  of waiting for its next class (`RoomAmbientPolicy::EditRoomStillWaiting`), so its furniture shows with it. The wait
  ends when that first solve ends, even one begun before a later mark, and a re-mark keeps the room's "blank" flag. Rooms that
  already showed light keep the rules above.
- The lamp object itself (its lit model) is the game's and changes at once.
- Log, one line per hold: `[AtriumHold] Lamp edit: own story shown N ms, others released together M ms (K maps, B MB;
  complete|timeout|cap)`, plus "N never-lit maps not held" when the rule above skipped maps. Recordings note `[switch] lamp edit shown all at once, N ms ...`. The status line counts holds,
  timeouts, cap releases and the most maps one hold kept.
- It needs both solve hooks (the end `0x006A3E65`, Steam 1.67.2 only, and the lock step), which
  `LevelLightShare::InstallIndoor` installs with Night Lights' *Outdoor light between floors*
  (`luzExternaEntreAndares`; `LevelLightShare::SolveHooksReady`): with Night Lights or that option off, or without the
  hooks, every story changes as it is solved, as with the option off (`AtriumHold::AllAtOnce`). Turning Faster Room Lighting off ends any
  hold and stops new ones (`AtriumHold::Clear`); a world change clears the urgent rooms, so the hold releases at once.

### Classic: show all floors together

Developer > Tester switch *Classic: show all floors together* (`classic_together`, on), Lamp lighting Classic
only (Instant (GPU) keeps the rules above); it works inside *Lamp edits all at once*. After a lamp edit (a drag's
release, a switch, a colour) every story changes in the same frame:

- the lamp's own story is held like the others: its maps keep what was on screen (`OnEditStory` no longer exempts it);
- every edit holds the furniture rigs (the own story's too), the ground and the per-pixel lamp list as a switch did;
- the hold ends when every room of the edit, the own story's included, has ended a solve begun after its mark
  (`RoomAmbientPolicy::EditHoldOutcomeTogether`), at the latest 6 s after the first edit (a drag: after its release);
  on a timeout what is ready is shown and the log says so once;
- the kept maps stay in the same budget (192 maps, 96 MB; past it everything is shown at once, "cap"); only the rooms the
  edit marked are kept, on the lots the edit touched. The game's list rebuilds are never blocked;
- one log line per edit: `[AtriumHold] Classic lamp edit, all floors together: N maps held (MB), everything ready after T
  ms` or `timed out after T ms (K of R rooms not ready: what was ready is shown)`.

Since 2.13.1 (Tester switch *Fast own-room relight after edits*, on): once every room of the lamps' own (urgency tier 0)
is solved, the hold waits at most 300 ms more (`kTogetherOwnGraceMs`) for the rooms around them, which the spread cap
solves over many frames; then what is ready is shown and the rest changes as each room is solved (log: "the lamp's own
rooms ready ... follow as each is solved"). With Lamp lighting Instant, a drag of a lamp the game solves takes these
rules too ([lamp-drags.md](../night-lighting/lamp-drags.md#fast-own-room-relight)).

Since 2.13.1 (Tester switch *Show the lamp's room as soon as it is solved*, on) that grace is 0, and at any hold's end a
map of a room not solved since its mark keeps what was on screen until that room's solve ends (at most 8 s), with its
furniture; see [lamp-drags.md](../night-lighting/lamp-drags.md#the-lamps-room-together-with-its-furniture-at-the-release).

Holding the lamp's own story was rejected for the default rules (it waited 2-4 s, see *Rejected approaches*); in Classic
one change for every floor, shown once it is final, is the intended result.

### An edit's rooms, sooner

- A lamp edit's room is drained on any lot, not only the priority lot (the finished-lot check still applies), and while
  it is the current room the lot being played keeps the game's budget, at most 6 ms, while the camera moves
  ([lot-lighting-motion.md](lot-lighting-motion.md)). A room first in the queue by a quiet mark is not an edit's room
  (`LevelLightShare::EditUrgent`).
- An urgent room stays urgent while it still waits for or is in its solve (states 1 to 3), at most 8 s after its latest
  mark (`RoomAmbientPolicy::UrgencyKept`); the "settled" log line ends with `ended: complete` or `ended: urgency expired`.
- A move's safety net comes 200 ms after it (was 300 ms), the drag's quiet time.
- An edit's room on another lot than the one being played (a lamp the game disables or enables there, a Sim's switch, a
  neighbour's dusk) keeps an urgency of at most 10 (`kOffLotUrgency`): class 0 has 100 times the game's priority of
  class 2, so at 1000 a neighbour's class-0 edit room still went before the played lot's class-2 rooms on the camera's
  story (x4000) and below it (x2000), which showed their quick pass for up to 49.6 s after a lot entry. Its urgency on
  any lot had every room of the played lot wait behind it. The
  played lot's own edits keep their whole urgency. The status line counts these as "edit priorities of other lots kept
  below the played lot's".
- A lamp edit is pending (`LevelLightShare::LampEditPending`: the drain's edit pacing, the edit hold, the drag settle)
  only while a room of the high-quality lot waits; the game switching lamps of another lot no longer keeps them going.
- Room 0 takes the first tier only on the camera's story (or when the edited lamp is its own); room 0 of another story
  takes the second, ordered by story with the other rooms.
- Lamps registering before the world is live (the load screen) are not a lamp edit.
- Furniture of an edit (*Lamp edits all at once*): for 400 ms from the edit's start, while it is pending, a part waits as
  if its room were marked (the game updates the rig at once, the room is marked about 140 ms later), and parts lit only by
  their vertex lights (no rig chain in their pixel shader) are held too, so an object and its floor change together.

### Ground first after an active-lot switch

When the active lot changes, room 0 of the new lot's ground story (story 0) is solved before any other room, for at
most 1 s (`RoomLightQueue::GroundFirst`, `RoomAmbientPolicy::GroundFirstHolds`). That room's map is the one the lot's
grass reads, and *Real-time outdoor lamps* builds the lamp post's bright circle from it, so the circle cannot appear
before it is solved.

- **Why:** the switch's occluder send puts the ground room back to gathering (state 1, game priority 0), and a room the
  scheduler picks keeps it until its solve ends. In a recording, one frame after the switch the scheduler picked the
  camera story's room 0, which needed a full solve of 3328 ms; the ground then solved in 1 ms from its kept parts, and
  the circle showed 3.5 s after the switch, 3.3 s of it spent waiting.
- **How:** while the ground room is in state 1 or 2, every other room of every lot gets priority 0, so the scheduler
  picks nothing else; only a room of the played lot that has no light yet still goes first. The hold lasts while the ground waits for a gather or a pick (states 1-2, including its next class
  after a quick class-0 solve, `0x0069EA70`), at most 1 s from the switch; it ends earlier when the ground is picked,
  solved or unreadable. A pick made before the deadline keeps the scheduler on the ground past 1 s until that solve ends.
  The ground room itself keeps the game's priority. With *Faster room lighting* off there is no hold.
- **Effect on light:** none on the final result: the same solves run in a different order. A lamp edit made in that
  second waits too; the camera story's room 0 shows its class-0 light meanwhile, as before.

### Other lots' room 0 waits while the camera moves

While the camera moves, room 0 (the outdoor room) of a lot that is neither the lot being played nor *Real-time outdoor
lamps*' active lot is not picked, for at most 2 s per camera motion (`MoveHold`, Tester switch `perf_motion_room0_hold`).

- **Why:** a room 0 solve runs whole in one step whatever the lot's budget: 38-67 ms at class 2 in a fast-camera
  recording, the largest moving hitches, as the lots the camera passed over queued them one after the other.
- **How:** priority 0 in the priority hook, so the scheduler leaves the room in its state with its marks and picks it
  once the camera stops or the wait has run out. A lamp edit's rooms (urgency above 1) are never held.
- **Effect on light:** none on the final result: those lots' outdoor light is solved up to 2 s later, after the motion.

### A lot the camera leaves and comes back to

Its rooms keep the light they show until a new one is solved. The queue sees that the new one is right: a room whose lights are not in
yet waits, one whose lights changed is solved at the quick class first, and on a lot just left the quick solves go first, so its full
maps can be released soon. The rules are in
[gpu-room-lamps.md](../night-lighting/gpu-room-lamps.md), "A lot the camera leaves and comes back to". The status line counts both
("quick solves made again for other lights", "solves held while the lights were out").

### Quick update for lamp switches

Used only while *Lamp edits all at once* is off (`quickPass`, once per room and switch). After a player's switch
(`LampMarkFilter::SwitchActive`: a lamp switched on or off where it is, not a light switching itself, not at dusk or
dawn; switches less than 1.5 s apart are one event, `SwitchEventId`), the priority hook puts a lamp edit's room that is
still waiting (state 2) at a class above 0 back to class 0 before the game reads its priority. Class 0 is the game's own
fast first solve and has 100 times the priority of class 2, so every room of the switch takes its new light within a
few frames, the camera's story first; *No middle step* then takes each room straight to its class. Drags and value
edits never take it.

- A quick-pass room takes the wall mode, pass switches and light threshold of the class it will be refined to, so the
  quick light looks like its refinement ([room-light-maps.md](../../engine/room-light-maps.md), per-class switches).
- A room counts as shown at the first solve end after the quick pass set it to 0 (`RoomLightQueue::NoteSolveEnd`, from
  `FinalizeHook`, the solve's step 8, `0x006A0E00` called at `0x006A3E65`; without that hook, when `+0x100` reads 0). A
  room is set to 0 at most 3 times per burst; after 3 s the burst counts as refining.
- Once every room of the burst shows its quick light, the extra solving for the burst drops from 12 ms to 4 ms a frame
  and the lot lighting budget is held at 6 ms ([lot-lighting-motion.md](lot-lighting-motion.md)), so the frame rate
  holds while the rooms are refined.
- Status line: "quick pass for lamp switches" and its room count; each lamp edit's log line ends with the rooms that
  took the quick pass.

### The lamp switch's safety net

About 120 ms after a switch (`LevelLightShare::RelightLampSwitch`, with either option), the rooms the lamp can reach are
sent again: those holding it, its own room (`LampHome`: room id `light+8` on the story whose lowest floor is the highest
at or under the lamp's height), the rooms near the stair openings of its story and the stories next to it, and every
story's outdoor rooms for an outdoor lamp (a lamp of a basement's room 0 is not one: the game shares no basement lamp
with the stories above, so a pool light's switch sent every story's room 0 and the roofed rooms with doors outside, 3 to
4 s of 30 ms solve frames). A lamp moved into another room, or more than 8 lamps at once, still send the whole lot; a
switch in place is no move (it was taken for one, and every room it reaches lost its fresh solve). A room that is queued and has not started its solve is skipped (its gather reads the
lamps as they are when it starts), and when only lamps switched off, a room with an empty light list is left alone.
The rooms it sends, and the fresh solves it keeps that are still running, are urgent (tier 2) and held with
the edit's other stories; only a lamp moved into another room or story resends every room (fresh solves of the other
whole-lot refreshes are kept), and such a refresh may run again 500 ms after the last (2 s for switches).

### An atrium's stories together

A double-height room is one room per story (level light share's stacked-ambient groups), each solved on its own. The
atrium's members of an edit are solved right after the lamp's room whatever their story, and the room maps a member's
solve writes wait at the game's `UnlockRect` while another member is still waiting for or in its solve (at most 1.5 s;
not while a lamp is dragged), then show in the same frame. At the game's `LockRect` of a waiting map the exact content
is put back first, so the game never builds on what is shown. Each member's ambient is taken at the merge with the
game's own step, so an atrium is solved in one round ([level-light-share.md](../night-lighting/level-light-share.md)).

### Automatic lamps first and the step budget

These two behaviours have no setting. The step budget is part of *Faster room lighting*; automatic lamps first comes
from Night Lights' lamp mark filter ([level-light-share.md](../night-lighting/level-light-share.md#floor-switches-lamp-mark-filter))
and feeds this queue.

- **Automatic lamps first.** A lamp the game switches on by itself (at dusk or dawn, or a light toggled often) puts its
  own room first in the room queue (`LampMarkFilter` calls `LevelLightShare::NoteQuietMark`). The room gets no extra
  budget and no hold: it is not treated as an edit, so dusk does not solve every lit room of a lot in one pause.
- **Step budget.** The stopwatch of the extra solves is checked only between the game's solve steps, and one step can
  take several milliseconds. A step now starts only while the running average of a step's cost still fits in the
  budget; the first step of a frame always runs, so the queue still advances. Lamp edits, held edits and urgent rooms
  keep the earlier pacing. The budget in the first seconds after a load is 6 ms (was 12 ms). Each room's light is still
  the game's complete solve; only the frame in which a room finishes can move.
- **Slow steps.** A drain step of 20 ms or more is logged, at most 3 lines a second: `Drain step of N ms (budget B ms)`
  with the room's lot, story, id and class and the process's page faults across the step (numbered development builds; `unknown` elsewhere). A timeline showed single
  steps of 97 to 100 ms under the 1 ms budget while the camera moved, in frames with thousands of page faults. Measuring
  only: nothing is solved differently.
- **Lot entry.** The settle window (`LevelLightShare::SettlingAfterLoad`: 15 s after the world goes live) also opens for
  10 s when another lot becomes the high-quality lot, the camera entering it or coming back
  (`[LevelLightShare] Lot <tracker> entered`): the extra solves take the settle budget instead of 4 ms (1 ms while the
  camera moves), and the played lot keeps the game's budget while the camera moves. Past those 10 s the window stays
  open, up to 30 s after the entry, while a room of the played lot on or below the camera's story still waits for its
  solve (`RoomLightQueue::PlayedRoomWaitingAt`, seen by the priority hook within the last second): a camera pan to the
  next lot and back otherwise left 6 rooms waiting at the steady pace, about 110 ms of solving a second instead of 460.
  Lamps the lot adds or removes then are not lamp edits, as after a load, and a lamp added or removed counts as an edit
  only once the lot has been the played lot for 2 s, a grace that starts again at every entry (a camera back on the
  played lot re-adds the lamps its level of detail dropped) ([level-light-share.md](../night-lighting/level-light-share.md#part-2-refresh-cascade)).

## Compatibility and interactions

- **Night Lighting:** its requeues (`QueueRoom`) and the full-detail-all-floors policy of level light share
  ([level-light-share.md](../night-lighting/level-light-share.md)) feed this scheduler. See *Apex's own requeues* below.
- **Spread lot lighting while moving:** independent; both use the shared camera motion signal.
- **Official Sims3SettingsSetter:** its lighting quality patch hooks 0x006A0E00 / 0x006A4480 / 0x0069FD60 / 0x006A8D20 /
  0x006A8C88 / 0x006A8DE0; none of these sites is used here.
- Not part of any profile part ([README](README.md#compatibility-and-interactions)). No Developer card calls its
  `RenderDeveloperUI`, so its status line (below) is not shown in the current menu.

## Limitations

- Native priority differences still apply within the boosted floors; other lots and rooms with zero native priority are
  unchanged.
- The extra solves run only on the render thread and only for the priority lot.
- The rooms of a lot just loaded can finish a little later than before, because the extra solves after a load take
  6 ms a frame instead of 12 ms.

## Technical reference

### The game side (Steam 1.67.2)

- **One room at a time for the whole world.** The scheduler 0x006C5C20 (fastcall(tree = lightMgr+0xD4), plain `ret`),
  reached by the tail `jmp` at 0x006C5E39 of the per-frame light tree update 0x006C5E20 (after the rooms' gathers),
  returns at once while `[tree+0x74]` (the current room) is set. Otherwise it asks 0x006A8190 for (room, priority) of
  every room of every level of every lot, sorts them, and makes the best one current (above 0.001; 0x0069E860: state 3,
  the manager's polling set). The current room is cleared only by FinalizePrime (0x006A0E00 -> 0x006C4870) or an
  invalidate. The lot pass (0x00ADB8F0 -> 0x006A8BA0 -> 0x006A88B0 -> 0x006A3F80) solves it within its lot's budget
  (5 / 10 / 15 / 30 ms), and the next room is picked only on the next frame.
- **The priority** (0x0069E770, fastcall(room), float in ST0; its only call is 0x006A81DF): 0 unless state 2. Class 0:
  10000 x {1 camera story or outdoor below, 0.8 indoor below, 0.5 above} x (0.5 on a lot not in high quality); class 1:
  1000; class 2: 100; 0 when the class is above LodChoice. So every pending first solve of every loaded lot goes before
  any upgrade of the viewed story.
- **The LOD ladder** (0x0069EA70, at the end of every solve): class 0 -> 1 -> 2, one full solve per step (wall rows 4 / 7
  / 13). An invalidate (0x0069EED0, 0x0069F160) restarts at class 0 unless the room was solved before (`+0x100 != 4`)
  and its shown class is at least LodChoice (the `jl` at 0x0069EF58 / 0x0069F1C5).
- An invalidate of the room being solved throws its work away (0x006C4870, then 0x0069E950(0): no commit).
- The game's own solve time per class is kept at 0x011D1200 / 04 / 08 (ms, added by 0x006C2380).

### The patch

Every write goes through `MemPatch::WriteCodeSuspended`, and Stop puts the bytes back.

1. **Viewed lot first:** the CALL at 0x006A81DF -> `PriorityHook`. The factor comes from
   `RoomAmbientPolicy::FloorPriorityFactor`: 4000 on the camera's story, 2000 below it, 1 above it; 4000 on every floor
   while `LevelLightShare::AllFloorsDetailed()`; 1 for other lots. Zero priorities are unchanged. The priority lot is the
   one the game gives 15 ms (0x006FDE10 SceneObjectManager, 0x006FDC80 against its +0x10D0 / +0x10E0), with the story
   manager's lot id `mgr+0x90` / `+0x94`; the camera story is `mgr+0x284`, the room's level `mgr+0x88`. A room above 0 that
   no solve has ended in, at class 0, takes `RoomAmbientPolicy::FirstLightPriority`: above a lamp edit's rooms on the played
   lot, above the class-2 solves of its other stories on another lot.
2. **No middle step:** 0x0069EAA2 `BF 01 00 00 00 8D 5F 01` -> `8B F8 BB 02 00 00 00 90` (mov edi,eax; mov ebx,2).
3. **Requeues keep the class:** the two `jl` (`7C 0B`, `7C 02`) -> `90 90`.
4. **Several rooms per frame:** the `jmp` at 0x006C5E39 -> `PickHook`. It runs the scheduler, then, only on the render
   thread (id taken at Present) and only when the pick made a new room current that belongs to the priority lot (story
   built, `mgr+0x280`), solves the room at once (0x006A3F80 with a game stopwatch of its own: 0x004F35B0 kind 4 = ms,
   0x00408700, 0x004F33C0) and picks the next, until 4 ms (1 ms while `LotLightingMotion::SampleCameraMoving()`; with
   no edit hold, lamp edit or settle window, `LotLightingMotion::SteadyDrainMs(4)`, 1 to 4 ms by the steady pacing) or a
   room that did not finish (the lot pass goes on with it next frame). The drain runs only when the room current at the
   previous pick is done and the new one is of that same lot (so that lot's pass ran: not paused by +0x18 / +0x4E).
5. **Stranded rooms:** a room in state 2 (`room+0xF0`) with a pending class above its LodChoice (`room+0xF4 > 0`) gets
   priority 1 instead of 0.
6. **Empty light maps:** 0x006C7610 (thiscall(levelLights; idLo, idHi), `ret 8`) takes an object out of a level's five
   light maps (`+0x4C`, `+0x90`, `+0xD4`, `+0x118`, `+0x15C`) with five finds; 0x006C7690 runs it for the twelve levels
   -4..7 of a lot on every object removal, and its callers ignore the result. `EntryChain` site `LightObjectRemove`, layer
   `RoomLightQueue`: when the five element counts (`+0x5C`, `+0xA0`, `+0xE4`, `+0x128`, `+0x16C`) are 0 the hook
   returns at once.

### Apex's own requeues

In [`features/level_light_share.cpp`](../../../features/level_light_share.cpp):

- `QueueRoom` never invalidates the room being solved (state 3); it is sent again when that solve is over
  (`FlushDeferred`, from the room update).
- It holds back only the requeues after a setting or ambient change (`defer`), never a requeue caused by a lamp list
  change (its list may point to a lamp being deleted), and only while the room update can send it later. A whole-world
  relight asked while the story share is off runs at once.
- Whole-world relights asked in a burst run once, 250 ms after the last ask; the settle requeue is armed once per lot
  state.
- A lot's loading triggers of its rooms near openings are sent once per burst (600 ms quiet, at most 1.5 s), skipping
  rooms gathered after the latest trigger; the settle skips rooms gathered after the round ended
  ([level-light-share.md](../night-lighting/level-light-share.md), Lot state). New Game waits for each household lot's
  rooms before its capture, so these resends added to its time on every lot (not measured).
- The per-point hooks return at once for a light the game is about to drop (colour sum under room+0x63C, the game's own
  sums in the same order).
- Night Lighting does not relight every lot 3 s after a world loads at night (the game has just solved them).
- The outdoor rooms of other lots gathered again for the active lot's lamp posts, and the room 0s of a lot whose
  Instant maps are dropped, are urgent only after a lamp edit; a lot leaving Instant's lots next to the active one is
  always first in the queue, as a quiet mark (no lamp edit) when nothing was edited: sent as an edit with none, a lot
  streaming in or an active-lot switch opened an 8 s edit window of room solves
  ([level-light-share.md](../night-lighting/level-light-share.md#lamp-posts-of-other-lots),
  [rt-outdoor-lamps.md](../night-lighting/rt-outdoor-lamps.md)).
- New Game's lot pictures: a lot the game lights only for its picture skips light sharing and Apex's sends, and its
  per-room state is cleared when the picture is taken ([level-light-share.md](../night-lighting/level-light-share.md), Fast lot
  pictures; `fastLotPictures`).

### Measuring who sends rooms to the solve

Development builds with the switch `room_solve_causes` ([workflow.md](../../workflow.md#development-switches-dev_build))
count, without changing what is solved:

- every invalidate (`0x0069EED0`, or `0x0069F160` when the flag changes) by the return address of its caller, printed as
  `ApexRadiance.asi+RVA` inside Apex and as the game address otherwise; an invalidate made by Apex's `QueueRoom` is
  counted by `QueueRoom`'s own caller ("QueueRoom from ..."); each caller also gets the time since the same room's
  previous invalidate by any caller (under 0.3 s, 0.3-1 s, 1-3 s, 3-10 s, 10 s or more or first) and how many of its
  invalidates were a story's room 0 (the outdoor room the game's room-0 cascade at `0x006C7250` restarts on every story),
  and the room's state right before it: waiting (state 1 or 2, or 3 with sub-step `+0xEC` 0: no work lost), mid-solve
  (3 started: the solve so far is thrown away) or solved (4 or 5: a finished solve is undone);
- every finished solve (the finalize hook, before `0x006A0E00`) by the class it wrote and by room (lot, story, id). A room
  solved several times without an invalidate is the class refinement of `0x0069EA70`;
- all split by the camera: settled (still for 10 s or more), stopped (still for less, the rooms of a move still settling)
  or moving (it moved in the last 300 ms; `LotLightingMotion::SampleCameraMoving`, once a frame).

For the proof that a re-solve could be skipped, each room solve is hashed: every texel the solve computed (its position
and the light Apex and the game left on it, before packing) with what the packing reads (normalisation `room+0x160`,
ambient `room+0x110`). When an invalidate undoes a finished solve, the room's next solve of the same class is compared
with it and booked to that invalidate's caller: the same hash, a different one, another class, or not hashed (another
room's solve ran in between on the thread). Seams that later passes take from other stories (wall blur's ghost rows) are
not in the hash. Measuring only: nothing is skipped.

A `[RoomSolveCauses]` line every minute gives the window's frames, finished solves by class, invalidates, the eight
callers and four rooms with the most counts. Source: `features/room_solve_causes.{h,cpp}`.

### Restart settle (development builds)

The switch `lamp_edit_lot_only` (shipped) limits the resend of the rooms near openings after a lamp edit to the
edited lamp's lot: in game, each edit made every loaded lot send them again (147 edits sent 1053 rooms in one minute).
An edit whose lot is not known still sends every lot's. Checked in game: a lamp switched near a stair opening still
updates the story below.

The switch `restart_settle` (`features/restart_settle.h`; off in every build unless `[dev_build]` sets it to true: in game it
did not reduce the repeated solves, see [history](../../history/performance-room-light-queue.md)) acts on the rooms
the measurement above showed restarted again and again within 10 s of a camera move. An invalidate within 2 s of the
room's previous one makes a burst; while the burst's last invalidate is under 300 ms old, `PriorityHook` gives the room
priority 0, so it is picked once its restarts stop. The invalidate itself still runs at once (a solve in progress stops,
as before). A single invalidate is never held, a lamp edit's rooms (`LampUrgency` > 1) are never held, and a room whose
restarts never stop is let through after 1 s of hold. The last solve comes after the last restart, so the maps a room ends
with are unchanged; during the settle a room can show its previous light up to about 300 ms longer. A `[RestartSettle]`
line every minute (with the `[RoomSolveCauses]` line) gives the picks held and let through.

### Status line

"viewed lot first on (N of M priorities raised), no middle step, requeues keep the class, several rooms per frame
(frames, extra solves, finished, ms)" and the game's own solve time per class.

### Source

`features/room_light_queue.{h,cpp}`: `Start`, `Stop`, `Running`, `PriorityHook`, `Factor`, `Stranded`, `PickHook`,
`DrainableRoom`, `EmptyRemovalHook`, `SetQuickPass`, `NoteSolveEnd`, `StatusText`, `RenderDeveloperUI`. Group
`RoomLightQueue`. `features/atrium_hold.{h,cpp}`: `SetAllAtOnce`, `AllAtOnce`, `SwitchHolding`, `EditHolding`,
`OnPresent`, `Clear`, `Status`.

## Rejected approaches

- Skipping the opening sends whose inputs a room's finished solve already saw (`opening_skip`, development builds): proven
  in game (no predicted room re-solved differently once a room's own last result was an input), but it predicted 4 % of
  the sends and its input hash cost more frame time than the solves it saved ([history](../../history/performance-room-light-queue.md)).
- Smooth light changes indoors (the room maps fading over 250 ms during lamp edits): removed before release; the light
  changes at once. An old `lightFade` key is ignored.
- Holding every story's maps until an edit's first solves end: the lamp's story waited for a cascade of 2 to 4 s;
  replaced by fixing the causes (one round per atrium, the quick pass looking like its refinement) and keeping the hold
  for atriums only. The edit hold of *Lamp edits all at once* is not this approach: it never holds the lamp's own story, only the other
  stories, which before showed one at a time.
- Skipping the drain's first step while the camera moves (against the 100 ms steps): the lot pass runs the same step
  under its own budget, and rooms never solved would wait longer.
- Raising the floor priority for the ground room after an active-lot switch: right after the switch that room is in
  state 1, where the game's priority is 0 and `FloorPriorityFactor` multiplies it, so it stays 0. Replaced by holding
  the other rooms (*Ground first after an active-lot switch*).

Details in [history](../../history/performance-room-light-queue.md).

## See also

- [Performance overview](README.md)
- [Validation](../../validation/performance-room-light-queue.md)
- [History](../../history/performance-room-light-queue.md)
- [Room light maps](../../engine/room-light-maps.md)

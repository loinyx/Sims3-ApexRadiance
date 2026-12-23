# Spread New Objects Over Frames: validation

The feature is described in [features/performance/scene-node-budget.md](../features/performance/scene-node-budget.md).
It must:

- Process the pending nodes in exactly the game's order, leaving the rest at the tail of the game's list.
- Drain everything on a loading screen or when a node waited three times the longest wait.
- Stop at 4 ms a frame when the camera is still.
- Never let a recorded node be freed or re-added while linked; never write a dead list or a destroyed node.
- Leave every lifetime counter that marks an unexpected case at 0.
- Never leave the Swarm effect renderer or a fur model queued past the frame (their draw reads state their update
  refreshes).

## Automated tests

[`tools/scene_budget_test`](../../tools/scene_budget_test/README.md) extracts the production drain and required-node
classification. Run `tools/scene_budget_test/run.ps1`. Synthetic x86 layouts cover all mandatory-node combinations,
relative update/deferred order, callback removal and requeue, failed allocation and developer validation failure.
This does not measure gameplay frame time or validate other drawable classes.

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| | `a92b656` | `tools/scene_budget_test` | Developer: 1,507,611 checks; public: 1,507,576 checks; no failures | Extracted production, synthetic x86 nodes |
| 2026-12-23 | based on `638f9a2` | `tools/scene_budget_test` | Developer: 1,507,623 checks; public: 1,507,588 checks; no failures | Extracted production, synthetic x86 nodes |
| 2026-12-23 | based on `638f9a2` | Public build in game, Steam 1.67.2, 23 minutes of a moving camera over streaming lots | Longest drain 3 ms, before 52 ms; no crash; the picture was not compared | RTX Remix bridge |

## In-game test plan

Developer mode, Developer > Performance > *Objects spread across frames*:

1. **Expected log:** three `[EntryChain] scene node destructor (0x006fd930)` / `scene AddNode (0x006e6480)` / `scene
   holder teardown (0x006e4de0): layer 4 installed` lines, then `[CallChain] Scene::BeginFrame pending-node drain (CALL
   0x006ebc49 -> 0x006e4130): layer 1 installed` and `[SceneBudget] On: ... node lifetime hooks on the destructor
   0x006fd930, AddNode 0x006e6480, holder teardown 0x006e4de0; ... at most 512 nodes / 2.0 ms per frame, still: 4.0 ms, longest wait
   500 ms; development checks on (destroyed-node vtable 0x00fa1b78)`. With the Frame Profiler on (either order), its
   Hooks table says "outer layer of the call chain ...; the scene node budget is inside".
2. Load a world. **Expected:** "drains ... game's (loading screen, or a scene drawn now and then)" grows; once the world is
   shown, with the camera still or moving, "with a budget" grows instead.
3. Pan quickly over a neighbourhood while lots stream in, travel, load a save and pan at once. **Expected:** "with a
   budget" grows, "frames left nodes" > 0 when a lot streams in, "largest backlog" in the hundreds or thousands,
   "game's (a node waited too long)" rare. Objects may appear a frame late (subtle). Objects still missing a second after
   the camera stopped, flickering, or any crash, are failures: turn the feature off and send the log.
4. Frame Profiler, same camera test off and on. **Expected:** "Scene pending nodes" per-hitch ms drops in the 25 to 50 ms
   moving hitches; hitch lines show ", deferred N".
5. Build / Buy: place, move and delete objects while panning; Edit Town; CAS and back. **Expected:** everything placed,
   nothing left invisible. Try the Developer sliders (for example 64 nodes, 0.5 ms) to make deferral obvious, then go
   back to the defaults.
6. Node lifetime: with the sliders low (64 nodes, 0.5 ms, longest wait 2000 ms) pan while lots stream in and, while
   moving, delete objects, let Sims leave, travel, go to CAS, load another save. **Expected:** "nodes recorded" goes up
   and down; "unlinked at destruction", "before AddNode" and "repaired" stay 0 (any other value: send the log, it has a
   `[SceneBudget]` warning naming the node); "dropped at teardown" > 0 after a world change is normal; "left nodes not
   owned by their holder" stays 0. The status never reads "Stopped: a safety check failed" (else the log has
   `[SceneBudget] Safety check failed: ...`). Turning it off logs an Off line with the same counters.

7. Draw state (issue #37): pan over a town with lots streaming and pets or effects in view for 10 minutes. **Expected:**
   "past the budget for their draw state" grows while "frames left nodes" grows; no access violation at 0x0071D56E or
   0x006C93D0.

## Confirmed in game

- Nothing recorded beyond the default-on release in 2.5.5.

## Open checks

- The per-frame limits (512 nodes / 2 ms / 500 ms) were chosen without data; pick them from the profiler's "Scene
  pending nodes, nodes N, deferred D" in the moving hitches.
- Which node classes are expensive in vfunc +0x48.
- Swarm effect lists and fur LOD require updates before drawing; those classes are no longer deferred. Other drawable classes have not been exhaustively classified.
- The destructor hook may run on any thread; the "destroyed on another thread" counter should not grow together with a
  crash.
- Growing budget (2.7.0): the Developer card's "grown" count during long pans over streaming lots, and no forced full
  drain hitch in the Frame Profiler while the camera keeps moving.

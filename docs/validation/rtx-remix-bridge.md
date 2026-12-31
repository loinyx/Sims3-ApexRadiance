# RTX Remix bridge: validation

The bridge must run the game for an hour without a crash or a stall, keep `Options.ini`, show the same picture as
DXVK in-process, and leave the game more address space than DXVK in-process. Apex Radiance must see it and run every
feature under it. The feature is described in [features/rtx-remix-bridge.md](../features/rtx-remix-bridge.md).

Run ids (alNNN) and issue #40 are those of the sims3-modernization harness, where the port was made and measured
before its hand-over to Apex Radiance (rodneypantonial/sims3-modernization#316).

## Automated tests

| Harness | Covers | Run | Needs |
|---|---|---|---|
| sims3-modernization game harness (`game-exe.ts`) | An old save ("1111 kit5", seed 12351) for 30 or 60 minutes, Apex off, unfocused, with memory samples (`diag: mem`, memcensus) | `TS3_BIN=<a copy of Game\Bin>`: `Game\BinBridge` (bridge) or `Game\BinBase` (in-process DXVK 3.1.1 x86) | The game, a GPU |
| `render-still` | Fixed scene: 90 s still at the save's camera, then 90 s at a town overview, ABBA | the same harness | The game, a GPU |
| `dxvkx` (scratch test app: an x86 window process and an x64 Desktop Duplication probe) | Present-to-desktop and key-to-desktop latency, 20 s runs, ABBA x2, V-Sync at 240 Hz | | A GPU |
| `tools/memory/nt-heap.py` (read-only heap walk) | The client's process heap by bucket | every 10 min in al325 | |
| `test_rewind_server` (patch 0015) | Rewind mode, server side, on a D3D9 device without a client: handle tables, deferred destroys, kept contents, render target and depth contents, device state, query answers, the memory limit, every refusal, a rewind that fails part-way, no reference left on the device | `native\remix-bridge\test-rewind.cmd` | A GPU |
| `test_rewind_device` (patch 0015) | Rewind mode through the built bridge pair from a 32-bit test app: the park at `Present`, snapshot, plan and drop, another thread kept from sending while parked; and with the mode off, that nothing is published | the same | A GPU |
| `test_idle_copy_device` (patch 0013, bridge app test) | The idle copy fetch through the built bridge pair: a MANAGED 256x256 level and a 128 KB static vertex buffer freed by the idle passes come back with the right bytes. The server holds the first surface readback 15 s (`debugDelayFirstReadbackMs`): with timeouts on the lock fails with `E_FAIL` and a null `pBits`, and the next lock drops the late answer and fetches the right bytes; with timeouts off it waits and succeeds | meson test `idle_copy_device`, or `test_remix_api_bridge_app.py --testExe test_idle_copy_device_x86.exe` with the x86 test build (`-Denable_tests=true`) and `src/bridge/_output` | A GPU; the 0010 reference count fix on the base, or the test app crashes at its first `Present` |

## Latest results

All memory runs: same ASI (main b1fc929), Apex off. "big" = the game's largest free block, MB.

### Without the copy fixes (30 min)

| diag: mem | al282 in-process | al281 bridge | bridge minus in-process |
|---|---|---|---|
| load: free / big | 1764 / 1645 | 2094 / 1997 | +330 / +352 |
| +30 min: free / big | 1341 / 1180 | 1527 / 1334 | +186 / +154 |
| priv | 2034 | 2050 | +16 |
| img | 358-408 | 146-196 | -212 |

By pool at the end of a 30-minute run (al285): MANAGED 585.5 MB, SYSTEMMEM 13.6 MB, DEFAULT 0.2 MB, buffers 50 MB; per
600 frames the MANAGED surfaces took 531 read-only locks and 11,021 relocks.

### With the copy fixes (30 min)

| Run | Options | Surface copies, MB | Buffer copies, MB | big at end | priv at end |
|---|---|---|---|---|---|
| al292 | none | 500-550 | about 50 | 1375 | 2113 |
| al300 | managed 30 s | 50-150 | about 50 | 1798 (+423) | 1728 (-385) |
| al313 | managed 2 s (+ cache shift 2) | 7.4 | 46.7 | 1816 | |
| al315 | managed 2 s + buffers 2 s (+ cache shift 2) | | 1.8-5.3 | 1937 (+121 vs al313) | |
| al295 | in-process (`BinBase`) | | | 1203 | 2047 |

Fetches are cheap: al312 (managed 2 s) 37,604 fetches, 435 ms in all; al315 18,584 buffer fetches, 247 ms in all,
0 CRC mismatches.

### 60 minutes (steady state from 3 min after the world load)

| Run | Options | big min / last | Client priv last | save-end priv / big / eaRes | Fetches (surface; buffer) |
|---|---|---|---|---|---|
| al318 | managed 2 s | about 1793, flat | | | |
| al317 | managed 2 s + buffers 2 s + keep-alive 10 s | 1895 drifting to 1741 | | eaRes +36 vs al318 | |
| al321 | managed 2 s + buffers 2 s | 1872 / 1877 | 1550 | 1578 / 1845 / 842 | 114,078 in 0.90 s; 40,149 in 0.54 s |
| al324 | as al321 + `freeIdleManagedCopiesMs = 500` | 1944 / 1944 | 1521 | 1521 / 1944 / 822 | 144,510 in 1.50 s; 39,929 in 0.52 s |
| al325 | as al321 (all patches) | 1832 / 1832 | 1595 | 1593 / 1832 / 838 | 120,797 in 0.86 s; 44,925 in 0.57 s |
| al326 | in-process DXVK, same profile | 1074 at save-end (census 1122) | no bridge client; game priv 2135 | 2135 / 1074 / 842 | none |
| al327 | as al325, diagnostics off (`perfLogIntervalFrames = 0`) | census 1897 at the end | not logged | 1611 / 1817 / 833 | not logged |

- What the bridge takes out of the game (census at about +55 min, al325 vs al326): committed -649 MiB (1873 vs 2522),
  largest free block +774 MiB (1896 vs 1122). By owner: image -216 (DXVK and both Vulkan drivers not loaded),
  unlabeled -336, process heap -155, pagefile mappings +78 (the bridge's shared memory); `ea:main` the same (634).
- The client's process heap with diagnostics on (al325): committed 46.5 MiB after the load, 77.8-80.5 MiB to the end,
  live blocks flat at about 30 MiB. The growth was fragmentation of the 32-byte bucket (29% in use), 97% of it patch
  0004's `unordered_map` nodes. With diagnostics off (al327) it ends at 63.9 MiB: the rest is the client's 296-byte
  objects (16,039 of 31,759 blocks in use) and about 30k empty maps.
- In-process, 116 MiB of the process heap is DXVK's pipeline manager: 6,464 blocks of 12,808 bytes
  (`m_shaderLibraries` nodes) and 6,594 of 5,896 bytes, about 18 KB per game shader.
- The server process (x64) stays at about 3.0 GB (al321 3048 MB, al324 3043 MB), flat after the load.

### Texture churn (30 min)

| Run | Option | Re-uploads after destroy, vs al309 | big at end | Cost |
|---|---|---|---|---|
| al310 | `ts3TextureCacheShift = 2` | -30% (<1 s: -50%) | 1805 (al309 1829) | none seen |
| al311 | shift 2 + `CacheOverflowBudget` 128 MB | -65% | 1285 | 454 MB of copies outlive the free |
| al313 | shift 2 + managed 2 s | -30% (<1 s: -54%), upload MB -23% | 1816 | none seen |
| al314 | `ts3TextureKeepAliveSec = 10` + managed 2 s | -58% (<1 s: -86%) | 1887 | eaRes +28 vs al313, server +0.9 GB |

Over 60 minutes the keep-alive costs more: al317 vs al318 halves re-creations (4,113 vs 8,142 per interval), but
`eaRes` ends +36 MB and big drifts down 154 MB.

### Latency (`dxvkx`)

| | in-process | bridge |
|---|---|---|
| Present to desktop, median (GPU-bound, 230 fps) | 8.69-8.74 ms | 12.86-12.90 ms (first run 16.97) |
| Key press to desktop, median, GPU-bound | 11.46-11.72 ms (3 valid runs) | 16.18-16.37 ms |
| Key press to desktop, median, CPU-bound (15 ms of work, 66 fps) | 26.62-28.03 ms | 27.24-28.66 ms |
| Key press to desktop p95, CPU-bound | 33.4-34.4 ms | 33.4-34.9 ms |

Throughput is the same (231-236 vs 232-238 fps). The client may run `presentSemaphoreMaxFrames` (1) frames ahead, which
a GPU-bound program always fills.

### Frame time (`render-still`, al296-al299, ABBA, every window at the 60 fps cap)

| Window | bridge (al296, al299) | in-process (al297, al298) |
|---|---|---|
| save camera, busy ms per frame | 6.67, 6.22 | 6.08, 6.09 |
| town overview, busy ms per frame | 6.10, 6.09 | 6.07, 6.06 |

In live play (al324, per frame): `GetRenderTargetData` 1.17 calls, 1.88 ms (mostly the CAS compositor's readback);
`CreateTexture` 2.23 calls, 0.10 ms; the rest under 0.03 ms. Frame times of live runs do not compare between runs (the
scene differs: 800-1,040 vs 360-440 draws a frame in al284 vs al285).

### Options tried

| Option [default] | Result |
|---|---|
| `clientChannelMemSize` [96 MB] | 32 MB: al305 passed, no gain in big (1806). al301 failed on a frozen heartbeat with a clean bridge (the main thread in a script wait loop) |
| `CacheBudget` (GraphicsRules.sgr) [200 MB] | 476 MB (al304): creates -13%, re-uploads -15%, big -47 MB |
| `sendCreateFunctionServerResponses` [True] | False (al286): no async create failure in 38 min; frame effect not measured in a fixed scene |
| `useSharedHeap`, `commandBatchingEnabled` [False] | not tried (upstream: a server crash is then not recoverable) |
| `alwaysCopyEntireStaticBuffer`, `client.optimizedDynamicLock` [False] | left off; upstream calls the second unsafe |

### Apex Radiance under the bridge

| Date | Build | Check | Result |
|---|---|---|---|
| | Apex 2.18.3 with patch 0010 (al361, 14.2 min) | Apex's picture gates | every gate open until the save (`applied at the scene end yes`, `RT0 back buffer`), no warning or error; the window showed the picture |
| 2026-11-09 | 3.0.0 release tree, Steam 1.67.2 | Day/night switch, a neighbouring lot's 6:00 lamp switch | without the earlier pauses |
| 2026-11-09 | 3.0.0 with the new `dxvk.conf` | A switch to exclusive fullscreen | no freeze (before: Reset refused, "alive losable resources: 1") |
| 2026-11-13 | 3.2.1 (published) | Turbo Simulation Engine V3.4 (`Turbo.asi` and its split packages), no Sims3SettingsSetter, in-game runner on a town save | hang at start: the client logged `no response from server` right after Turbo's second device, then `Still waiting on the Present semaphore`; the save never loaded |
| 2026-11-13 | release/3.2.2 c2697794, standard flavour | The same with Sims3SettingsSetter, the whole route (orbits, a pan over 8 lots, 7 min) | pass, no error in the log; `Second device asked with Turbo.asi loaded` once; 107 shaders from the ASI, 0 to compile |
| 2026-11-13 | release/3.2.2 c2697794, standard flavour | Without Turbo, same route | pass, no error, one device as before |
| 2026-11-19 | 4.0.7 (published), a player's crash report | Turbo and the bridge; a 0x0 HAL device created first, then the game's 1920x1080 one | crash at the start of the world load: access violation at `AddRef` in `Hooked_CreateDevice` on the released 0x0 device |
| 2026-11-19 | release/4.0.8 fix, standard flavour, without Turbo | Start and world load under the bridge | pass, one device, no error |
| 2026-11-19 | release/4.0.8 b6b15079 on the player's machine | Turbo loaded as a renamed file (`$RI76P92.asi`, Turbo's size) | hang at start: the name check missed it and Turbo's 0x0 request after the first frame became a real second device; the check was removed |
| 2026-11-19 | release/4.0.8 b6b15079 on the player's machine | The same Turbo renamed back to `Turbo.asi` | pass: the game started and loaded (the fix of 4.0.7's crash) |
| 2026-11-19 | release/4.0.11, in-game runner | `tools/second_device_probe` (Turbo's request from a file of another name) right after the game's device, before its first frame | pass: `Second device asked`, the game's device given, the world loaded and ran 4 minutes |
| 2026-11-19 | release/4.0.11, in-game runner | The probe 600 ms after the first Present | pass: the game's device given |
| 2026-11-19 | release/4.0.11, in-game runner | Turbo Simulation Engine V3.4 (`Turbo.asi`, default `Turbo.txt`), Display Borderless and *Game setting* | pass: Turbo asked 0.1 to 0.3 s after the first Present and got the game's device |
| 2026-11-19 | release/4.0.11, in-game runner | No probe, no Turbo | pass: one device, no `Second device` line |

### Rewind mode (patch 0015)

| Date | Build | Check | Result |
|---|---|---|---|
| 2026-11-15 | patch 0015 on f35b86a with 0001 to 0014, `build.cmd` from a fresh fetch | `test_rewind_server` on the system's d3d9.dll and on DXVK (`d3d9vk_x64.dll` of the 4.0.1 package), NVIDIA GPU | 75 checks pass on each: tables and a reused id, contents of buffers, textures, render targets, the back buffer and the depth surface, device state, query answers, two rewinds to one snapshot, the memory limit, the refusals, `E_ABORT` after a failed write-back, no reference left on the device; a snapshot taken inside a scene; the game's 1024x768 D24S8 depth surface made with Discard: not copied, kept while each frame clears it first, given up at a draw before the `Clear`; a 4096x1 A32B32G32R32F default pool texture written by `UpdateTexture` after the snapshot: kept, and back float for float after a rewind |
| 2026-11-15 | the same pair | `test_rewind_device`, mode on and off, 12 runs each | pass: park, snapshot, plan (1 object to revive, 1 to drop), drop; a second thread's command waits for the whole park; with the mode off no cooperation block |
| 2026-11-15 | the pair of commit 8caad90, Apex Radiance 4.0.1, Steam 1.67.2, bridge with DXVK 3.1.1, a loaded world at 1024x768 | In game: the first snapshot | refused, nothing changed: `a 1024x768 depth surface of format 75 could not be copied (0x8876086c)`. The surface is one the game makes with Discard, which `StretchRect` does not copy; the test above reproduces the code. Such surfaces are no longer copied (feature page, Rewind mode) |
| 2026-11-16 | the pair of commit a358170, the same setup | In game: snapshot, plan and one rewind with the host tool | the snapshot kept 25,497 objects, 339 surfaces and 448 MB, with 5 depth surfaces made with Discard left out; the plan counted 166 objects to revive and 694 to drop; the rewind was applied and the game process came back equal to its snapshot. The server then read no command for 60 s (`The client did not come back within 60 s of a rewind`), so the game stopped presenting and the next park request timed out. Cause: the host sets events back to their state at the snapshot, which unset the event that told the client about the rewind. The server now reads the client's return from shared memory, and the client also parks from the semaphore wait |
| 2026-11-16 | the pair of commit 3eea11c, the same setup | In game: start of a session | one start in two crashed when the device was made: access violation reading 0 in the client's `GetBackBuffer`, called from a mod's `CreateDevice` hook, right after the client had destroyed the implicit swapchain. Cause: patch 0010's count of implicit references (patch 0016 then, now part of 0010 on the release branch). `test_rewind_device` now takes and returns a reference on a new device: it failed on the pair before 0016 with `AddRef` 1 and `Release` 0, and passes with it |
| 2026-11-16 | the pair of commit 956d61c, the same setup | In game: snapshot, 14 s of play, plan | the snapshot went through (25,468 objects, 339 surfaces, 448 MB); the plan was refused, nothing changed: `a 4096x1 surface of format 116 written after the snapshot could not be read first`. Format 116 is A32B32G32R32F, and a surface that cannot be locked is a level of a default pool texture. The server now reads such a level through a render target |
| 2026-11-17 | patch 0015 with the review fixes, `test_rewind_server` and `test_rewind_device` built from an exact upstream checkout | `test_rewind_server` on the system's d3d9.dll and on DXVK (`d3d9vk_x64.dll` of the 4.0.1 package); `test_rewind_device` mode on and off, both timeout settings | pass. New: a texture with a linked level and a swap chain with a back buffer linked without a reference, made after the snapshot, are freed by each of three rewinds (the device's count returns to its count at the snapshot; the code before the fix fails these checks on both libraries); after `fail` every Op is answered with `E_ABORT`; a park whose host stops writing Ops ends after `rewindParkTimeoutSec` (2 s in the test) and does not park again while `request` stays set. `test_rewind_device` needs the 0010 fix of a new device's reference count on the base (release 4.0.2 pull request), or its first check fails |
| 2026-12-06 | patch 0017 on 0001-0016 | `test-rewind.cmd` (`test_rewind_server` on the system's d3d9.dll, `test_rewind_device` mode on and off, both timeout settings); `test_rewind_server` on DXVK (`d3d9vk_x64.dll` of a test install) | pass: 174 checks on d3d9.dll and 124 on DXVK. New: two slots over a buffer written between and after them, a buffer destroyed and one made between them, rewinds in both orders, a write-back that keeps the other slot's contents first, a buffer nobody wrote copied by no slot, a plan for another slot, drops of the current and of a shelved slot, a refused snapshot that leaves the other slot held, the memory limit letting the slot used longest ago go first and every slot only when none is left to go, a later refusal that gives every slot up, no reference left on the device; slot Ops through the bridge pair |
| 2026-12-07 | patch 0017 on 0001-0016, DXVK | In game: a test host takes two snapshots and rewinds to a, b and a again, in one world and across a world load in the same process | pass in eight full runs in a row (16 jobs, 48 rewinds), each rewind verified by the host's memory hash and the sim clock. Not covered: more than two slots, the memory limit reached |
| 2026-12-07 | patch 0017 on 0001-0016, DXVK | In game: a test host takes three snapshots in one process (Bridgeport, then a world load to Sunset Valley, then one to Riverview), one slot each, with `rewindMaxKeptMB` 4096 | pass in two runs: at the third snapshot the slots keep 4592 and 4598 MB, past the limit, and the server lets slot 1 go (the one used longest ago). The slots then keep 2.9 GB. The Op to the released slot fails with E_FAIL and leaves the game as it was. Not covered: a rewind with three slots held. The host refused the rewinds to slots 2 and 3 itself, because game threads and connections from before those snapshots had ended by then |
| 2026-12-31 | patches 0022-0023 on 0001-0021, DXVK 3.1.1 | Unit tests (`command_history`, `sent_state`, `query_results`, `ipc_queue_wait`, `upload_parts`, `present_semaphore`, `shared_heap_allocator`, `response_lifetime`, `rewind_server`) and the device tests through the built pair. `test_sent_state_device` has new cases for draws and constants; run with the defaults, batching off, dropping off, all server responses, a small data ring and a thread-safe device | pass, except `test_late_create_device` on Windows' own d3d9: the server faults at its exit. The pair of before does the same; with DXVK the test passes |
| 2026-12-31 | the same, Apex Radiance `v5.0.0-beta.4` with open changes, Steam 1.67.2, Bridgeport, 120 Hz | In game: 10 minutes with the new pair, 10 with 0022 and the ring position copy of 0023, two times 10 with 0001-0021, same save | pass, no new error in the logs. Client work on the main thread 6.8 %, 8.5 %, and 12.2 % and 12.1 %. Time per frame unchanged (limit) |
| 2026-12-26 | patches 0018-0021 on 0001-0017, DXVK 3.1.1 | `test_late_readback_device`, `test_idle_copy_device` with timeouts off (as in the game), `test_late_create_device` (reply queue 256 and 10), `test_shader_warmup_device` through the built pair | pass. The readback test includes a busy server, on which the first draft of patch 0018 failed. `test_idle_copy_device` with timeouts on fails here, with the client of patches 0001-0017 too: the wait lasts longer than the 15 s the server holds its answer. The warm-up test: a list kept over sessions, ageing, a damaged record, a cut file, a file that is no list, a second process at the same time, the option off |
| 2026-12-26 | the same, Apex Radiance `v5.0.0-beta.4` with open changes, Steam 1.67.2, a large custom world at the fastest speed, 60 Hz | In game: 23 minutes with the list of the session before, against three runs of 24 minutes without it, same save | pass, no error in the logs. 7,095 shaders created in 2.1 s at the start, none refused; the load took as long as before. Longest frame 34 ms, and 42 ms in a second run with the pair from `build.cmd`, against 99, 63 and 102 ms; these were first uses of a shader. Not covered: the EA app, a first start after a driver update |
| 2026-12-23 | patches 0018-0020 | In game: `client.lateCreates` on and off, same build, a moving camera | 85,000 textures created without a wait, 59 waited, 4 refused at the call. No measured gain in frame time by itself (frames of 33 ms and more 5.6 and 5.2 a minute) |
| 2026-11-16 | this pair | In game | not run yet, see Open checks |

## In-game test plan

1. Install the zip into `Game\Bin`, start the game. **Expected:** `Options.ini` kept; Apex's log says `d3d9: RTX Remix
   bridge (DXVK in another process)`; Settings > Compatibility shows *RTX Remix bridge: Installed*.
2. Play an old save for an hour. **Expected:** no crash or stall; Apex's memory card keeps a large free block.
3. Switch Apex's window mode between Window, Borderless and Fullscreen, and change the resolution. **Expected:** each
   applies, no freeze.
4. EA app: the same with `client.targetProcess = TS3.exe`.
5. Start a recording, start a new save or add a lot so a loading screen shows, then stop. **Expected:** the recording
   folder holds `bridge32.log` and `bridge64.log` (and the DXVK log when present), listed in `About this capture.txt`;
   `Recording.txt` ends with a `No-scene frame trace` section with `[no-scene]` frames and a line per Apex pass that
   saved the vertex input.
6. With the 3.1.1 bridge (patch 0012), record from the main menu through a save's loading screen. **Expected:** no
   black quarter on the loading screen; in `Recording.txt`, `scene_target.cpp Resolve: N save(s), 0 STALE` (every
   other pass 0 STALE too). With an older bridge and Apex 3.1.1 STALE can still be counted (it is the client's answer),
   but the quarter stays drawn: the pass restores the FVF set last.
7. Rewind mode (test harnesses only): add `rewindMode = True` to both `bridge.conf` copies and play. **Expected:** no
   difference; `bridge32.log` has one `[Rewind] Rewind mode is on` line and `bridge64.log` no `[Rewind]` line until a
   host asks. With a host tool: snapshot in a loaded world, play 20 s, rewind. **Expected:** the game is back at the
   moment of the snapshot with the right picture and plays on, or the tool reports a refusal and nothing changed.

## Confirmed in game

- 3.0.0 under the bridge on Steam 1.67.2, with every Apex feature on (2026-11-09).
- The `dxvk.conf` setting ends the freeze on a switch to exclusive fullscreen (2026-11-09).

## Open checks

- Rewind mode (patch 0015) in game: the mode on and idle for a session, the numbers of a plan in a loaded world,
  and one rewind. The rewind Op itself (queue positions, the server's wait for the client) has no offline test:
  it needs a host that puts the game process back.
- Rewind mode slots (patch 0017) in game: a rewind while three slots are held. The kept objects use both the server's
  memory and video memory: with three worlds held, about 10 GB of server memory and 6.7 GB of an 8 GB card.
- The 32-bit test apps that run through the bridge (`test_rewind_device`, and upstream's `test_sent_state_device`)
  ended with an access violation in the client at the first `Present` in some early runs on the test machine, after
  the client had destroyed its implicit swapchain right after `CreateDevice`. That is the signature of patch 0010's reference
  count fault, which needs something in the process to take and return a reference on the new device. What did so in the
  test apps is not found (an injected overlay is the guess), and the runs are not repeated since the fix.
- Release 3.1.0 (commit `release: 3.1.0`): the release candidate ran under the bridge in game with Display set to Fullscreen as Borderless; the update card, the bridge guide and the uncompressed-textures card were not each exercised under the bridge on this machine.
- A report of walls flickering under the bridge with *Street lamps light lots* on (Steam 1.67.2, 3.0.0, session 2026-11-10 10-49-24); not reproduced or explained yet.

- The simulation clock stopped 60 s at 11 minutes once (al322, with `freeIdleManagedCopiesMs = 500`; both bridge logs
  stopped 86 s before, with no error). Not seen in other runs.
- `ts3TextureCacheShift = 2` for 60 minutes.
- The EA app build under the bridge on this machine.
- Sims3SettingsSetter's uncompressed lot and Sim textures under the bridge (reported to stutter).
- Which losable resource stays alive at a Reset.
- The black top-right quarter on loading screens (3840 x 2160, Borderless, S3SS loaded): the no-scene frame trace
  (session 2026-11-10 14-39-28) found the High-precision scene's resolve restoring a stale declaration, 248 STALE of
  249 no-scene frames. Bridge patch 0012 and Apex's vertex input restore are built; not yet run in game (test plan
  step 6).
- Patch 0011 (stale viewport after `SetRenderTarget(0)` or `Reset`): unverified in game that the sea no longer loses
  its reflection for a frame.
- Patch 0013 (idle copy fetches), as of 2026-11-11: unverified in game. Still to measure on a still lot: no blinking
  parts of the picture, and the game's free address space and largest block against the 3.1.0 bridge.
- `ApexRadiance.asi` 3.1.1 with the outdoor maps' room bases and UV maps in video memory (commit `94596c40`): the
  address space it frees under the bridge is not measured.

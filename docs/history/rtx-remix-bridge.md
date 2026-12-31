# RTX Remix bridge: history

Dated investigations behind [features/rtx-remix-bridge.md](../features/rtx-remix-bridge.md). Append only. Run ids
(alNNN) and #40 are the sims3-modernization harness's.

### Before 2026-11-09: the port in sims3-modernization

The bridge was ported to The Sims 3 in sims3-modernization (rodneypantonial/sims3-modernization#316, by
alexvixell35-stack, with dalexlol), and measured in its harness. Bugs found on the way:

| What | Cause | Outcome |
|---|---|---|
| Access violation reading 0x0 at `0x60F299` after 6.4 min (al280) | `Device_Clear` (`0x60F270`) calls `GetDepthStencilSurface` and tests only `hr < 0`; the client returned `S_OK` and NULL where d3d9 returns `D3DERR_NOTFOUND` (`GetRenderTarget` on an empty slot too) | Patch 0001; al281 then passed 30 min. Root cause and diff posted on upstream rtx-remix#1028 (an EA app build crash at 0x610329), which may be the same crash (inferred) |
| The game ends with 0xC0000409 right after a long log line (al306, 7.7 min) | The client's `Logger::emitLine` copies each line into a static 4096-byte buffer with `sprintf_s`, which fast-fails on 4 KB | Patch 0005; not reported upstream yet |
| `Options.ini` reset to defaults (1024x768, texture quality 1) | DXVK's TS3W profile keys on the exe name and the server is `NvRemixBridge.exe`; the game saw a new `lastdevice`. The server reads `dxvk.conf` from its working folder, Bin, not `.trex` (measured 2026-11-07) | The profile repeated in the package's `dxvk.conf` |
| Blurry, pixelated picture in a copy of Bin | The game ran DPI-unaware: Windows' `HIGHDPIAWARE` flag for TS3W is per exe path, and the runs had `client.enableDpiAwareness = False` | The package keeps the default `True` |
| A black window with Apex Radiance 2.18.3 | Render target 0 was a place-holder linked to the back buffer, so `GetRenderTarget(0)` and `GetBackBuffer(0, 0)` returned two objects; Apex's scene detection compares them and never saw the scene | Patch 0010 (al361 passed with Apex on); posted on loinyx/Sims3-ApexRadiance#59. Apex 3.0.0 also handles the old client |
| `fetched 8 bytes expected 4` errors (582 in al300) | The server pads small replies; the client copies the smaller size, so nothing is overrun | Quiet since patch 0004 |
| Sims3SettingsSetter's borderless window does not apply | It logs "Borderless fullscreen mode applied" but no Reset reaches the server; the same showed in-process | Open; Apex's own window mode applies through its Reset hook |

Memory: without the copy fixes the client's CPU copies of locked surfaces and buffers (585.5 MB of MANAGED copies at
the end of al285) ate the 350 MB the bridge freed at load. Patches 0003 and 0008 free the idle copies; both at 2 s
became the package defaults. A heap walk (al325) showed most of the remaining process-heap growth was patch 0004's
diagnostic tables, so the package ships `perfLogIntervalFrames = 0`.

### 2026-11-09: hand-over and release

The sims3-modernization maintainers handed the bridge over to Apex Radiance. Its build, patches, configuration and
package moved to `native/remix-bridge/` (`build.cmd`, `package.ps1`), and 3.0.0 published it as a separate download with
Settings > Compatibility naming it and offering it under *Optional* while DXVK runs inside the game.

### 2026-11-09: freeze on a switch to exclusive fullscreen

With the 3.0.0 zip, switching to exclusive fullscreen (or a new resolution) froze the game. The server's log showed
DXVK refusing each `Reset` ("device still has alive losable resources: Remaining resources: 1"), and the game called
Reset again every frame. DXVK's resources are not lost on a Reset, so the package's `dxvk.conf` sets
`d3d9.countLosableResources = False`: DXVK resets anyway and the one resource left alive stays valid. Confirmed in game
the same day; the zip was published again. Which resource stays alive was not found.

### 2026-11-15: rewind mode for test harnesses

A world load takes minutes, and a test that needs the same start state pays it every time. A harness that snapshots
the game process and puts its memory back avoids the load, but under the bridge the renderer lives in the server,
which a rewind of the game alone leaves in the later state: other data queue positions, ids handed out twice,
destroyed objects the game uses again. Patch 0015 adds the server's side, off unless `rewindMode = True`.

The first version left render target contents alone and counted the writes it could not undo. That is a silent
difference in the picture, so the patch now copies render targets and depth surfaces at the snapshot and refuses
what it cannot put back exactly (multisampled targets, volume writes). The client code showed that nothing limits
D3D9 calls to one thread: a command takes only its channel's send lock and `Present` does not take the device
lock. The parked client therefore holds both send locks, and the server reads no command between a rewind and the
client's return to the snapshot.

The first run in game refused its snapshot: the copy of a 1024x768 D24S8 depth surface failed with
`D3DERR_INVALIDCALL`. The game makes its depth surfaces with Discard (`0x617C5F` passes TRUE), and `StretchRect`
refuses such a source in d3d9 and in DXVK. D3D9 also leaves a Discard surface undefined after a `Present`, which is
where a snapshot is taken, so there is nothing to keep as long as the game clears the surface before it draws with
it. The server now checks exactly that in the command stream and gives the snapshot up when a draw comes first.

### 2026-11-16: the server waited for a client that could not answer

The first rewind that went through in game left the server silent for 60 s. After a rewind the server reads no
command until the client is back at its snapshot, and it waited for an event the client set once it saw another
event from the server. The host tool puts kernel objects back as well as memory, so it unset the server's event with
everything else, the client never saw it, and the game hung in its next call until the server's time limit. The
state now lives where a restore is the signal: a spare word in the client's channel mapping that the server sets and
the host's restore clears. A `Present` that waits for the server also answers a park request now, since a host
that cannot park the game cannot tell a slow server from a stopped one.

### 2026-11-16: a new device with no reference of its own

One game start crashed while the device was made: an access violation reading 0 in the client's `GetBackBuffer`,
called from a mod's `CreateDevice` hook. The server's log showed the client destroying the implicit depth surface and
swapchain right after `CreateDevice`. Patch 0010 had made render target 0 the swapchain's back buffer but still
counted it among the references the implicit objects hold on the device, and a back buffer references its swapchain.
So the device read its creator's reference as an implicit one: `AddRef` returned 1, and the matching `Release` found
the count at the implicit references and tore the device's implicit objects down. Code that already holds a second
reference does not trigger it. Why only some starts took and returned a reference that early is not established.
The fix takes the render target out of the count; it is part of patch 0010 on the release branch.

### 2026-11-16: a texture that cannot be locked

Fourteen seconds after a snapshot a 4096x1 A32B32G32R32F surface was written and the server gave the snapshot up:
it keeps the old contents of a surface by locking it, and the lock failed. A level of a default pool texture that is
not dynamic cannot be locked, in d3d9 and in DXVK; `UpdateTexture` and `UpdateSurface` are how such a texture is
written. `StretchRect` does copy one into a render target of the same format, and a render target can be read, so
the server takes that way round before the write and puts the contents back with `UpdateSurface`. Compressed
formats have no render target and still give the snapshot up.

### 2026-11-19: graphics options reset on a start from another folder

A player's diagnostics showed the game seeing a GeForce GTX 1050 Ti (`0x1c82`) on one start and the usual GeForce GTX 580
(`0x1080`) on the others; the server's DXVK log of that start showed no device override, and the change of `lastdevice` resets
`Options.ini`. DXVK reads `dxvk.conf` from the working folder (`DXVK_CONFIG_FILE` overrides it, DXVK 3.1.1
`Config::getUserConfig`), and the client starts the server with the game's working folder, so a start from another folder
than Bin found no `dxvk.conf`. Which folder that start used is unverified. Patch 0016 points the server at the `dxvk.conf`
next to the client. The package's `dxvk.conf` keeps the profile's ids but no longer sets its name: the game finds device
`0x1080` in `GraphicsCards.sgr` and takes the tier from that entry, so the name only reaches the logs (verified in the
1.67 script files; in game unverified).

### 2026-12-02: a crash in the bridge that came from a floor's freed draw data

A game under the bridge closed while a lot loaded (4.3.1-dev.15, ts3native 0.36.307 in Bin). The dump showed the bridge
client's `SetVertexDeclaration` (`d3d9.dll+0x3C960`) reading a usage counter through NULL: the declaration it was
handed, `0x555495EF`, was not one. The game's level floor object (vtable `0x01062680`) draws a piece with slot 6
(`0x00A851F0`): its draw owner is `this+0x2E0[index]`, and the callback `0x00A84D00` binds the owner's vertex layout
(`+0x6C`, through `0x0060EFB0`, which passes `layout+0x14`), vertex buffer (`+0x70`) and index buffer (`+0x78`).
The owner held float values where its buffer belongs (`+0x70` = `0x3FC00000`), and its layout at `0x06317F00` held
DXT blocks: both were freed memory used again. Apex Radiance's hook only forwarded the call; a d3d9 runtime given the
same pointer reads it too.

Draw owners are shared and counted (`[entry+8]` in a map, `0x00A89150` to `0x00A891CA`); the last release destroys
the owner (`0x00A85DF0`) and marks only the releasing level for a rebuild (`+0x260`, rebuilt by `0x00A8A820`).
ts3native's `VbOwnerDelay` frees those owners 2000 ms after their destructor and clears `+0x70`, and redirects the one
call of the alias copy `0x00A89030` (`0x00A89696`). Which level kept the pointer, and for how long, is not
established: a level not drawn for more than the delay and drawn again would match the dump, but this is unproven.
Apex's floor hooks (`FloorSetThunk`, `FloorRemoveThunk`) only note the level, and Lot Visibility does not touch floors.
No fix was made then (see 2026-12-05): skipping only the declaration would leave the same owner's buffer to fail next. Windows logged
16 game crashes in 14 days on that machine, most jumping to addresses that are not code; whether they share this cause
is unknown, as only the last one left a dump.

### 2026-12-05: the same crash in Build mode, and a guard on the game's draw inputs

A second game under the bridge closed 4 s after entering Build mode (4.3.6, ts3native with `VbOwnerDelay=1`). Same
site: the bridge client's `SetVertexDeclaration` read `0xEEEFF11F` through Apex Radiance's hook. The floor callback
`0x00A84D00` (called from `0x00A84D1B`) passed the vertex layout at `0xF12E2700`, which held DXT-like data; its `+0x14`
was `0xEEEFF0CF`. This time the draw owner itself was alive (vtable `0x00FF658C`): only its layout had been freed and
reused, which matches ts3native freeing the owner 2000 ms after its destructor while the layout goes at once.

Fix: under the bridge, Apex's trace hooks on `SetVertexDeclaration`, `SetStreamSource` and `SetIndices` check each
object set on the device (`CrashReport::PlausibleObject`: aligned, readable, a vtable whose first entry is code in a
loaded image). A call with an object that fails it is refused (`D3DERR_INVALIDCALL`); one from the game's own code
also marks that input dead; a later valid call of the same input clears it (`SetFVF` clears the declaration). While an input is
dead, `DrawPrimitive`, `DrawIndexedPrimitive` and the `UP` draws called from the game return `D3D_OK` without drawing,
so the floor piece is skipped for that frame instead of handing freed memory to the bridge. Each case is logged
(`[CrashTrace]`, the first 4 and every 1000th). The 2026-12-02 dump, where the buffer was freed too, is covered by
the `SetStreamSource` check. Checked offline (`tools/crash_trace_test`, `0xEEEFF0CF` is refused); not yet seen in game.

### 2026-12-07: several rewind snapshots in slots

A test host that runs jobs in more than one world, or from more than one start point, paid a world load for every
change of start state, because the server held one snapshot. Patch 0017 names a slot in bits 8-15 of the rewind Op,
so the host keeps one snapshot per start state and rewinds to any of them. Slots share unchanged objects through
per-object versions instead of copying the whole device state per slot, and a destroy stays deferred while any slot
holds the object. Past `rewindMaxKeptMB` the slot used longest ago goes first; an Op to a released slot fails and changes
nothing, so the host falls back to a load.

In game, two slots across a world load passed eight runs in a row. Three worlds held at once passed the limit at the
third snapshot, and the server released the first slot as designed. The kept objects use both the server's memory and
video memory (about 10 GB and 6.7 GB of an 8 GB card with three worlds), so the default limit stays at 4096 MB: in
practice two worlds per game process.

### 2026-12-26: waits in the client that a driver does not make

**Context:** a stack sampler on the game, the bridge client and the server in a large custom world, for the frames of 25 ms and more.

**Findings:**

- `GetRenderTargetData` waited in the call until the server had run every queued command (18-25 ms when Sims' textures were
  composed). Apex's own deferral, which asks first and locks later, could not help. The client then sent the same data back at unlock.
- The pass that frees idle copies freed all copies of a busy second at once: 3-17 ms in one Present, most of it a checksum that only
  the diagnostics use.
- Every frame of 60 ms and more was the first draw with a shader created just before. DXVK compiles it on its worker threads from its
  creation on, but the draw waits for the result. The driver's disk cache did not help: its file for the bridge stood at
  its size limit, so the same shaders were compiled in each session.
- Telling the game that every create succeeded (`sendCreateFunctionServerResponses = False`) crashed the server one minute into a
  session: the game had asked for a 2x2 texture with two levels, which the server refuses.

**Outcome:** patches 0018 to 0021. A readback waits at the lock, the idle pass works in steps of 0.25 ms, creates wait only for
something the server has not accepted before, and the shaders of the last sessions are created with the device. The bridge keeps a
shader by its content for the whole session, so creating and releasing it early is enough.

### 2026-12-31: the client's own work on the game's thread

**Context:** a stack sampler on the game's main thread, 10 minutes in Bridgeport, 120 Hz limit, the same save each time.

**Findings:**

- Without its waits, the client (patches 0001-0021) took 12.2 % and 12.1 % of the main thread in two runs. Locking was the largest single part.
- With patch 0022 and the ring position copy of 0023 it took 8.5 %, with all of 0022 and 0023 6.8 % (one run each).
- The time per frame did not change measurably in these runs: they were at the frame limit or waited for the server.
- A first draft let the server keep its copy of the ring position too. A rewind sets the server's writer back but leaves that copy
  too high, so the overwrite check of the replies would have been too loose. Only the client keeps one now.

**Outcome:** patches 0022 and 0023. The game's device is not thread-safe (`NON thread-safe` in the log), so sharing one lock between
the device and the channel would gain nothing here and was left out.

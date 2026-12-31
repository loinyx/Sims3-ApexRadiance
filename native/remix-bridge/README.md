# remix-bridge

NVIDIA's RTX Remix bridge (`dxvk-remix/bridge`, MIT, https://github.com/NVIDIAGameWorks/dxvk-remix) with our patches,
used to run TS3's DXVK in a 64-bit process. Ported from sims3-modernization (#316, by alexvixell35-stack), whose
maintainers handed it over to Apex Radiance. Findings, numbers and next steps: `docs/features/rtx-remix-bridge.md`.

- `build.cmd` fetches the pinned upstream commit into `src\`, applies `patches\` in order and builds `out\d3d9.dll`
  (x86 client) and `out\.trex\NvRemixBridge.exe` (x64 server). Needs git, VS 2022 C++ build tools and meson + ninja.
  It applies `patches\` only when it clones `src\` and skips that step when `src\.git` exists: after pulling a head that
  changes `patches\`, run `rmdir /s /q src` here before `build.cmd`, or the old patches stay in.
- `conf\`: `bridge.conf` (next to `d3d9.dll` and in `.trex`) and `dxvk.conf` (in Bin next to `d3d9.dll`; it repeats the ids of DXVK's TS3W
  profile, without which the game resets Options.ini).

Patches. Each applies after the ones before it. "Internal" is the name the #40 run reports use.

| Patch | Internal | What | Default |
|---|---|---|---|
| 0001 | 0001 | `GetRenderTarget` / `GetDepthStencilSurface` return `D3DERR_NOTFOUND` on an empty slot (TS3 crashed on `S_OK` + NULL). Posted on rtx-remix#1028. | always |
| 0002 | 0002 | log-only counters of the client's CPU copies of locked surfaces and buffers (`BridgePerf` lines) | with `perfLogIntervalFrames` |
| 0003 | 0003-0005 | `client.freeIdleManagedCopiesSec`: free a MANAGED texture level's client copy after N s without a lock, and fetch it back on the next lock. Also adds per-pool copy counters and `GetRenderTargetData` caller lines. | conf: 2 |
| 0004 | 0006-0010 | `[BridgeDiag]` lines: memory and live objects, frame outliers, upload repeats (full-data CRC32C), re-uploads after destroy, and creation / destroy / lock sites named by the game's callers | with `perfLogIntervalFrames` |
| 0005 | 0011 | logger: a log line of 4 KB or more no longer ends the game with 0xC0000409 (upstream bug) | always |
| 0006 | 0012 | `client.ts3TextureCacheShift` (TS3W 1.67 only): the ResourceCache counts a MANAGED texture's pixels as bytes >> N | off |
| 0007 | 0013 | `client.ts3TextureKeepAliveSec` (TS3W 1.67 only): unforced ResourceCache trims keep a texture for N s | off |
| 0008 | 0014 | `client.freeIdleBufferCopiesSec`: free a static vertex / index buffer's client copy (64 KB to 4 MB) after N s without a lock. A CRC32C checks each fetch. | conf: 2 |
| 0009 | 0015 | `client.freeIdleManagedCopiesMs`: 0003's threshold in milliseconds | off |
| 0010 | 0016 | render target 0 is the implicit swapchain's back buffer 0 object, so `GetRenderTarget(0)` and `GetBackBuffer(0, 0)` return the same surface, as in d3d9 and DXVK (upstream made a separate place-holder; Apex Radiance compares the two by pointer and drew a black picture). The back buffer is not counted as an implicit reference to the device, so an AddRef and a Release on a new device (a CreateDevice hook) keep its swapchain | always |
| 0011 | | render target 0 also resets the viewport and the scissor rectangle, as d3d9 does | always |
| 0012 | | `SetFVF` and `SetVertexDeclaration` replace each other, as in d3d9 (a stale declaration stayed bound) | always |
| 0013 | | idle copy fetches: a freed MANAGED level is always fetched, a lock fails when no whole copy came back, texture fetches are CRC32C-checked, only copies of 64 KB and more are freed. Review fixes from upstream pull request 172: a Present frees only its own device's copies, a copy is freed only when its readback fits one server response (about half the server's data ring), write-only (D3DUSAGE_WRITEONLY) buffers keep their copy | with 0003 / 0008 |
| 0014 | | a surface's new client copy starts zeroed, as a new d3d9 or DXVK texture does (some lots drew their ground black: the game uploads part of a terrain overlay map it never wrote) | always |
| 0015 | | `rewindMode`: rewind mode for test harnesses. A test host snapshots the game process and later puts its memory back, and the server returns to the D3D9 state of the snapshot exactly or refuses. `rewindMaxKeptMB` (1024) limits what a snapshot keeps alive. Offline tests: `test-rewind.cmd` | off |
| 0016 | | the server's DXVK reads the `dxvk.conf` next to the client `d3d9.dll` (`DXVK_CONFIG_FILE`, unless already set), not one in the folder the game was started from | always |
| 0017 | | `rewindMode` slots: bits 8-15 of an Op name one of several snapshots the server holds at once, which share unchanged objects; the cooperation block says version 2 | with `rewindMode` |
| 0018 | | `client.lateReadback`: `GetRenderTargetData` returns at once and the next lock of the surface waits for the data, as D3D9 drivers do; a surface read back is no longer sent to the server again | on |
| 0019 | | the pass that frees idle copies (0003, 0008) takes at most 0.25 ms of a Present and goes on in the next; the CRC32C of a freed copy is made with `perfLogIntervalFrames` only | always |
| 0020 | | `client.lateCreates`: creating a texture, vertex or index buffer, depth surface or state block waits for the server only for the first object of a kind it has accepted; a refused first one still fails at the call | on, with `serverCmdQueueSize` above 16 (conf: 256) |
| 0021 | | `client.shaderWarmup`: the shaders of the last sessions are created again with the device, so that DXVK compiles them during loading and not at their first draw; listed shaders, repeated vertex declarations and small volume textures do not wait for the server's answer (with 0020) | on, with `server.useVanillaDxvk` |
| 0022 | | one light recursive lock per state setter instead of two CRT mutexes (NVIDIA's dxvk-remix f99c7ddf3) | always |
| 0023 | | draws travel as the last record of the state packet before them, float shader constants are compared before they are copied, the client re-reads the server's ring position only when it needs room. **Client and server must be from the same build.** | draws with `client.batchState`, constants with `client.dropRedundantState`, the rest always |

The TS3-only options patch the game's code in memory only when the bytes there match TS3W 1.67. Otherwise they change
nothing.

`package.ps1` assembles the player package after `build.cmd`. It fetches the DXVK 3.1.1 release (checked by SHA-256)
for the server's renderer and writes `out\package\` and `out\Apex-Radiance-RTX-Remix-bridge.zip`, laid out as in Bin:
- `d3d9.dll` (the client), `bridge.conf` and `dxvk.conf`;
- `.trex\NvRemixBridge.exe` (the server), `.trex\d3d9vk_x64.dll` (DXVK x64) and `.trex\bridge.conf`;
- `licenses\` (bridge and Detours MIT, DXVK zlib) and the player notes from `PLAYER-README.txt`.

The EA app build runs `TS3.exe`: its players set `client.targetProcess = TS3.exe` in both bridge.conf files.
Apex Radiance 3.0.0 detects the bridge and works under it, with or without patch 0010 (issue 59 is fixed on Apex's
side; 0010 stays because it matches what d3d9 and DXVK return).

To move to a newer upstream: change `COMMIT` in `build.cmd`, delete `src\`, and run it. Refresh any patch that no
longer applies with `git diff`, from a checkout of the new commit that has the earlier patches applied.

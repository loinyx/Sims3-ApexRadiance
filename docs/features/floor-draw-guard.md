# Floor Draw Guard

A game fix that stops a crash while a lot is drawn: when the game rebuilt a lot's floors it freed the floor pieces but
kept drawing them from a list it had not yet remade. With the fix that list draws nothing until the game remakes it,
and a floor piece is drawn only while its floor still owns it. Floors the game has not rebuilt are drawn as before.

## Status

| | |
|---|---|
| Availability | Released in 4.3.9 |
| Default | Always on; no menu row |
| Menu | None |
| Configuration | None |
| Source | [`features/floor_draw_guard.{h,cpp}`](../../features/floor_draw_guard.cpp) |

## The problem

A level floor object (vtable `0x01062680`, Steam 1.67.2) keeps its pieces in two hash maps (`+0x27C` buckets / `+0x280`
bucket count, and `+0x29C` / `+0x2A0`; node `+8` value, `+0x10` next) and a draw list of pointers to them (vector
`+0x2E0` / `+0x2E4` / `+0x2E8`), made from both maps by `0x00A8A490`. A piece is a 0x80-byte record (constructor `0x00A88020`): `+0x68` stride, `+0x6C` vertex declaration,
`+0x70` vertex buffer, `+0x78` triangle count.

- The floor's draw (vtable slot 6, `0x00A851F0`) takes `list[index]`, skips it when `+0x78` is 0, and hands it to the
  pass callback `0x00A84D00`, which calls `0x0060EFB0` (`SetVertexDeclaration` with `[+0x6C]+0x14`), sets the stream
  and draws.
- `0x00A89CB0` (its only call is `0x00A9EE66`, in the lot's floor rebuild `0x00A9ECD0`) releases every piece's vertex
  buffer, deletes every piece of the first map and makes new ones. It does not touch the draw list.
- Only vtable slot 18 (`0x00A8AAF0` -> `0x00A8A490`) remakes the list; the floor update `0x00A8A820` does not.

A draw in that window reads freed memory. Two crash reports show it: an access violation at `TS3W.exe+0x20EFB8`
reading `0x15` (the freed piece's memory reused by another object, declaration field 1), and one inside `d3d9.dll`
after `0x0060EFDC` (a garbage declaration). Both on the main thread, with no script running, the path
`0x006EE874 -> 0x00A851F0 -> 0x0079A300 -> 0x007A0A70 -> 0x00A84D00 -> 0x0060EFB0`.

## How Apex Radiance solves it

1. At start-up four byte patterns are searched once each in the game executable: the free function, its call site,
   the pass callback and the floor draw. The call site must call the free function and the draw must push the
   callback exactly four times; otherwise the fix stays off.
2. **Root cause.** The call at `0x00A9EE66` goes to Apex, which runs the game's function and then points every slot of
   the draw list, up to its capacity, at an empty piece in Apex (triangle count 0). The draw skips it, as it skips a
   new piece before its geometry is built, until slot 18 remakes the list.
3. **Guard.** The four `push 0x00A84D00` in the draw push Apex's callback, which calls the game's callback only when
   the piece is in one of its floor's two piece maps; any other piece is not drawn, and the first eight are logged.

## Settings

None.

## Compatibility and interactions

- [Level light share](night-lighting/level-light-share.md) wraps the floor set and remove calls of the same object;
  this fix patches other sites.
- A floor rebuilt by the game draws nothing until the game remakes its list: the same frames in which the game drew
  freed pieces.

## Limitations

- A piece freed by a path other than `0x00A89CB0` is caught by the guard only (not drawn, logged).
- The guard walks the floor's piece maps for every pass of a floor draw (a few dozen pieces per floor).
- EA app 1.69: patterns not checked yet; a build where one is not found once keeps the fix off and logs it.

## Technical reference

- Log: `[FloorDrawGuard] On: ...`; `[FloorDrawGuard] Floor 0x... remade its pieces: N draw slots draw nothing ...`
  (first four); `[FloorDrawGuard] Floor 0x...: piece 0x... is in neither of its piece maps, not drawn` (first eight).
- Installed in `InitBody` after the bone index guard (`apex_main.cpp`), with `MemPatch::WriteCodeBatchSuspended`.

## Rejected approaches

- Checking the first piece map only: the second map's pieces (drawn in Build mode) were refused in game.

- Remaking the list (`0x00A8A490`) right after the rebuild: the new pieces have no geometry yet, so it draws the same
  nothing and depends on more of the game's state.
- Checking only for a readable declaration pointer: the freed memory is usually readable and holds plausible values.

## See also

- [Validation](../validation/floor-draw-guard.md)

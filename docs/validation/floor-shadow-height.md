# Floor Shadow Height: validation

The feature is described in [features/floor-shadow-height.md](../features/floor-shadow-height.md). Floors above the ground must keep their
sunlight in every frame, and no other shadow may change.

## Automated tests

`tools/floor_shadow_height_test` (x86):

```powershell
powershell -File tools/floor_shadow_height_test/run.ps1 [-Exe <TS3W.exe>]
```

It puts the parameter to 0 as the game's own set-up does (value, count of changes, scope and place), leaves a store that is not there or a handle
not given yet alone, and checks that the hook runs once, before the pass, with the pass's own argument. With `-Exe` it checks that both patterns
match once, in one function, and that a platform's value is 0.1875 m.

## Latest results

| Date | Commit | Harness | Result | Backend |
|---|---|---|---|---|
| 2026-12-24 | 5.0.0 working tree | `tools/floor_shadow_height_test -Exe` on Steam 1.67.2 TS3W.exe | All checks pass | None |
| 2026-12-24 | 5.0.0 working tree | In-game runner, the house with a deck and a porch, 17:00 at speed 3, Build mode and stories changed three times | The log says a height of 0.1875 m was put right four times within 0.5 s (further ones are not logged); the raised floors keep their light in all 12 pictures | In game, 3840 x 2160 |
| 2026-12-24 | Test build, the fix 12 s on in every 36 | In-game runner, the same house and camera, stories and Build mode changed six and three times | The game left 0.1875 m by itself before the shadow pass in 194 frames of about 6,400, none before the first change of story | In game, 3840 x 2160 |
| 2026-12-24 | Test build, 0.1875 m put in on purpose for 12 s in every 36 | In-game runner, a house with a deck and a porch at dusk, speed 3 | The deck and the porch lose their sunlight as in the player's recording while the patio on the ground keeps it; with the fix, and with the game left alone, both are lit | In game, 3840 x 2160 |
| 2026-12-24 | before the fix | A player's recording at speed 3 | Nine blinks of the raised floors, each a few frames before a line in the log for a reflection cube | In game, 3840 x 2160 |

## In-game test plan

1. Start the game. **Expected log:** `[FloorShadowHeight] On: ...`.
2. On a lot with a deck or a raised house, by day, look at the raised floors outside from above, at speed 3, for some minutes. **Expected:** their sunlight
   never goes out for a moment.
3. Switch between Live and Build mode and change stories a few times with the same view. **Expected:** the same; the log says
   `The floors' shadows were 0.1875 m too high in this frame: put right` up to four times.

## Open checks

- Winter, with snow along the floors' edges: whether the snow's own set-up (`0x00A79080`) can set the height inside the shadow pass.
- The EA app 1.69 build (patterns not checked on it).

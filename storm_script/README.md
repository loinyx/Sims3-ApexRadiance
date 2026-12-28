# Storm script

The game side of [Storms & Tornadoes](../docs/features/living-world.md): Sims take cover, lights flicker, the power fails, and a
cleanup crew can be called. It finds the numbers Apex Radiance shares with it in memory and changes nothing without them.

| File | Does |
|---|---|
| `Storm.cs` | Start, the shared numbers, falling trees, fog |
| `Shelter.cs` | Taking cover, moodlets, traits |
| `Crew.cs` | The phone call, the cleanup and its price |
| `Drips.cs` | Rain through a damaged roof |
| `Power.cs` | Flickering lights and power cuts |

## Build

It needs a C# 3 compiler for .NET 2.0 (Mono's `mcs`) and these assemblies taken from the player's own game, which are not
part of this repository: `mscorlib`, `System`, `System.Xml`, `SimIFace`, `Sims3GameplaySystems`, `Sims3GameplayObjects`, `UI`,
`Sims3Metadata`.

```sh
mcs -nostdlib -noconfig -target:library -optimize+ -langversion:3 -out:LoneCorpStormDamage.dll -r:<each assembly> *.cs
python pack.py LoneCorpStormDamage.dll LoneCorp_StormDamage.package
```

The package then goes into `resources/ApexRadiance_Plants.bin` with
[`tools/living_world_pack/pack.py`](../tools/living_world_pack/pack.py).

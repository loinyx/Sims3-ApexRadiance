# Apex Launcher: Worlds

Worlds lists every world a new game can start in, each with the picture the game's own world list shows. Play on a world
starts a new game there without the main menu. The list can be searched, narrowed to one kind of world, put in another
order, and worlds can be marked as favourites.

## Status

| | |
|---|---|
| Availability | In development |
| Default | On |
| Menu | Worlds |
| Configuration | `settings.json` (`WorldFavourites`, `WorldsPlayed`, `WorldPlace`, `WorldSort`; [data files](data-and-files.md)) |
| Source | [`MainWindow.Worlds.cs`](../../../installer/ApexSetup/MainWindow.Worlds.cs), [`WorldCard.cs`](../../../installer/ApexSetup/WorldCard.cs), [`Expansions.cs`](../../../installer/ApexSetup.Core/Expansions.cs) (`Worlds`), [`Launch.cs`](../../../installer/ApexSetup.Core/Launch.cs) |

## The problem

A new game is started from the main menu, whose world list shows a few worlds at a time and has no search. With many
custom worlds installed, finding one takes long, and the main menu has to load first.

## How Apex Radiance solves it

1. **The list** (`Worlds.List`). `*.world` files in `GameData\Shared\NonPackaged\Worlds` of the game and of each pack, and
   in `Documents\...\InstalledWorlds`. Folders below these are not read. A file name found twice is one world.
2. **What is left out.** The file's own WorldType says what it is: holiday destinations (1), universities (3) and the
   future (4) are left out, as in the game's New Game list. When a file cannot be read, the packs' test worlds are
   recognised by name.
3. **Cards.** Picture, name, where the world is from, and how many saves are in it (`Worlds.SavesIn` counts the saves that
   hold an `.nhd` of that world). Pictures are read when a card first shows them.
4. **Play.** Goes through the same steps as a save's Play ([Home and Play](home-and-play.md)): updates, the checks before
   play, automatic backups and the session watch. A world is handed to `Launch` as `world:<file>.world` and becomes
   `-worldFile:"<file>.world"`. After a crash in a new game that was never saved, nothing is offered to open again.

## Settings

None. The favourites, the chosen kind and the order are kept between starts.

## Compatibility and interactions

- Worlds added from the Mods screen ([Mods](mods.md#adding-files)) appear when the page is next shown.
- The EA app edition starts a world the way it starts a save, with the same requirements.

## Limitations

- Starting a world in the running game is unverified on both editions; the command line is covered by the offline tests.
- A world that needs a pack or store content the player lacks is listed; the game decides whether it opens.

## Technical reference

- WorldType is the 32-bit value at offset 6 of resource type `0x296A6258`. It is read once per file and kept in memory until
  the file changes.
- The cards are in an `ItemsRepeater`, so only those in view exist.

## Rejected approaches

None recorded.

## See also

- [Home and Play](home-and-play.md)
- [Saves and backups](saves-and-backups.md)
- [Validation](../../validation/installer.md)

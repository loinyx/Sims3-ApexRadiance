// Attempts to lose a save or a backup through the game's caches and the uninstall: caches cleared, put back and dropped in two
// Documents folders, a clear cut off half way, a drop Windows holds, a copy named like an older one (the clock set back), the
// same folder named in another case, and an uninstall whose kept-out saves can't all go back. Each ends with every save and
// its zip still there, and the player told when something did not go through.
using ApexSetup;

static partial class SavesTests
{
    static void LoseCaches(Action<bool, string> check, string a, string b, string c, string game)
    {
        var (wait, quiet) = (Fs.RetryDelay, Engine.Log);
        Fs.RetryDelay = TimeSpan.Zero;
        try
        {
            string[] names = ["CASPartCache.package", "scriptCache.package", @"WorldCaches\Town_objects.package", @"Thumbnails\CASThumbnails.package", @"DCCache\dcc.ent"];
            void Caches(string docs)
            {
                foreach (var n in names) { var p = Path.Combine(docs, n); Directory.CreateDirectory(Path.GetDirectoryName(p)!); File.WriteAllText(p, docs + n); }
            }
            bool CachesBack(string docs) => names.All(n => File.Exists(Path.Combine(docs, n)) && File.ReadAllText(Path.Combine(docs, n)) == docs + n);
            bool Good(string docs, string zip)
            {
                try { SaveBackups.Verify(SaveCopies.Zips(docs, _ => true).Single(z => z.Point.Path == zip).Point); return true; }
                catch (Exception) { return false; }
            }
            void WithBackup(Save s) { Directory.CreateDirectory(s.Dir + ".backup"); File.Copy(Path.Combine(s.Dir, "Meta.data"), Path.Combine(s.Dir + ".backup", "Meta.data")); }

            var (sa, sb) = (Make(a, "Town"), Make(b, "Town"));
            WithBackup(sa);
            var (za, zb) = (Saves.Backup(sa, a), Saves.Backup(sb, b));
            Caches(a); Caches(b);
            var (savesA, savesB) = (Snap(Path.Combine(a, "Saves")), Snap(Path.Combine(b, "Saves")));
            bool Intact() => Same(savesA, Snap(Path.Combine(a, "Saves"))) && Same(savesB, Snap(Path.Combine(b, "Saves"))) && Good(a, za) && Good(b, zb);

            // a clear cut off half way by a cache in use: every cache back where it was, the saves and their zips untouched
            var failed = false;
            using (new FileStream(Path.Combine(a, @"Thumbnails\CASThumbnails.package"), FileMode.Open, FileAccess.Read, FileShare.None))
                try { GameCaches.Clean(a); } catch (IOException) { failed = true; }
            check(failed && CachesBack(a) && GameCaches.Backup(a) is null && Intact(), "lose caches: a clear cut off half way puts every cache back and touches no save or zip");

            // both games cleared, one game ends normally: only its own copy goes, the other's comes back whole
            GameCaches.Clean(a);
            GameCaches.Clean(b);
            SessionHistory.Add(new(DateTime.Now, TimeSpan.FromMinutes(5), 1L << 30, SessionEnd.Normal, 0), a);
            check(GameCaches.Backup(a) is null && GameCaches.Backup(b) is not null && Intact(), "lose caches: a normal end drops only that game's copy; every save and zip stays");
            check(GameCaches.Restore(b) && CachesBack(b) && Intact(), "lose caches: the other game's copy goes back whole to its own folder");

            // a drop Windows holds is marked, never shown again; a new clear beside it is the one Undo puts back
            Caches(a);
            GameCaches.Clean(a, [CacheGroup.Scripts]);
            var held = GameCaches.Backup(a)!;
            Engine.Log = _ => { };
            using (new FileStream(Path.Combine(held, "scriptCache.package"), FileMode.Open, FileAccess.Read, FileShare.None))
                SessionHistory.Add(new(DateTime.Now, TimeSpan.FromMinutes(5), 1L << 30, SessionEnd.Normal, 0), a);
            Engine.Log = quiet;
            var dropped = GameCaches.Backup(a) is null;
            Thread.Sleep(5);
            GameCaches.Clean(a, [CacheGroup.Worlds]);
            check(dropped && GameCaches.Restore(a, last: true) && File.Exists(Path.Combine(a, @"WorldCaches\Town_objects.package")) && GameCaches.Backup(a) is null && Intact(),
                "lose caches: a held drop stays dropped and the clear after it goes back with Undo; saves and zips untouched");

            // the clock set back (or the hour winter time repeats) names a copy like an older one: what it moved is still put back
            Caches(a);
            var root = GameCaches.BackupRoot(a);
            var now = DateTime.Now.AddSeconds(3); // (made ahead of the clock: a slow disk needs seconds for them)
            for (var ms = 0; ms < 1500; ms++)
                Directory.CreateDirectory(Path.Combine(root, now.AddMilliseconds(ms).ToString("yyyyMMdd-HHmmss-fff", System.Globalization.CultureInfo.InvariantCulture)));
            while (DateTime.Now < now) Thread.Sleep(5);
            var inRange = DateTime.Now < now.AddMilliseconds(1000);
            GameCaches.Clean(a, [CacheGroup.Scripts]);
            check(inRange && !File.Exists(Path.Combine(a, "scriptCache.package")) && GameCaches.Restore(a) && CachesBack(a) && GameCaches.Backup(a) is null && Intact(),
                "lose caches: a copy named like an older one keeps what it moved, and Put back returns it");

            // the same Documents folder named in another case: one copy, put back to the same place
            GameCaches.Clean(a.ToUpperInvariant());
            check(GameCaches.Backup(a) is not null && GameCaches.Restore(a) && CachesBack(a) && Intact(), "lose caches: a folder named in another case finds the same copy");

            // the uninstall puts kept-out saves back: one whose previous version can't follow stays kept out, whole, and is
            // listed; a namesake of a save in the game (another case) comes back under a free name with its previous version
            var lower = Make(c, "town");
            WithBackup(lower);
            SaveCopies.Store(c, lower);
            var farm = Make(c, "Farm");
            WithBackup(farm);
            SaveCopies.Store(c, farm);
            var town = Make(c, "Town");
            var zf = Saves.Backup(SaveCopies.Stored(c).Single(s => s.Name == "Farm"), c);
            Caches(c);
            GameCaches.Clean(c);
            var kept = SaveCopies.Stored(c).ToDictionary(s => s.Name, s => (s.Dir, Saves: Snap(s.Dir), Backup: Snap(s.Dir + ".backup")));
            var inGame = Snap(town.Dir);
            SaveCopies.FailPoint = p => { if (p == "move" && Directory.Exists(Path.Combine(c, "Saves", "Farm.sims3"))) throw new IOException("stop at move"); };
            Engine.Log = _ => { };
            var left = Uninstall.FromDocuments(new Game(game, Path.Combine(game, "Game", "Bin"), "TS3W.exe", Edition.Steam, "1.67.2"), c, keepSettings: false);
            Engine.Log = quiet;
            SaveCopies.FailPoint = _ => { };
            var back = Path.Combine(c, "Saves", "town (2).sims3");
            check(left.SequenceEqual([kept["Farm"].Dir]) && Same(kept["Farm"].Saves, Snap(kept["Farm"].Dir)) && Same(kept["Farm"].Backup, Snap(kept["Farm"].Dir + ".backup"))
                  && Same(kept["town"].Saves, Snap(back)) && Same(kept["town"].Backup, Snap(back + ".backup")) && Same(inGame, Snap(town.Dir)) && Good(c, zf),
                "lose uninstall: a kept-out save that can't go back stays whole and is listed; a namesake comes back under a free name with its previous version");
            left = Uninstall.FromDocuments(new Game(game, Path.Combine(game, "Game", "Bin"), "TS3W.exe", Edition.Steam, "1.67.2"), c, keepSettings: false);
            var farmBack = Path.Combine(c, "Saves", "Farm.sims3");
            check(left.Count == 0 && Same(kept["Farm"].Saves, Snap(farmBack)) && Same(kept["Farm"].Backup, Snap(farmBack + ".backup")) && Good(c, zf)
                  && GameCaches.Restore(c) && CachesBack(c), "lose uninstall: tried again, it comes back whole; its zip and the cache copy stay");
        }
        finally
        {
            (Fs.RetryDelay, Engine.Log) = (wait, quiet);
            SaveCopies.FailPoint = _ => { };
            File.Delete(Path.Combine(Paths.Data, "sessions.json"));
        }
    }
}

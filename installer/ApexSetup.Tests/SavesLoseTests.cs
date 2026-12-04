// Attempts to lose or corrupt a save or a backup: a change cut short where putting things back fails too, a clock that went
// back, empty folders in a save, names that leave the save, damaged zips, no Recycle Bin and many saves under a space limit.
// Each ends with the save and at least one good copy of it still there, and the player told when something went wrong.
using System.IO.Compression;
using ApexSetup;

static partial class SavesTests
{
    static void Lose(Action<bool, string> check, string docs, string recycled)
    {
        var choices = Path.Combine(Paths.Data, "backups.json");
        File.Delete(choices);
        SavePoint[] Points(string n) => SaveCopies.Zips(docs, x => x.Equals(n, StringComparison.OrdinalIgnoreCase)).Select(z => z.Point).OrderBy(p => p.Made).ToArray();
        SavePoint Point(string zip) => SaveCopies.Zips(docs, _ => true).Single(z => z.Point.Path == zip).Point;
        Dictionary<string, string> Files(string zip)
        {
            using var z = ZipFile.OpenRead(zip);
            return z.Entries.Where(e => !e.FullName.EndsWith('/') && e.Name != SaveBackups.ModsName).ToDictionary(e => e.Name, e => { using var s = e.Open(); return Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(s)); });
        }
        Dictionary<string, string> Hashes(string dir) => Directory.GetFiles(dir).ToDictionary(f => Path.GetFileName(f), f => Sha(f));
        bool Holds(string zip, Dictionary<string, string> files) => Files(zip) is var z && z.Count == files.Count && files.All(f => z.GetValueOrDefault(f.Key) == f.Value);
        var wait = Fs.RetryDelay;
        Fs.RetryDelay = TimeSpan.Zero;
        try
        {
            // a restore whose swap fails and whose putting back fails too (a folder took the save's name meanwhile): the zip of the
            // save as it was stays, and so does the save, aside, until the start-up recovery
            var s = Make(docs, "Swap");
            var older = Point(Saves.Backup(s, docs));
            File.AppendAllText(Path.Combine(s.Dir, "TravelDB.package"), "played since");
            var played = Hashes(s.Dir);
            SaveCopies.FailPoint = p =>
            {
                if (p != "swap") return;
                Directory.CreateDirectory(s.Dir);
                File.WriteAllText(Path.Combine(s.Dir, "other.txt"), "not the save");
                throw new IOException("stop at swap");
            };
            var told = Throws<SetupException>(() => SaveCopies.Restore(docs, s, older));
            SaveCopies.FailPoint = _ => { };
            var kept = Points("Swap").Where(p => p.Note == SaveCopies.BeforeRestore).ToList();
            var aside = Directory.GetDirectories(Path.Combine(docs, "Saves", ".apex-work"), "Swap.sims3.old-*");
            check(told && kept.Count == 1 && Holds(kept[0].Path, played) && aside.Length == 1 && Hashes(aside[0]).Count == played.Count,
                "lose: a restore that can't put the save back tells where it is, and the zip of the save as played stays");
            Directory.Delete(s.Dir, true);
            SaveCopies.Recover(docs);
            check(Directory.Exists(s.Dir) && Hashes(s.Dir).All(f => played.GetValueOrDefault(f.Key) == f.Value) && Hashes(s.Dir).Count == played.Count && File.Exists(kept[0].Path),
                "lose: at start the save set aside goes home, and its zip stays");
            // the same, but the folder that took its name stays: the original goes to the Recycle Bin only while the zip made
            // of it holds it; without that zip it comes back beside it under a free name
            foreach (var zipped in new[] { false, true })
            {
                // (played since every zip of it)
                File.AppendAllText(Path.Combine(s.Dir, "TravelDB.package"), "played again");
                played = Hashes(s.Dir);
                SaveCopies.FailPoint = p =>
                {
                    if (p != "swap") return;
                    Directory.CreateDirectory(s.Dir);
                    File.WriteAllText(Path.Combine(s.Dir, "other.txt"), "not the save");
                    throw new IOException("stop at swap");
                };
                Throws<SetupException>(() => SaveCopies.Restore(docs, Saves.List(docs).First(x => x.Name == "Swap"), older));
                SaveCopies.FailPoint = _ => { };
                var zip = Points("Swap").Last(p => p.Note == SaveCopies.BeforeRestore).Path;
                if (!zipped) File.Delete(zip);
                var inBin = Directory.GetDirectories(recycled);
                SaveCopies.Recover(docs);
                var went = Directory.GetDirectories(recycled).Except(inBin).ToList();
                var free = Path.Combine(docs, "Saves", "Swap (2).sims3");
                var ok = File.Exists(Path.Combine(s.Dir, "other.txt")) && (!Directory.Exists(Path.Combine(docs, "Saves", ".apex-work")) || !Directory.EnumerateDirectories(Path.Combine(docs, "Saves", ".apex-work"), "Swap.sims3.old-*").Any())
                    && (zipped ? went.Count == 1 && Hashes(went[0]).Count == played.Count && Holds(zip, played) && !Directory.Exists(free)
                               : went.Count == 0 && Directory.Exists(free) && Hashes(free).Count == played.Count && Hashes(free).All(f => played.GetValueOrDefault(f.Key) == f.Value));
                check(ok, zipped ? "lose: a set-aside save whose name was taken goes to the Recycle Bin only while its zip holds it"
                                 : "lose: a set-aside save whose name was taken and has no zip comes back under a free name");
                Directory.Delete(s.Dir, true);
                Directory.Move(zipped ? went[0] : free, s.Dir); // (the save as played, for what follows)
            }

            // the clock went back (a year ahead before, right now): the zip made before going back, the only copy of the latest
            // play, is not pruned by older zips that look newer; and the save is still backed up when the game closes
            var c = Make(docs, "Clock");
            void Times(DateTime t) { foreach (var f in Directory.GetFiles(c.Dir)) File.SetLastWriteTime(f, t); }
            Times(DateTime.Now.AddYears(1));
            var ahead = new List<string>();
            for (var i = 0; i < 4; i++)
            {
                var z = Saves.Backup(c, docs, i == 0 ? SaveBackups.AutoClose : SaveCopies.BeforeRestore);
                File.SetLastWriteTimeUtc(z, DateTime.UtcNow.AddYears(1).AddMinutes(i));
                ahead.Add(z);
            }
            File.AppendAllText(Path.Combine(c.Dir, "TravelDB.package"), "played with the clock right");
            Times(DateTime.Now);
            c = Saves.List(docs).First(x => x.Name == "Clock");
            var latest = Hashes(c.Dir);
            BackupChoices.Change(o => o.Saves["Clock"] = new() { OnClose = true });
            var due = SaveBackups.Due(docs, BackupMoment.Close).Any(x => x.Name == "Clock");
            BackupChoices.Change(o => o.Saves.Remove("Clock"));
            var before = Points("Clock").Select(p => p.Path).ToHashSet();
            SaveCopies.Restore(docs, c, Point(ahead[1]));
            var made = Points("Clock").Where(p => !before.Contains(p.Path)).ToList();
            check(due && made is [{ Note: SaveCopies.BeforeRestore }] && Holds(made[0].Path, latest),
                "lose: after the clock went back the zip made before a restore stays, and the save is still backed up when the game closes");

            // a save with an empty folder in it: the zip holding its newest play is still known after more restores
            var e = Make(docs, "Empty");
            Directory.CreateDirectory(Path.Combine(e.Dir, "Spare"));
            var first = Point(Saves.Backup(e, docs));
            File.AppendAllText(Path.Combine(e.Dir, "TravelDB.package"), "the newest play");
            File.SetLastWriteTime(Path.Combine(e.Dir, "TravelDB.package"), DateTime.Now.AddMinutes(-5));
            var newest = Hashes(e.Dir);
            e = SaveCopies.Restore(docs, Saves.List(docs).First(x => x.Name == "Empty"), first);
            var head = Points("Empty").Single(p => p.Note == SaveCopies.BeforeRestore).Path;
            for (var i = 0; i < 4; i++) e = SaveCopies.Restore(docs, e, first);
            check(File.Exists(head) && Holds(head, newest), "lose: an empty folder in a save does not hide which zip holds its newest play");

            // names that leave the save: refused, nothing written outside, no save half made
            var evil = Path.Combine(docs, "evil.zip");
            var saves = Saves.List(docs).Select(x => x.Name).Order().ToList();
            foreach (var bad in new[] { "Evil.sims3/../../../escape.txt", "Evil.sims3/C:/escape.txt" })
            {
                File.Delete(evil);
                using (var z = ZipFile.Open(evil, ZipArchiveMode.Create))
                {
                    foreach (var f in Directory.GetFiles(s.Dir)) z.CreateEntryFromFile(f, "Evil.sims3/" + Path.GetFileName(f));
                    using var w = new StreamWriter(z.CreateEntry(bad).Open());
                    w.Write("out");
                }
                check(Throws<SetupException>(() => SaveBackups.Import(docs, evil)) && !File.Exists(Path.Combine(Path.GetDirectoryName(docs)!, "escape.txt"))
                      && !File.Exists(Path.Combine(docs, "escape.txt")) && Saves.List(docs).Select(x => x.Name).Order().SequenceEqual(saves)
                      && !Directory.Exists(Path.Combine(docs, "Saves", ".apex-work")),
                    $"lose: a zip whose name {bad} leaves the save is refused, and nothing is written");
            }

            // a damaged newest zip: not offered, not counted as a backup, and restoring it changes nothing
            var d = Saves.List(docs).First(x => x.Name == "Swap");
            var cut = Saves.Backup(d, docs, SaveBackups.AutoClose);
            var whole = Point(cut);
            using (var f = File.OpenWrite(cut)) f.SetLength(f.Length / 2);
            var was = Snap(d.Dir);
            var markBad = Throws<SetupException>(() => SaveBackups.Mark(whole, "name", true));
            check(!Points("Swap").Any(p => p.Path == cut) && Throws<SetupException>(() => SaveCopies.Restore(docs, d, whole)) && Same(was, Snap(d.Dir)) && markBad && Points("Swap").Length > 0,
                "lose: a damaged zip is not offered, restoring or naming it is told and changes nothing, and the good ones stay");
            File.Delete(cut);

            // no Recycle Bin when a restore is done: the save is restored, the one it replaced stays aside and in its zip, and
            // the start-up recovery leaves it until the Recycle Bin takes it
            var recycle = SaveCopies.Recycle;
            SaveCopies.Recycle = _ => throw new SetupException("Windows couldn't move the file to the Recycle Bin.");
            var n = Saves.List(docs).First(x => x.Name == "Swap");
            File.AppendAllText(Path.Combine(n.Dir, "TravelDB.package"), "more play");
            var now = Hashes(n.Dir);
            var back = SaveCopies.Restore(docs, n, older);
            var left = Directory.GetDirectories(Path.Combine(docs, "Saves", ".apex-work"), "Swap.sims3.old-*");
            var recovered = SaveCopies.Recover(docs);
            var zipNow = Points("Swap").Where(p => p.Note == SaveCopies.BeforeRestore).OrderBy(p => p.Made).Last().Path;
            SaveCopies.Recycle = recycle;
            check(Hashes(back.Dir).Count == Files(older.Path).Count && left.Length == 1 && Directory.Exists(left[0]) && !recovered && Holds(zipNow, now),
                "lose: with no Recycle Bin the save replaced by a restore is kept aside and in its zip, never deleted");
            check(SaveCopies.Recover(docs) && !Directory.Exists(Path.Combine(docs, "Saves", ".apex-work")), "lose: once the Recycle Bin takes it the leftover goes there");

            // many saves past the space limit: each keeps its newest copy, and it still opens
            var many = Enumerable.Range(0, 25).Select(i => Make(docs, $"Many {i:00}")).ToList();
            foreach (var m in many) { Saves.Backup(m, docs, SaveBackups.AutoDay); Saves.Backup(m, docs, SaveBackups.AutoDay); }
            foreach (var m in many) SaveCopies.Thin(docs, m, limit: 1);
            var each = many.All(m => Points(m.Name) is [var only] && SaveBackups.IsOwn(only));
            foreach (var m in many) SaveBackups.Verify(Points(m.Name)[0]);
            check(each, "lose: past the space limit every save keeps its newest copy, which still opens");
        }
        finally
        {
            Fs.RetryDelay = wait;
            SaveCopies.FailPoint = _ => { };
            File.Delete(choices);
        }
    }
}

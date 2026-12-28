// More attempts to lose or corrupt a save or a backup: the power going at every step of a clean (the disk as it was then,
// put right at the next start), a clean whose putting back is blocked, a restore over a save another program holds, a
// zip with two files of one name, files marked read-only, names that differ only in case, and an experience renamed by case.
using System.IO.Compression;
using ApexSetup;

static partial class SavesTests
{
    static void LoseMore(Action<bool, string> check, string docs)
    {
        var choices = Path.Combine(Paths.Data, "backups.json");
        File.Delete(choices);
        var wait = Fs.RetryDelay;
        Fs.RetryDelay = TimeSpan.Zero;
        const CleanParts parts = CleanParts.Portraits | CleanParts.Thumbnails | CleanParts.RepeatedMemories | CleanParts.Generated;
        // what must never change in a clean: the game's data, the files a clean does not touch
        string Kept(string dir) => string.Join(",", Resources(dir, k => k is SaveKind.Game or SaveKind.LotTexture).OrderBy(x => x.Key).Select(x => x.Key + x.Value))
            + string.Join(",", new[] { "Meta.data", "1a5tf1l3.dat", "Town_0x00000000ExportDB.package" }.Select(f => Sha(Path.Combine(dir, f))));
        bool Holds(string zip, Dictionary<string, string> files)
        {
            using var z = ZipFile.OpenRead(zip);
            var e = z.Entries.Where(x => !x.FullName.EndsWith('/') && x.Name != SaveBackups.ModsName).ToList();
            return e.Count == files.Count && e.All(x => { using var s = x.Open(); return files.GetValueOrDefault(x.Name) == Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(s)); });
        }
        // a save's files, without the copy an antivirus makes of one for a moment (NAME.APEX-OLD.tmp), as Snap does
        string[] Files(string dir) => Directory.GetFiles(dir).Where(f => !f.EndsWith(".tmp", StringComparison.OrdinalIgnoreCase)).ToArray();
        bool Left(string dir) => Files(dir).Any(f => Path.GetFileName(f).Contains(".apex-", StringComparison.OrdinalIgnoreCase));
        Dictionary<string, string> Hashes(string dir) => Files(dir).ToDictionary(f => Path.GetFileName(f), f => Sha(f));
        void CopyTree(string from, string to)
        {
            Directory.CreateDirectory(to);
            foreach (var f in Directory.GetFiles(from, "*", SearchOption.AllDirectories).Where(f => !f.EndsWith(".tmp", StringComparison.OrdinalIgnoreCase)))
            {
                var t = Path.Combine(to, Path.GetRelativePath(from, f));
                Directory.CreateDirectory(Path.GetDirectoryName(t)!);
                File.Copy(f, t, true);
            }
        }
        try
        {
            // the power goes at each step of a clean: the disk as it was at that moment, then the next start. The save opens
            // with its game data whole, nothing of the clean is left in it, and once the zip was made it holds the save as it was
            var backups = Saves.BackupDir(docs);
            var crashes = true;
            var steps = 0;
            for (var k = 1; ; k++)
            {
                var s = Make(docs, $"Power {k:00}");
                var was = Hashes(s.Dir);
                var game = Kept(s.Dir);
                var disk = Path.Combine(Path.GetDirectoryName(docs)!, "disk-" + k);
                var hits = 0;
                SaveClean.FailPoint = p =>
                {
                    if (++hits != k) return;
                    CopyTree(s.Dir, Path.Combine(disk, "save"));
                    if (Directory.Exists(backups)) CopyTree(backups, Path.Combine(disk, "backups"));
                    throw new OperationCanceledException("the power went");
                };
                var plan = SaveClean.Plan(docs, s, parts);
                var cut = Throws<OperationCanceledException>(() => SaveClean.Run(plan));
                SaveClean.FailPoint = _ => { };
                if (!cut) { steps = k - 1; break; }
                // (the disk as the power cut left it)
                Directory.Delete(s.Dir, true);
                CopyTree(Path.Combine(disk, "save"), s.Dir);
                if (Directory.Exists(Path.Combine(disk, "backups"))) CopyTree(Path.Combine(disk, "backups"), backups);
                Directory.Delete(disk, true);
                var zip = SaveCopies.Zips(docs, n => n == s.Name).Select(z => z.Point).FirstOrDefault(p => p.Note == SaveCopies.BeforeClean);
                var ok = SaveCopies.Recover(docs) && !Left(s.Dir) && Hashes(s.Dir).Count == was.Count && Kept(s.Dir) == game
                         && zip is not null && Holds(zip.Path, was);
                // (and a clean after it goes through; an original an antivirus held a moment is cleared at the next start)
                var again = SaveClean.Plan(docs, Saves.List(docs).First(x => x.Name == s.Name), parts);
                ok &= !again.CanRun || SaveClean.Run(again) is { } r && Kept(s.Dir) == game && Files(s.Dir).Count(f => !f.EndsWith(".apex-old")) == was.Count;
                if (!ok) check(false, $"lose: a clean cut short at step {k} is put right at the next start");
                crashes &= ok;
            }
            check(crashes && steps >= 10, $"lose: a clean cut short by a power cut at any of its {steps} steps leaves a save that opens, its game data whole, and the zip of it as it was");

            // the swap fails and the file in place is held by another program, so the original can't go back: the player is
            // told where the save as it was is, that zip stays, and at the next start the save is whole
            {
                var s = Make(docs, "Held");
                var was = Hashes(s.Dir);
                var game = Kept(s.Dir);
                FileStream? held = null;
                SaveClean.FailPoint = p =>
                {
                    if (p != "swap" || held is not null) return;
                    held = new FileStream(Directory.GetFiles(s.Dir).First(f => File.Exists(f + ".apex-old")), FileMode.Open, FileAccess.Read, FileShare.None);
                    throw new IOException("stop at swap");
                };
                string? said = null;
                try { SaveClean.Run(SaveClean.Plan(docs, s, parts)); } catch (SetupException e) { said = string.Format(e.Key, e.Args); }
                SaveClean.FailPoint = _ => { };
                held?.Dispose();
                var zip = SaveCopies.Zips(docs, n => n == "Held").Select(z => z.Point).SingleOrDefault(p => p.Note == SaveCopies.BeforeClean);
                check(said is not null && zip is not null && said.Contains(zip.Path) && Holds(zip.Path, was),
                    "lose: a clean that can't put a file back says where the save as it was is, and that zip stays");
                check(SaveCopies.Recover(docs) && !Left(s.Dir) && Hashes(s.Dir).Count == was.Count && Kept(s.Dir) == game && File.Exists(zip!.Path),
                    "lose: at the next start that save opens with its game data whole");
            }

            // files marked read-only: the clean goes through, and Undo brings every file back
            {
                var s = Make(docs, "Read only");
                var was = Snap(s.Dir);
                foreach (var f in Directory.GetFiles(s.Dir)) File.SetAttributes(f, FileAttributes.ReadOnly);
                var r = SaveClean.Run(SaveClean.Plan(docs, s, parts));
                SaveCopies.Recover(docs);
                var clean = !Left(s.Dir) && r.After < r.Before;
                SaveClean.Undo(docs, r);
                var back = Snap(s.Dir);
                check(clean && was.All(x => back.GetValueOrDefault(x.Key) == x.Value) && back.Count == was.Count,
                    "lose: a save whose files are read-only is cleaned, nothing is left behind, and Undo brings it back as it was");
            }

            // a restore while another program holds a file of the save: the save stays as it was, nothing new is left, and
            // the player is told
            {
                var s = Make(docs, "Busy");
                var own = Saves.Backup(s, docs);
                File.AppendAllText(Path.Combine(s.Dir, "TravelDB.package"), "played");
                var was = Snap(s.Dir);
                var zips = Snap(backups);
                var from = SaveCopies.Zips(docs, n => n == "Busy").Single(z => z.Point.Path == own).Point;
                var told = false;
                using (new FileStream(Path.Combine(s.Dir, "TravelDB.package"), FileMode.Open, FileAccess.Read, FileShare.Read))
                    try { SaveCopies.Restore(docs, s, from); } catch (Exception e) when (e is SetupException or IOException) { told = true; }
                check(told && Same(was, Snap(s.Dir)) && Same(zips, Snap(backups)) && !Directory.Exists(Path.Combine(docs, "Saves", ".apex-work")),
                    "lose: a restore over a save another program holds leaves the save and its backups as they were, and says so");
            }

            // a zip with two files whose names differ only in case: refused whole, the save as it was
            {
                var s = Saves.List(docs).First(x => x.Name == "Busy");
                var was = Snap(s.Dir);
                var twin = Path.Combine(backups, "Busy " + Saves.Stamp(DateTime.Now.AddMinutes(-30)) + ".zip");
                using (var z = ZipFile.Open(twin, ZipArchiveMode.Create))
                {
                    foreach (var f in Files(s.Dir)) z.CreateEntryFromFile(f, "Busy.sims3/" + Path.GetFileName(f));
                    z.CreateEntryFromFile(Path.Combine(s.Dir, "Meta.data"), "Busy.sims3/META.DATA");
                }
                var p = SaveCopies.Zips(docs, n => n == "Busy").Single(z => z.Point.Path == twin).Point;
                var refused = false;
                try { SaveCopies.Restore(docs, s, p); } catch (Exception e) when (e is SetupException or IOException) { refused = true; }
                check(refused && Same(was, Snap(s.Dir)) && !Directory.Exists(Path.Combine(docs, "Saves", ".apex-work")),
                    "lose: a zip with two files of one name is refused, and the save stays as it was");
                File.Delete(twin);
            }

            // names that differ only in case: an import, a duplicate and a save brought back never take a save's place
            {
                var s = Make(docs, "Case");
                var was = Snap(s.Dir);
                var zip = Path.Combine(Path.GetDirectoryName(docs)!, "case.zip");
                using (var z = ZipFile.Open(zip, ZipArchiveMode.Create))
                    foreach (var f in Files(s.Dir)) z.CreateEntryFromFile(f, "CASE.sims3/" + Path.GetFileName(f));
                var a = SaveBackups.Import(docs, zip);
                var refused = Throws<SetupException>(() => SaveCopies.Duplicate(docs, s, "case")) && Throws<SetupException>(() => SaveCopies.Rename(docs, a, "cASE"));
                var d = SaveCopies.Duplicate(docs, s);
                check(!a.Name.Equals("Case", StringComparison.OrdinalIgnoreCase) && refused && !d.Name.Equals("Case", StringComparison.OrdinalIgnoreCase) && Same(was, Snap(s.Dir))
                      && Saves.List(docs).Count(x => x.Name.StartsWith("Case", StringComparison.OrdinalIgnoreCase) || x.Name.StartsWith("CASE", StringComparison.Ordinal)) == 3,
                    "lose: a save whose name differs only in case is imported or duplicated under a free name, and never takes the save's place");
            }

            // a save kept out of the game, with no backups yet: one imported or opened beside it under its name would share its
            // backups, stars and mods' data, so it takes a free name
            {
                var away = SaveCopies.Store(docs, Make(docs, "Away"));
                var was = Snap(away.Dir);
                var zip = Path.Combine(Path.GetDirectoryName(docs)!, "away.zip");
                using (var z = ZipFile.Open(zip, ZipArchiveMode.Create))
                    foreach (var f in Files(away.Dir)) z.CreateEntryFromFile(f, "Away.sims3/" + Path.GetFileName(f));
                var a = SaveBackups.Import(docs, zip);
                var b = SaveCopies.RestoreAs(docs, away, SaveCopies.Timeline(docs, away).Last());
                check(!a.Name.Equals("Away", StringComparison.OrdinalIgnoreCase) && !b.Name.Equals("Away", StringComparison.OrdinalIgnoreCase) && a.Name != b.Name && Same(was, Snap(away.Dir)),
                    "lose: a save imported or opened beside one kept out of the game takes a free name, never the kept one's");
            }

            // an experience follows a rename that changes only the letters' case
            {
                // (one choice changed keeps the ones made meanwhile, and tells the screen to draw them)
                SaveExperiences.Set("Lumen", new SaveExperience { Game = new() { ["enableaging"] = "0" } });
                var written = SaveExperiences.Written;
                Thread.Sleep(20);
                SaveExperiences.Change("Lumen", x => x.ModProfile = "Story");
                check(SaveExperiences.Of("Lumen") is { ModProfile: "Story", Off: false } own && own.Game["enableaging"] == "0" && SaveExperiences.Written > written,
                    "experience: a profile chosen for a save keeps its own game options, and the change is seen");
                SaveExperiences.Set("Lumen", new SaveExperience { ModProfile = "Story" });
                SaveExperiences.Renamed("Lumen", "LUMEN");
                var once = SaveExperiences.Of("LUMEN").ModProfile == "Story";
                SaveExperiences.Renamed("LUMEN", "Lumen");
                check(once && SaveExperiences.Of("Lumen").ModProfile == "Story", "lose: a save renamed by its letters' case keeps its experience");
                SaveExperiences.Set("Lumen", new SaveExperience());
            }

            // deleting a save the Recycle Bin refuses: nothing goes, and the player is told
            {
                var s = Make(docs, "Keep me");
                var was = Snap(s.Dir);
                SaveExperiences.Set("Keep me", new SaveExperience { ModProfile = "Mine" });
                var recycle = SaveCopies.Recycle;
                SaveCopies.Recycle = _ => throw new SetupException("Windows couldn't move the file to the Recycle Bin.");
                var told = Throws<SetupException>(() => SaveCopies.Delete(s));
                SaveCopies.Recycle = recycle;
                check(told && Same(was, Snap(s.Dir)) && SaveExperiences.Of("Keep me").ModProfile == "Mine",
                    "lose: a delete the Recycle Bin refuses keeps the save and its experience, and says so");
                SaveExperiences.Set("Keep me", new SaveExperience());
            }
        }
        finally
        {
            Fs.RetryDelay = wait;
            SaveClean.FailPoint = SaveCopies.FailPoint = _ => { };
            File.Delete(choices);
        }
    }
}

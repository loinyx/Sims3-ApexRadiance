using System.IO.Compression;
using System.Text;
using ApexSetup;

// Adding files: each kind to its own place, what is already there (identical, another version, inside a merge), archives as
// untrusted input (nested, a bomb, a false name, programs), the temporary files gone, Undo, and worlds and world sets.
static class ModAddTests
{
    const uint Xml = 0x0333406C, Export = 0x05ED1226, Lot = 0x04F66BCC, Family = 0x062853A8, S3sa = 0x073FAA07, Names = 0x0166038C;

    public static void Run(Action<bool, string> check)
    {
        var root = Path.Combine(Path.GetTempPath(), "apex-addtest-" + Guid.NewGuid().ToString("N"));
        var oldLocal = Paths.LocalAppData;
        var oldRecycle = ModMerge.Recycle;
        var oldMax = ModAdd.MaxBytes;
        var oldExtractors = ModConflicts.Extractors;
        try
        {
            Paths.LocalAppData = Path.Combine(root, "Local");
            ModNotes.Reload();
            var recycled = Path.Combine(root, "Recycle");
            Directory.CreateDirectory(recycled);
            ModMerge.Recycle = p => File.Move(p, Path.Combine(recycled, Path.GetFileName(p) + "." + Guid.NewGuid().ToString("N")));
            var docs = Path.Combine(root, "Docs");
            var mods = Path.Combine(docs, "Mods");
            var bin = Path.Combine(root, "Game", "Game", "Bin");
            Directory.CreateDirectory(bin);
            var game = new Game(Path.Combine(root, "Game"), bin, "TS3W.exe", Edition.Steam, "1.67.2");
            Directory.CreateDirectory(Path.Combine(mods, "Packages"));
            File.WriteAllText(Path.Combine(mods, "Resource.cfg"), "Priority 500\nPackedFile Packages/*.package\nPackedFile Packages/*/*.package\n");
            var drop = Path.Combine(root, "drop");
            List<ModFile> list() => Mods.List(game, docs, kinds: false);
            string Put(string name, byte[] data) { var p = Path.Combine(drop, name); Directory.CreateDirectory(Path.GetDirectoryName(p)!); File.WriteAllBytes(p, data); return p; }
            string Zip(string name, params (string Entry, byte[] Data)[] files)
            {
                Directory.CreateDirectory(drop);
                var p = Path.Combine(drop, name);
                using var z = ZipFile.Open(p, ZipArchiveMode.Create);
                foreach (var (entry, data) in files) using (var s = z.CreateEntry(entry).Open()) s.Write(data);
                return p;
            }
            ModAdd Open(params string[] paths) => ModAdd.Open(game, docs, "Packages", paths, list());
            List<AddItem> AddAll(params string[] paths)
            {
                using var add = Open(paths);
                foreach (var i in add.Items.Where(i => i.Ok && i.Add && i.Place != AddPlace.Worlds)) add.Add(i);
                return add.Items;
            }
            int Temps() => Directory.GetDirectories(Path.GetTempPath(), "apex-add-*").Length + Directory.GetDirectories(Path.GetTempPath(), "modscan-*").Length;
            var temps = Temps();
            static string Text(string path) => Encoding.ASCII.GetString(File.ReadAllBytes(path));

            // each kind to its own place
            var sim = Pkg((0x025ED6F4, 1, "sim"));
            var lot = Pkg((Export, 1, "x"), (Lot, 1, "lot"));
            var items = AddAll(Put("a.package", Pkg((Xml, 1, "a one"))), Put("Anna.sim", sim), Put("House.package", lot),
                Put("Smiths.package", Pkg((Export, 1, "x"), (Family, 1, "fam"))), Put("Town.world", Pkg((Export, 1, "x"), (Export, 2, "x"), (Lot, 1, "l"))));
            AddItem Of(string name) => items.Single(i => i.Name == name);
            check(Of("a.package").Added == Path.Combine(mods, "Packages", "a.package") && Of("Anna.sim").Added == Path.Combine(docs, "SavedSims", "Anna.sim")
                && Of("House.package") is { Household: false } h && h.Added == Path.Combine(docs, "Library", "House.package")
                && Of("Smiths.package") is { Household: true } s3 && s3.Added == Path.Combine(docs, "Library", "Smiths.package")
                && Of("Town.world") is { Place: AddPlace.Worlds, Add: true, Added: null },
                "add: a mod to Mods, a Sim to SavedSims, a lot and a family to Library, a world to InstalledWorlds");
            check(!ModAdd.IsLibrary(Dbpf.Index(Put("bundle.package", Pkg((Export, 1, "x"), (Export, 2, "x"), (Lot, 1, "l"), (Lot, 2, "l")))))
                && !ModAdd.IsLibrary(Dbpf.Index(Put("script.package", Pkg((Export, 1, "x"), (Lot, 1, "l"), (S3sa, 1, "s")))))
                && !ModAdd.IsLibrary(Dbpf.Index(Put("plain.package", Pkg((Lot, 1, "l"))))),
                "add: a package that bundles exports, a script or a lot's data alone is a mod, not a Library item");
            check(!Directory.EnumerateFiles(docs, "*.apex-part", SearchOption.AllDirectories).Any(), "add: no temporary copy is left beside the files");

            // an identical file is told and unticked; a Sim of the same name with other bytes is kept beside the old one
            var sameSim = AddAll(Put("Anna.sim", sim)).Single();
            var otherSim = AddAll(Put("Anna.sim", Pkg((0x025ED6F4, 1, "sim two")))).Single();
            check(sameSim is { SameAs: "Anna.sim", Add: false, Added: null } && otherSim is { Other: not null, CanReplace: true, Replace: false }
                && otherSim.Added == Path.Combine(docs, "SavedSims", "Anna (2).sim") && Text(Path.Combine(docs, "SavedSims", "Anna.sim")).Contains("sim"),
                "add: the same Sim is not added twice, another of its name gets \" (2)\"");

            // another version of a mod, in another folder and turned off: replaced where it is, its notes kept, the old one recycled
            Directory.CreateDirectory(Path.Combine(mods, "Packages", "Home"));
            File.Move(Path.Combine(mods, "Packages", "a.package"), Path.Combine(mods, "Packages", "Home", "a.package"));
            var rel = Path.Combine("Mods", "Packages", "Home", "a.package");
            ModNotes.SetNotes(rel, "mine");
            Mods.SetEnabled(list().Single(m => m.Rel == rel), false, docs);
            var offPath = list().Single(m => m.Rel == rel).Path;
            var update = AddAll(Put("a.package", Pkg((Xml, 1, "a two")))).Single();
            check(update is { CanReplace: true, Replace: true, OtherMod.Enabled: false } && update.Added == offPath && update.Replaced == offPath && Text(offPath).Contains("a two")
                && Directory.GetFiles(recycled).Any(f => Text(f).Contains("a one")) && ModNotes.Get(rel)?.Notes == "mine" && list().Count(m => m.Name == "a.package") == 1,
                "add: another version takes the old one's place, on or off as it was, the old one goes to the Recycle Bin");
            // the same name with nothing in common (the list of names is not content): kept beside it unless asked
            var other = AddAll(Put("a.package", Pkg((Xml, 77, "another mod"), (Names, 0, "n")))).Single();
            check(other is { CanReplace: true, Replace: false, Replaced: null } && other.Added == Path.Combine(mods, "Packages", "a.package") && Text(offPath).Contains("a two"),
                "add: a different mod of the same name is added beside the old one");
            // a replace that can't recycle the old one changes nothing
            var keep = ModMerge.Recycle;
            ModMerge.Recycle = _ => throw new SetupException("Windows couldn't move the file to the Recycle Bin.");
            var was = File.ReadAllBytes(other.Added!);
            using (var add = Open(Put("a.package", Pkg((Xml, 77, "third")))))
            {
                var threw = false;
                try { add.Items[0].Replace = true; add.Add(add.Items[0]); } catch (SetupException) { threw = true; }
                check(threw && add.Items[0].Added is null && File.ReadAllBytes(other.Added!).SequenceEqual(was) && Directory.GetFiles(Path.Combine(mods, "Packages")).Length == 1,
                    "add: an old version that can't go to the Recycle Bin stays, and nothing is left");
            }
            ModMerge.Recycle = keep;
            // a file that changed since it was shown is not added
            var moving = Put("moving.package", Pkg((Xml, 5, "before")));
            using (var add = Open(moving))
            {
                File.WriteAllBytes(moving, Pkg((Xml, 5, "after!")));
                var threw = false;
                try { add.Add(add.Items[0]); } catch (SetupException) { threw = true; }
                check(threw && !File.Exists(Path.Combine(mods, "Packages", "moving.package")) && Directory.GetFiles(Path.Combine(mods, "Packages")).Length == 1, "add: a file that changed since it was shown is refused");
            }

            // no framework yet: the standard Resource.cfg goes in with the first mod, so the game loads it (a Sim needs none)
            var bare = Path.Combine(root, "Bare");
            using (var add = ModAdd.Open(game, bare, "Packages", [Put("Solo.sim", sim), Put("solo.package", Pkg((Xml, 90, "solo")))], []))
            {
                add.Add(add.Items[0]);
                var none = !Directory.Exists(Path.Combine(bare, "Mods"));
                add.Add(add.Items[1]);
                check(none && ModLibrary.LoadedBy(bare) is { } by && by(Path.GetRelativePath(Path.Combine(bare, "Mods"), add.Items[1].Added!)), "add: the first mod of a game without Resource.cfg brings it, and the game loads that mod");
            }

            // a copy that is on in a subfolder and one that is off where the new one goes: the one the game loads is replaced
            Directory.CreateDirectory(Path.Combine(mods, "Packages", "Sub"));
            Directory.CreateDirectory(Path.Combine(Mods.Disabled(docs), "Packages"));
            var dupOn = Path.Combine(mods, "Packages", "Sub", "dup.package");
            var dupOff = Path.Combine(Mods.Disabled(docs), "Packages", "dup.package");
            File.WriteAllBytes(dupOn, Pkg((Xml, 91, "one")));
            File.WriteAllBytes(dupOff, Pkg((Xml, 91, "two")));
            // (whatever order the list is in)
            foreach (var order in new[] { list(), list().AsEnumerable().Reverse().ToList() })
                using (var add = ModAdd.Open(game, docs, "Packages", [Put("dup.package", Pkg((Xml, 91, "three"))), Put("copy.package", Pkg((Xml, 91, "two")))], order))
                    check(add.Items[0].Other == dupOn && add.Items[0].OtherMod!.Enabled && add.Items[1] is { SameAs: "dup.package", OtherMod.Enabled: false }, "add: of two copies, the one that is on is replaced; the same file turned off is told so");
            File.Delete(dupOn);
            File.Delete(dupOff);
            Directory.Delete(Path.Combine(mods, "Packages", "Sub"));

            // Undo: the file added goes to the Recycle Bin, one changed since stays
            var two = AddAll(Put("u1.package", Pkg((Xml, 21, "u1"))), Put("u2.package", Pkg((Xml, 22, "u2"))));
            File.AppendAllText(two[1].Added!, "edited");
            ModAdd.Undo(two);
            check(!File.Exists(two[0].Added) && File.Exists(two[1].Added), "add: Undo takes back what was added and leaves a file changed since");
            File.Delete(two[1].Added!);

            // inside a merge: the same bytes are told, another version is told and added
            File.WriteAllBytes(Path.Combine(mods, "Packages", "m1.package"), Pkg((Xml, 31, "m one")));
            File.WriteAllBytes(Path.Combine(mods, "Packages", "m2.package"), Pkg((Xml, 32, "m two")));
            ModMerge.Run(ModMerge.Plan(docs, list().Where(m => m.Name is "m1.package" or "m2.package").ToList(), "Both", "Packages", false), null, default);
            using (var add = Open(Put("m1.package", Pkg((Xml, 31, "m one"))), Put("m2.package", Pkg((Xml, 32, "m two b"))), Put("Both.package", Pkg((Xml, 31, "fake")))))
            {
                check(add.Items[0] is { SameAs: "Both", SameInMerge: true, Add: false } && add.Items[1] is { OtherMerge: "Both", Add: false, Other: null }
                    && add.Items[2] is { Other: not null, CanReplace: false },
                    "add: a file already in a merge is told, another version of it is told and left unticked, and the merge itself is never replaced");
                var threw = false;
                try { add.Add(add.Items[0]); } catch (InvalidOperationException) { threw = true; }
                check(threw && add.Items[0].Added is null, "add: a file already there is never added a second time");
            }

            // a renamed update: the installed mod of the same name without its version, sharing resources, is replaced
            File.WriteAllBytes(Path.Combine(mods, "Packages", "Fancy_Mod.package"), Pkg((Xml, 501, "fancy one")));
            var renamed = AddAll(Put("Fancy_Mod_v2.package", Pkg((Xml, 501, "fancy two")))).Single();
            check(renamed is { CanReplace: true, Replace: true } && renamed.Added == Path.Combine(mods, "Packages", "Fancy_Mod.package") && Text(renamed.Added).Contains("fancy two")
                && !File.Exists(Path.Combine(mods, "Packages", "Fancy_Mod_v2.package")), "add: a renamed update of an installed mod replaces it");
            // a mod installed twice: replacing it replaces every copy that is on
            foreach (var d in new[] { "T1", "T2" }) { Directory.CreateDirectory(Path.Combine(mods, "Packages", d)); File.WriteAllBytes(Path.Combine(mods, "Packages", d, "twice.package"), Pkg((Xml, 511, "old"))); }
            var twice = AddAll(Put("twice.package", Pkg((Xml, 511, "new")))).Single();
            check(twice is { Replace: true, Copies.Count: 1 } && list().Where(m => m.Name == "twice.package").ToList() is [{ } left] && Text(left.Path).Contains("new"),
                "add: a mod installed twice is replaced in both places, one copy left");
            // another creator's file of the same name in another folder is not a copy: it stays
            foreach (var d in new[] { "T1", "T2" }) Directory.CreateDirectory(Path.Combine(mods, "Packages", d));
            File.WriteAllBytes(Path.Combine(mods, "Packages", "T1", "duo.package"), Pkg((Xml, 521, "duo old")));
            File.WriteAllBytes(Path.Combine(mods, "Packages", "T2", "duo.package"), Pkg((Xml, 522, "someone else")));
            var duo = AddAll(Put("duo.package", Pkg((Xml, 521, "duo new")))).Single();
            check(duo is { Copies.Count: 0, Other: { } duoOther } && duoOther.Contains(@"T1\") && Text(Path.Combine(mods, "Packages", "T2", "duo.package")).Contains("someone else"),
                "add: a file of the same name that shares nothing with the mod is never replaced as a copy of it");
            foreach (var f in Directory.GetFiles(Path.Combine(mods, "Packages"), "duo*.package", SearchOption.AllDirectories)) File.Delete(f);
            // kept both beside a version it shares resources with: the new one goes in turned off
            using (var add = Open(Put("twice.package", Pkg((Xml, 511, "newer")))))
            {
                add.Items[0].Replace = false;
                add.Add(add.Items[0]);
                check(add.Items[0] is { Shares: true } && add.Items[0].Added!.StartsWith(Mods.Disabled(docs)) && list().Count(m => m.Name.StartsWith("twice") && m.Enabled) == 1,
                    "add: Keep both of a version that shares resources adds it turned off");
            }
            // two files of one name in a drop: versions of one mod (shared resources) tick only the first, two mods both
            using (var add = Open(Zip("names.zip", ("a/Hair.package", Pkg((Xml, 521, "h1"))), ("b/Hair.package", Pkg((Xml, 521, "h2"))), ("c/Hair.package", Pkg((Xml, 522, "other"))))))
                check(add.Items is [{ Add: true }, { Add: false, OtherInList: true }, { Add: true, OtherInList: false }], "add: two versions of one mod in a drop tick the first, an unrelated file of that name is ticked too");
            // the same file twice counts only when both copies are on
            var dupA = list().Single(m => m.Name == "Fancy_Mod.package");
            File.Copy(dupA.Path, Path.Combine(mods, "Packages", "T1", "Fancy_Mod.package"));
            var withCopy = list();
            check(ModLibrary.Duplicates(withCopy).Count == 2 && ModLibrary.Duplicates(withCopy.Select(m => m.Name == "Fancy_Mod.package" && m.Rel.Contains("T1") ? m with { Enabled = false } : m).ToList()).Count == 0,
                "duplicates: a copy that is turned off is not counted");

            // archives: a nested one is opened, the next level is not; programs are named and never taken out, a readme passes over
            byte[] Nest(params (string, byte[])[] f) { var p = Zip(Guid.NewGuid().ToString("N") + ".tmp", f); var b = File.ReadAllBytes(p); File.Delete(p); return b; }
            var deep = Nest(("deep.package", Pkg((Xml, 41, "deep"))));
            using (var add = Open(Zip("pack.zip", ("readme.txt", [1]), ("pic.png", [1]), ("__MACOSX/._x.package", [1]), ("setup.exe", [1]), ("plug.asi", [1]), ("house.Sims3Pack", [1]),
                       ("sub/in.package", Pkg((Xml, 42, "in"))), ("sub/inner.zip", Nest(("two.package", Pkg((Xml, 43, "two"))), ("three.zip", deep))), ("..\\..\\out.sim", sim))))
            {
                string P(string n) => add.Items.SingleOrDefault(i => i.Name == n) is { } i ? i.Problem ?? "ok" : "gone";
                check(P("readme.txt") == "gone" && P("pic.png") == "gone" && P("._x.package") == "gone" && P("setup.exe").StartsWith("This is a program") && P("plug.asi").StartsWith("This is a program")
                    && P("house.Sims3Pack").StartsWith("The Sims3Pack can't be opened") && P("in.package") == "ok" && P("two.package") == "ok" && P("three.zip").Contains("too many others") && P("out.sim") == "ok"
                    && add.Items.Where(i => i.Ok).All(i => i.Archive == "pack.zip" && Path.GetFileName(Path.GetDirectoryName(i.File)!).StartsWith("apex-add-")),
                    "add: a zip in a zip is opened and no deeper, programs and the game's packs are told, the rest is passed over | " + string.Join(" | ", add.Items.Select(i => i.Name + "=" + (i.Problem ?? "ok"))));
            }
            // a Sims3Pack: its custom content comes out as packages named after their items, a store item's protected package
            // readable; a lot inside is told to go through the game's launcher, and the same pack in a zip is opened too
            var hair = Pkg((Xml, 71, "hair"), (0x73E93EEB, 72, "<?xml version=\"1.0\"?><manifest><PackageTitle>Long Wavy: Hair</PackageTitle></manifest>"));
            var store = Pkg((Xml, 73, "store chair"), (Xml, 74, "store chair 2"));
            var storeWas = (byte[])store.Clone();
            "DBPP"u8.CopyTo(store); Array.Fill(store, (byte)0x5A, 4, 92);
            var pack = Put("Set.Sims3Pack", Sims3PackOf("My Set", ("0xaa.package", "caspart", hair), ("0xbb.package", "object", store), ("0xcc.package", "lot", Pkg((Lot, 75, "lot"))), ("x.png", "unknown", [1, 2])));
            using (var add = Open(pack, Zip("packs.zip", ("in/Set.Sims3Pack", File.ReadAllBytes(pack)))))
            {
                string P(string n) => string.Join(",", add.Items.Where(i => i.Name == n).Select(i => i.Problem ?? (i.FromPack ? "pack" : "ok")));
                var chair = add.Items.First(i => i.Name == "My Set.package" && i.Ok);
                check(P("Long Wavy Hair.package") == "pack,pack" && P("My Set.package") == "pack,pack" && P("My Set").StartsWith("Lots, worlds and Sims")
                    && add.Items.Count(i => i.Ok) == 4 && add.Items.Where(i => i.Ok).All(i => i.Archive == "Set.Sims3Pack")
                    && File.ReadAllBytes(chair.File).AsSpan(96).SequenceEqual(storeWas.AsSpan(96)) && Dbpf.Index(chair.File).Count == 2,
                    "add: a Sims3Pack's custom content comes out as named packages, a protected one readable, its lot is told | " + string.Join(" | ", add.Items.Select(i => i.Name + "=" + (i.Problem ?? "ok"))));
            }

            // the same Sims3Pack the game's launcher already installed: its .dbc in DCCache holds every resource of the hair
            // (the manifest aside), so that row is told and left off; the chair is there only in part, and a half-written
            // .dbc.tmp the game never reads does not count
            var dcc = Path.Combine(docs, "DCCache");
            Directory.CreateDirectory(dcc);
            File.WriteAllBytes(Path.Combine(dcc, "dcdb0.dbc"), Pkg((Xml, 71, "hair"), (Xml, 73, "store chair"), (Xml, 99, "other")));
            File.WriteAllBytes(Path.Combine(dcc, "dcdb1.dbc.tmp"), Pkg((Xml, 74, "store chair 2")));
            using (var add = Open(pack))
            {
                var hairRow = add.Items.Single(i => i.Name == "Long Wavy Hair.package");
                var chairRow = add.Items.Single(i => i.Name == "My Set.package" && i.Ok);
                var refused = false;
                try { add.Add(hairRow); } catch (InvalidOperationException) { refused = true; }
                check(hairRow is { InStore: true, Add: false, SameAs: "DCCache" } && refused && !File.Exists(Path.Combine(mods, "Packages", "Long Wavy Hair.package"))
                      && chairRow is { InStore: false, Add: true, SameAs: null },
                    "add: a Sims3Pack item the game's launcher installed into DCCache is told and left off; one installed only in part is not");
            }
            using (var add = Open(Put("loose.package", Pkg((Xml, 99, "other")))))
                check(add.Items.Single() is { InStore: true, Add: false }, "add: a loose package whose resources DCCache already holds is left off too");
            using (var add = Open(Put("store fix.package", Pkg((Xml, 99, "other, fixed")))))
                check(add.Items.Single() is { InStore: false, Add: true, SameAs: null }, "add: a fix of a store item (its keys, other bytes) can be added");
            Directory.Delete(dcc, true);
            using (var add = Open(pack))
                check(add.Items.Where(i => i.Ok).All(i => !i.InStore), "add: with DCCache gone nothing is taken for installed by the game's launcher");

            // a crafted list: an offset that would wrap past the file's end is refused as a damaged Sims3Pack, alone; a title
            // that is one of Windows' own names gets a mark
            var wrap = Encoding.ASCII.GetBytes("<?xml version=\"1.0\"?><Sims3Package><DisplayName>x</DisplayName><PackagedFile><Name>a.package</Name><Length>8</Length><Offset>9223372036854775800</Offset><ContentType>object</ContentType></PackagedFile></Sims3Package>");
            var crafted = new byte[17 + wrap.Length + 8];
            BitConverter.GetBytes(7).CopyTo(crafted, 0); "TS3Pack"u8.ToArray().CopyTo(crafted, 4); BitConverter.GetBytes(wrap.Length).CopyTo(crafted, 13); wrap.CopyTo(crafted, 17);
            using (var add = Open(Put("Crafted.Sims3Pack", crafted), Put("fine.package", Pkg((Xml, 81, "fine")))))
                check(add.Items.Single(i => i.Name == "Crafted.Sims3Pack").Problem!.StartsWith("The Sims3Pack can't be opened") && add.Items.Single(i => i.Name == "fine.package").Ok
                      && Sims3Pack.FileName("con") == "con_" && Sims3Pack.FileName("Console") == "Console",
                    "add: a Sims3Pack whose offset would wrap past its end is told alone, the rest still added; Windows' own names get a mark");

            // what comes out of one archive is limited, nested ones together, and none of a refused archive goes in
            ModAdd.MaxBytes = 100_000;
            var big = new byte[90_000];
            using (var add = Open(Zip("bomb.zip", ("ok.package", Pkg((Xml, 51, "ok"))), ("a.zip", Nest(("big.package", big))), ("b.zip", Nest(("big.package", big))))))
                check(add.Items is [{ Name: "bomb.zip", Problem: { } p1 }] && p1.Contains("too big"), "add: an archive past the limit is refused whole | " + string.Join(" | ", add.Items.Select(i => i.Name + "=" + i.Problem)));
            ModAdd.MaxBytes = oldMax;
            // a tar or text under an archive's name, a cut zip, an empty one
            using (var add = Open(Put("text.zip", "hello there"u8.ToArray()), Put("fake.7z", new byte[1024]), Put("cut.zip", File.ReadAllBytes(Path.Combine(drop, "pack.zip"))[..200]), Zip("none.zip", ("readme.txt", [1])), Path.Combine(drop, "missing.package")))
                check(add.Items.Count == 5 && add.Items.Take(3).All(i => i.Problem!.StartsWith("The archive can't be opened")) && add.Items[3].Problem!.StartsWith("There is no mod") && add.Items[4].Problem == "The file could not be read.",
                    "add: an archive that is not one, a cut one, an empty one and a missing file are told | " + string.Join(" | ", add.Items.Select(i => i.Name + "=" + i.Problem)));
            ModConflicts.Extractors = () => [];
            using (var add = Open(Put("x.rar", [.. "Rar!"u8, 0x1A, 7, 0, 1, 2, 3])))
                check(add.Items.Single().Problem!.Contains("7-Zip"), "add: a rar with no extractor says what to install");
            ModConflicts.Extractors = oldExtractors;
            // one that looks damaged waits for the player's tick, and is added then; a size without its top bit is read as the game reads it
            var torn = Pkg((Xml, 301, "one"), (Xml, 302, "two"));
            var index = BitConverter.ToInt32(torn, 0x40) + 4;
            BitConverter.GetBytes(0x7FFFFFF0).CopyTo(torn, index + 16);
            var plain = Pkg((Xml, 303, "three"), (Xml, 304, "four"));
            foreach (var at in new[] { index + 20, index + 32 + 20 }) plain[at + 3] = 0;
            using (var add = Open(Put("torn.package", torn), Put("plainsize.package", plain)))
            {
                check(add.Items[0] is { Ok: true, Doubt: true, Add: false, Warning: not null } && add.Items[1] is { Ok: true, Doubt: false, Add: true } && Dbpf.Index(Put("plainsize.package", plain)).Count == 2,
                    "add: a package that looks damaged can be added by the player's choice; one with plain sizes is whole | " + string.Join(" | ", add.Items.Select(i => i.Name + "=" + i.Problem + i.Warning)));
                add.Add(add.Items[0]);
                check(File.ReadAllBytes(add.Items[0].Added!).SequenceEqual(torn), "add: ... and goes in as it is");
                File.Delete(add.Items[0].Added!);
            }
            // a real .7z, through Windows' tar.exe
            var tar = Path.Combine(Environment.SystemDirectory, "tar.exe");
            var seven = Path.Combine(drop, "real.7z");
            Put(@"src\from7z.package", Pkg((Xml, 61, "seven")));
            Put(@"src\run.exe", [1]);
            if (File.Exists(tar) && Tar(tar, "--format", "7zip", "-cf", seven, "-C", Path.Combine(drop, "src"), "from7z.package", "run.exe"))
            {
                var r = AddAll(seven);
                check(r.Single(i => i.Name == "from7z.package").Added == Path.Combine(mods, "Packages", "from7z.package") && r.Single(i => i.Name == "run.exe").Added is null,
                    "add: a .7z's package is added and its program is not");
            }
            else Console.WriteLine("skip add .7z: this tar.exe cannot write 7z");
            // a folder, and a name Windows keeps for a device (inside an archive: up to Windows 10 a file "con.zip" is the console)
            Put(@"folder\sub\f.package", Pkg((Xml, 71, "f")));
            Put(@"folder\notes.txt", [1]);
            using (var add = Open(Path.Combine(drop, "folder"), Zip("device.zip", ("con.package", Pkg((Xml, 72, "c"))))))
                check(add.Items is [{ Name: "f.package", Ok: true }, { Name: "con.package", Ok: false }], "add: a folder's mods are found at any depth, a device's name is refused");
            // canceled while reading
            var canceled = false;
            try { ModAdd.Open(game, docs, "Packages", [seven, Path.Combine(drop, "pack.zip")], list(), null, new CancellationToken(true)); } catch (OperationCanceledException) { canceled = true; }
            check(canceled && Temps() == temps, $"add: nothing temporary is left, canceled or not ({Temps()} of {temps})");

            // worlds: into Documents\...\InstalledWorlds, never over a file; one of a name in use gets " (2)"
            var worlds = ModAdd.WorldsDir(docs);
            var gameWorlds = ModAdd.GameWorldsDir(game);
            var town = Put("Town.world", Pkg((Export, 1, "x"), (Export, 2, "y")));
            using (var add = Open(town))
            {
                add.AddWorlds(add.Items);
                check(add.Items[0].Added == Path.Combine(worlds, "Town.world") && !Directory.Exists(gameWorlds), "add: a world goes to InstalledWorlds, not the game's folder");
            }
            using (var add = Open(town, Put(@"v2\Town.world", Pkg((Export, 1, "x"), (Export, 2, "other")))))
            {
                check(add.Items[0] is { SameAs: "Town.world", Add: false } && add.Items[1] is { Other: not null, CanReplace: false, Add: false }, "add: a world already there is told, and one of its name never replaces it");
                add.AddWorlds([add.Items[1]]);
                check(add.Items[1].Added == Path.Combine(worlds, "Town (2).world") && Directory.GetFiles(worlds).Length == 2, "add: a second world of the same name gets \" (2)\"");
            }
            Directory.CreateDirectory(gameWorlds);
            File.WriteAllBytes(Path.Combine(gameWorlds, "Bay.world"), Pkg((Export, 9, "game folder")));
            using (var add = Open(Put("Bay.world", Pkg((Export, 9, "mine")))))
            {
                add.AddWorlds(add.Items);
                check(add.Items[0] is { Other: not null } && add.Items[0].Added == Path.Combine(worlds, "Bay (2).world"), "add: a name in the game's Worlds folder counts as taken too");
            }

            // a world set: one archive with a *.worldset.json; every world under its own name, the set file beside them
            const string SetJson = """{ "main": "Isle.world", "parts": ["Isle_r00_00.world", "Isle_r01_00.world"] }""";
            byte[] W(string text) => Pkg((Export, 1, text), (Lot, 2, text));
            var setZip = Zip("isle.zip", ("Isle/Isle.worldset.json", Encoding.UTF8.GetBytes(SetJson)), ("Isle/Isle.world", W("main")), ("Isle/Isle_r00_00.world", W("r00")), ("Isle/Isle_r01_00.world", W("r01")));
            using (var add = Open(setZip))
            {
                var set = add.Items.Where(i => i.Set is not null).ToList();
                // (the player ticks one: the set goes whole)
                add.AddWorlds([set[1]]);
                check(set.Count == 3 && add.Items.Count == 3 && set.All(i => i.Added == Path.Combine(worlds, i.Name)) && File.ReadAllText(Path.Combine(worlds, "Isle.worldset.json")) == SetJson,
                    "add: a world set goes in whole, names unchanged, its .worldset.json beside it | " + string.Join(" | ", add.Items.Select(i => i.Name + "=" + (i.Problem ?? i.Added))));
            }
            using (var add = Open(setZip))
            {
                add.AddWorlds(add.Items);
                check(add.Items.All(i => i.SameAs is not null && i.Added == Path.Combine(worlds, i.Name)) && Directory.GetFiles(worlds).Length == 7, "add: a set already installed is told and left as it is");
            }
            var taken = Zip("cove.zip", ("Cove.worldset.json", Encoding.UTF8.GetBytes("{}")), ("Cove.world", W("cove")), ("Town.world", W("not the town")));
            using (var add = Open(taken))
            {
                var refused = add.Items.All(i => i.Problem is { } p && p.StartsWith("A world of this set is already installed") && !i.Add);
                add.AddWorlds(add.Items);
                check(refused && !File.Exists(Path.Combine(worlds, "Cove.world")) && !File.Exists(Path.Combine(worlds, "Cove.worldset.json")) && !File.Exists(Path.Combine(worlds, "Town (3).world")),
                    "add: a set with a name another world has is refused whole, never renamed");
            }
            using (var add = Open(Zip("reef.zip", ("Reef.worldset.json", Encoding.UTF8.GetBytes("{}")), ("Reef.world", W("reef")), ("Reef_r00_00.world", W("r")), ("Reef_r01_00.world", W("r1")))))
            {
                File.Delete(add.Items[2].File); // (a world of it can't be read when it is copied)
                var failed = false;
                try { add.AddWorlds(add.Items); } catch (Exception e) when (e is IOException or SetupException) { failed = true; }
                check(failed && !Directory.EnumerateFiles(worlds, "Reef*").Any() && add.Items.All(i => i.Added is null), "add: a set that fails halfway leaves none of it");
            }
            // an archive of worlds may pass the 2 GB other archives are held to (here the test limit)
            ModAdd.MaxBytes = 100_000;
            var letters = new Random(1);
            var noisy = new string(Enumerable.Range(0, 150_000).Select(_ => (char)('a' + letters.Next(26))).ToArray()); // (packs about 2:1, as a world does)
            using (var add = Open(Zip("big-world.zip", ("Big.world", Pkg((Export, 1, noisy))))))
                check(add.Items is [{ Name: "Big.world", Ok: true }], "add: an archive with a world is held to the free space, not the archive limit | " + string.Join(" | ", add.Items.Select(i => i.Name + "=" + i.Problem)));
            using (var add = Open(Zip("bomb-world.zip", ("Bomb.world", Pkg((Export, 1, Encoding.ASCII.GetString(new byte[150_000])))))))
                check(add.Items is [{ Name: "bomb-world.zip", Problem: { } p3 }] && p3.Contains("too big"), "add: an archive with a world that unpacks past 20 times its size is refused (a bomb)");
            using (var add = Open(Zip("big-mod.zip", ("Big.package", Pkg((Xml, 1, Encoding.ASCII.GetString(new byte[150_000])))))))
                check(add.Items is [{ Name: "big-mod.zip", Problem: { } p2 }] && p2.Contains("too big"), "add: an archive of mods past the limit is still refused");
            ModAdd.MaxBytes = oldMax;

            // an archive packed for a folder Resource.cfg reads at its own Priority keeps that place; the rest go where chosen
            var tiers = Path.Combine(root, "Tiers");
            var tierMods = Path.Combine(tiers, "Mods");
            Directory.CreateDirectory(Path.Combine(tierMods, "Packages", "Picked"));
            File.WriteAllText(Path.Combine(tierMods, "Resource.cfg"), "Priority 500\nPackedFile Packages/*.package\nPackedFile Packages/*/*.package\nPriority 1000\nPackedFile Overrides/*.package\nPackedFile Overrides/*/*.package\nPriority 2000\nPackedFile Custom/*/*.package\n");
            var tierZip = Zip("tiers.zip", ("Mods/Overrides/Fix.package", Pkg((Xml, 601, "fix"))), ("Overrides/A/B/Deep.package", Pkg((Xml, 602, "deep"))),
                ("Mods/Packages/Plain.package", Pkg((Xml, 603, "plain"))), ("Custom/Sub/Mine.package", Pkg((Xml, 604, "mine"))), ("Custom/Top.package", Pkg((Xml, 605, "top"))),
                ("Overrides/Disabled (Apex Launcher)/Odd.package", Pkg((Xml, 606, "odd"))), ("overrides/inner.zip", Nest(("Inner.package", Pkg((Xml, 607, "inner"))))), ("Loose.package", Pkg((Xml, 608, "loose"))));
            using (var add = ModAdd.Open(game, tiers, Path.Combine("Packages", "Picked"), [tierZip, Put("Given.package", Pkg((Xml, 609, "given")))], Mods.List(game, tiers, kinds: false)))
            {
                foreach (var i in add.Items.Where(i => i.Ok && i.Add)) add.Add(i);
                string? At(string name) => add.Items.Single(i => i.Name == name).Added is { } a ? Path.GetRelativePath(tierMods, a) : null;
                static string P(params string[] p) => Path.Combine(p);
                check(At("Fix.package") == P("Overrides", "Fix.package") && add.FolderOf(add.Items.Single(i => i.Name == "Fix.package")) == "Overrides",
                    "add tiers: a mod an archive packed in Overrides goes to Overrides, and its row says so | " + At("Fix.package"));
                check(At("Deep.package") == P("Overrides", "A", "Deep.package"), "add tiers: under a tier only as deep as Resource.cfg reads | " + At("Deep.package"));
                check(At("Plain.package") == P("Packages", "Picked", "Plain.package") && At("Loose.package") == P("Packages", "Picked", "Loose.package") && At("Given.package") == P("Packages", "Picked", "Given.package"),
                    "add tiers: a mod packed for the chosen folder's own tier, loose in the archive, or given alone goes to the folder chosen");
                check(At("Mine.package") == P("Custom", "Sub", "Mine.package") && At("Top.package") == P("Packages", "Picked", "Top.package"),
                    "add tiers: a player's own tier is kept where Resource.cfg reads it, never at a place it does not | " + At("Top.package"));
                check(At("Odd.package") == P("Overrides", "Odd.package"), "add tiers: a launcher folder name in the archive is not made under a tier | " + At("Odd.package"));
                check(At("Inner.package") == P("Overrides", "Inner.package"), "add tiers: a mod of an archive inside the archive keeps the tier the outer path names | " + At("Inner.package"));
                check(add.Items.Where(i => i.Added is not null).All(i => ModLibrary.LoadedBy(tiers)!(Path.GetRelativePath(tierMods, i.Added!))), "add tiers: every mod added is where the game loads it");
            }
            Put(@"tier7z\Overrides\Seven.package", Pkg((Xml, 611, "seven tier")));
            var tierSeven = Path.Combine(drop, "tier.7z");
            if (File.Exists(tar) && Tar(tar, "--format", "7zip", "-cf", tierSeven, "-C", Path.Combine(drop, "tier7z"), "Overrides/Seven.package"))
                using (var add = ModAdd.Open(game, tiers, "Packages", [tierSeven], Mods.List(game, tiers, kinds: false)))
                {
                    foreach (var i in add.Items.Where(i => i.Ok && i.Add)) add.Add(i);
                    check(add.Items is [{ Added: { } a7 }] && a7 == Path.Combine(tierMods, "Overrides", "Seven.package"), "add tiers: a .7z keeps its tier too");
                }
            else Console.WriteLine("skip add tiers .7z: this tar.exe cannot write 7z");
            using (var add = ModAdd.Open(game, bare, "Packages", [Zip("bare-tier.zip", ("Overrides/NoCfg.package", Pkg((Xml, 610, "nocfg"))))], Mods.List(game, bare, kinds: false)))
                check(add.Items is [{ Tier: null } one] && add.FolderOf(one) == "Packages", "add tiers: a folder Resource.cfg does not name is no tier");
            // a folder chosen that loads over the archive's tier keeps the mod; a higher tier still lifts it
            using (var add = ModAdd.Open(game, tiers, "Overrides", [Zip("lower-tier.zip", ("Mods/Packages/Low.package", Pkg((Xml, 612, "low"))), ("Custom/Sub/High.package", Pkg((Xml, 613, "high"))))], Mods.List(game, tiers, kinds: false)))
                check(add.FolderOf(add.Items.Single(i => i.Name == "Low.package")) == "Overrides" && add.FolderOf(add.Items.Single(i => i.Name == "High.package")) == Path.Combine("Custom", "Sub"),
                    "add tiers: a mod packed for a lower tier goes to the higher folder chosen, one packed for a higher tier goes there");
        }
        catch (Exception e) { check(false, "add threw: " + e); }
        finally
        {
            Paths.LocalAppData = oldLocal;
            ModMerge.Recycle = oldRecycle;
            ModAdd.MaxBytes = oldMax;
            ModConflicts.Extractors = oldExtractors;
            ModNotes.Reload();
            try { Directory.Delete(root, true); } catch (Exception) { }
        }
    }

    static bool Tar(string tar, params string[] args)
    {
        var psi = new System.Diagnostics.ProcessStartInfo(tar) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true };
        foreach (var a in args) psi.ArgumentList.Add(a);
        using var p = System.Diagnostics.Process.Start(psi)!;
        p.WaitForExit(60_000);
        return p.HasExited && p.ExitCode == 0;
    }

    // a Sims3Pack as the game exports one: "TS3Pack", its XML list, then the files one after another
    internal static byte[] Sims3PackOf(string title, params (string Name, string Type, byte[] Data)[] files)
    {
        var xml = new StringBuilder($"<?xml version=\"1.0\" encoding=\"utf-8\"?><Sims3Package Type=\"lot\"><DisplayName>{title}</DisplayName>");
        long at = 0;
        foreach (var f in files) { xml.Append($"<PackagedFile><Name>{f.Name}</Name><Length>{f.Data.Length}</Length><Offset>{at}</Offset><ContentType>{f.Type}</ContentType></PackagedFile>"); at += f.Data.Length; }
        var head = Encoding.UTF8.GetBytes(xml.Append("</Sims3Package>").ToString());
        using var ms = new MemoryStream();
        var w = new BinaryWriter(ms);
        w.Write(7); w.Write("TS3Pack"u8.ToArray()); w.Write((ushort)0x0101); w.Write(head.Length); w.Write(head);
        foreach (var f in files) w.Write(f.Data);
        return ms.ToArray();
    }

    // a small DBPF 2.0 package, as the game writes it (header, data, index with no constant fields)
    internal static byte[] Pkg(params (uint Type, ulong Instance, string Data)[] resources)
    {
        using var ms = new MemoryStream();
        var w = new BinaryWriter(ms);
        w.Write("DBPF"u8.ToArray()); w.Write(2u); w.Write(0u); w.Write(new byte[96 - 12]);
        var at = new List<uint>();
        foreach (var r in resources) { at.Add((uint)ms.Position); w.Write(Encoding.ASCII.GetBytes(r.Data)); }
        var index = (uint)ms.Position;
        w.Write(0u);
        for (int i = 0; i < resources.Length; i++)
        {
            var (type, instance, data) = resources[i];
            w.Write(type); w.Write(0u); w.Write((uint)(instance >> 32)); w.Write((uint)instance); w.Write(at[i]);
            w.Write((uint)data.Length | 0x80000000u); w.Write((uint)data.Length); w.Write((ushort)0); w.Write((ushort)1);
        }
        var end = (uint)ms.Position;
        ms.Position = 0x24; w.Write((uint)resources.Length);
        ms.Position = 0x2C; w.Write(end - index);
        ms.Position = 0x40; w.Write(index);
        return ms.ToArray();
    }
}

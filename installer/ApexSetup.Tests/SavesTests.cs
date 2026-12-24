// Offline checks of the Saves engine (SaveInfo, SaveContents, SaveClean, SaveCopies, SaveStars) on saves made here, in a
// temporary Documents folder. APEX_SAVES_REAL=<a COPY of a Saves folder> adds a run on real saves: each is copied to the
// temporary folder first and the given folder is only read.
using System.Buffers.Binary;
using System.Globalization;
using System.IO.Compression;
using System.Security.Cryptography;
using System.Text;
using ApexSetup;

static partial class SavesTests
{
    const uint Img = 0x00B2D882, Mem = SaveContents.MemoryGroup, Family = 0x6B6D837E, FamilySmall = 0x6B6D837D, Face = 0x0580A2CE, Lot = 0xD84E7FC6, Game = 0x0A000001, MetaType = 0x628A788F;

    // a DBPF 2.0 package as the game writes a save's: the index in the order given, the data in the opposite order,
    // gap unused bytes before each resource
    static void Pkg(string path, int gap, params (uint T, uint G, ulong I, byte[] Data, bool Comp, int Mem)[] res)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        using var f = File.Create(path);
        var w = new BinaryWriter(f);
        w.Write(0x46504244u); w.Write(2u); w.Write(new byte[96 - 8]);
        var offs = new uint[res.Length];
        for (var i = res.Length - 1; i >= 0; i--) { w.Write(Enumerable.Repeat((byte)0xEE, gap).ToArray()); offs[i] = (uint)f.Position; w.Write(res[i].Data); }
        var index = (uint)f.Position;
        w.Write(0u);
        for (var i = 0; i < res.Length; i++)
        {
            w.Write(res[i].T); w.Write(res[i].G); w.Write((uint)(res[i].I >> 32)); w.Write((uint)res[i].I);
            w.Write(offs[i]); w.Write((uint)res[i].Data.Length | 0x80000000u); w.Write((uint)res[i].Mem);
            w.Write(res[i].Comp ? (ushort)0xFFFF : (ushort)0); w.Write((ushort)1);
        }
        var size = (uint)(f.Position - index);
        f.Position = 36; w.Write((uint)res.Length);
        f.Position = 44; w.Write(size);
        f.Position = 60; w.Write(3u); w.Write(index);
    }
    static (uint, uint, ulong, byte[], bool, int) Raw(uint t, uint g, ulong i, byte[] d) => (t, g, i, d, false, d.Length);
    static (uint, uint, ulong, byte[], bool, int) Packed(uint t, uint g, ulong i, byte[] d) => (t, g, i, Lit(d), true, d.Length);

    // RefPack with literals only: what the game's unpacker reads, whatever packed it
    static byte[] Lit(byte[] d)
    {
        var o = new List<byte> { 0x10, 0xFB, (byte)(d.Length >> 16), (byte)(d.Length >> 8), (byte)d.Length };
        var at = 0;
        for (; d.Length - at >= 4; ) { var n = Math.Min(112, (d.Length - at) / 4 * 4); o.Add((byte)(0xE0 + (n - 4) / 4)); o.AddRange(d.AsSpan(at, n).ToArray()); at += n; }
        o.Add((byte)(0xFC + d.Length - at));
        o.AddRange(d.AsSpan(at).ToArray());
        return o.ToArray();
    }

    // Meta.data: one resource, every key part shared (index flags 7), as the game writes it
    static void Meta(string path, string world, string household, string about, ulong picture)
    {
        var b = new MemoryStream();
        var w = new BinaryWriter(b);
        w.Write(3);
        foreach (var s in new[] { world, household, about }) { w.Write(s.Length); w.Write(Encoding.Unicode.GetBytes(s)); }
        w.Write(picture); w.Write(new byte[16]);
        var data = Lit(b.ToArray());
        using var f = File.Create(path);
        var o = new BinaryWriter(f);
        o.Write(0x46504244u); o.Write(2u); o.Write(new byte[96 - 8]);
        o.Write(data);
        var index = (uint)f.Position;
        o.Write(7u); o.Write(MetaType); o.Write(0u); o.Write(0u);
        o.Write(1u); o.Write(96u); o.Write((uint)data.Length | 0x80000000u); o.Write((uint)b.Length); o.Write((ushort)0xFFFF); o.Write((ushort)1);
        f.Position = 36; o.Write(1u);
        f.Position = 44; o.Write(36u);
        f.Position = 60; o.Write(3u); o.Write(index);
    }

    // a DXT1 picture of one colour a size, with its smaller sizes
    static byte[] Dxt1(int side, int mips, params ushort[] colours)
    {
        var d = new MemoryStream();
        var w = new BinaryWriter(d);
        w.Write(Encoding.ASCII.GetBytes("DDS ")); w.Write(124); w.Write(0x1007); w.Write(side); w.Write(side); w.Write(0); w.Write(0); w.Write(mips);
        w.Write(new byte[44]); w.Write(32); w.Write(4); w.Write(Encoding.ASCII.GetBytes("DXT1")); w.Write(new byte[40]);
        for (var m = 0; m < mips; m++, side = Math.Max(1, side / 2))
            for (var i = 0; i < ((side + 3) / 4) * ((side + 3) / 4); i++) { w.Write(colours[m]); w.Write(colours[m]); w.Write(0u); }
        return d.ToArray();
    }
    static byte[] Png(string what) => [0x89, .. Encoding.ASCII.GetBytes("PNG\r\n\x1a\n" + what)];

    static string Sha(string p) => Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(p)));
    // every file under a folder: its hash and its time
    static Dictionary<string, string> Snap(string dir) => Directory.Exists(dir)
        ? Directory.EnumerateFiles(dir, "*", SearchOption.AllDirectories).Where(f => !f.EndsWith(".tmp", StringComparison.OrdinalIgnoreCase)) // (an antivirus's own, for a moment)
            .ToDictionary(f => Path.GetRelativePath(dir, f), f => Sha(f) + File.GetLastWriteTimeUtc(f).Ticks, StringComparer.OrdinalIgnoreCase)
        : new();
    static bool Same(Dictionary<string, string> a, Dictionary<string, string> b) => a.Count == b.Count && a.All(x => b.TryGetValue(x.Key, out var v) && v == x.Value);

    // every resource of a save's packages: "file|key" and the hash of its stored bytes with every index field but the offset
    static Dictionary<string, string> Resources(string dir, Func<SaveKind, bool>? kinds = null)
    {
        var o = new Dictionary<string, string>();
        foreach (var f in Directory.EnumerateFiles(dir).Where(f => f.EndsWith(".nhd") || f.EndsWith(".package") || f.EndsWith("Meta.data")))
        {
            using var s = File.OpenRead(f);
            var n = 0;
            foreach (var e in ModConflicts.Package.Open(f).Entries)
            {
                if (kinds is not null && !kinds(SaveContents.KindOf(e.Type, e.Group))) continue;
                var b = new byte[e.FileSize];
                s.Position = e.Offset;
                s.ReadExactly(b);
                o[$"{Path.GetFileName(f)}|{e.Key}|{n++}"] = Convert.ToHexString(SHA256.HashData(b)) + e.MemSize + ":" + e.Compressed;
            }
        }
        return o;
    }
    static bool Throws<T>(Action a) where T : Exception { try { a(); return false; } catch (T) { return true; } }

    static byte[] MemA = [], MemC = [];

    // a save with two worlds, two households' pictures, portraits, thumbnails, memories (one picture three times) and unused room
    static Save Make(string docs, string name)
    {
        var dir = Path.Combine(docs, "Saves", name + ".sims3");
        Directory.CreateDirectory(dir);
        Meta(Path.Combine(dir, "Meta.data"), "Town", "Davis", "Two adults.", 0x19);
        File.WriteAllBytes(Path.Combine(dir, "1a5tf1l3.dat"), Encoding.ASCII.GetBytes("Town_0x00000000\0\n"));
        MemA = Dxt1(8, 2, 0xF800, 0x07E0);
        MemC = Dxt1(8, 2, 0x001F, 0x001F);
        Pkg(Path.Combine(dir, "Town_0x00000000.nhd"), 7,
            Raw(Game, 0, 1, Encoding.ASCII.GetBytes("the town itself")), Packed(Game, 0, 2, Encoding.ASCII.GetBytes("its Sims and their lives, packed")),
            Raw(Family, 0, 0x0A, Png("the neighbours")), Raw(Family, 0, 0x19, Png("the Davis family")), Raw(FamilySmall, 0, 0x0A, Png("the neighbours, small")),
            Raw(Face, 0, 0x501, Png("face one")), Raw(Face, 0, 0x502, Png("face two")), Raw(0x0580A2CD, 0, 0x502, Png("face two, small")),
            Raw(Lot, 0, 0x601, Png("lot one")), Raw(Lot, 0, 0x602, Png("lot two")),
            Packed(Img, 1, 0x701, Dxt1(4, 1, 0xFFFF)), Packed(Img, 0x0E9928A8, 0x801, Dxt1(4, 1, 0x0000)), Raw(Img, 0x12345, 0x901, Dxt1(4, 1, 0x1111)));
        Pkg(Path.Combine(dir, "Uni_0x0e41c954.nhd"), 0, Raw(Game, 0, 3, Encoding.ASCII.GetBytes("the university")), Raw(Face, 0, 0x503, Png("face three")));
        Pkg(Path.Combine(dir, "Town_0x00000000ExportDB.package"), 5, Raw(Game, 0, 4, Encoding.ASCII.GetBytes("exported")), Raw(Game, 0, 5, Encoding.ASCII.GetBytes("more")));
        Pkg(Path.Combine(dir, "TravelDB.package"), 3,
            Raw(Game, 0, 6, Encoding.ASCII.GetBytes("travel data")),
            Packed(Img, Mem, 0xA1, MemA), Raw(Img, Mem, 0xA2, MemA), Packed(Img, Mem, 0xC1, MemC), Packed(Img, Mem, 0xA3, MemA));
        foreach (var f in Directory.EnumerateFiles(dir)) File.SetLastWriteTime(f, new DateTime(2024, 3, 9, 10, 0, 0));
        return Saves.List(docs).First(s => s.Name == name);
    }

    public static void Run(Action<bool, string> check)
    {
        var root = Path.Combine(Path.GetTempPath(), "ApexSavesTest-" + Guid.NewGuid().ToString("N")[..8]);
        var oldLocal = Paths.LocalAppData;
        var oldRecycle = SaveCopies.Recycle;
        var recycled = Path.Combine(root, "Recycle");
        try
        {
            Paths.LocalAppData = Path.Combine(root, "Local");
            Directory.CreateDirectory(recycled);
            SaveCopies.RecycleOwn = SaveCopies.Recycle = p => { var to = Path.Combine(recycled, Guid.NewGuid().ToString("N")); if (Directory.Exists(p)) Directory.Move(p, to); else File.Move(p, to); };
            Pictures(check);
            var docs = Path.Combine(root, "Docs");
            var s = Make(docs, "Town");
            Info(check, docs, s);
            Contents(check, docs, s);
            Clean(check, docs, s);
            Nested(check, Path.Combine(root, "Docs4"));
            Guards(check, Path.Combine(root, "Docs6"));
            Copies(check, docs, s);
            Whole(check, docs, recycled);
            Namesakes(check, Path.Combine(root, "Docs2"), recycled);
            Backups(check, Path.Combine(root, "Docs3"), recycled);
            Companions(check, Path.Combine(root, "Docs4"), recycled);
            Uninstalled(check, Path.Combine(root, "Docs5"), Path.Combine(root, "Game5"));
            ExperienceMods(check, Path.Combine(root, "Docs13"), Path.Combine(root, "Game13"));
            Lose(check, Path.Combine(root, "Docs7"), recycled);
            LoseMore(check, Path.Combine(root, "Docs8"));
            LoseCaches(check, Path.Combine(root, "Docs9"), Path.Combine(root, "Docs10"), Path.Combine(root, "Docs11"), Path.Combine(root, "Game11"));
            Cloud(check, Path.Combine(root, "Docs12"), Path.Combine(root, "Far12"));
            if (Environment.GetEnvironmentVariable("APEX_SAVES_REAL") is { Length: > 0 } real) Real(check, real, Path.Combine(root, "Real"), recycled);
        }
        catch (Exception e) { check(false, "saves: exception " + e); }
        finally
        {
            SaveCopies.Recycle = oldRecycle;
            SaveCopies.RecycleOwn = ModLibrary.RecycleQuiet;
            SaveClean.FailPoint = SaveCopies.FailPoint = _ => { };
            Games.IsRunning = () => false;
            Environment.SetEnvironmentVariable("APEX_SETUP_DRY_RUN", null);
            Paths.LocalAppData = oldLocal;
            try { Directory.Delete(root, true); } catch (Exception) { }
        }
    }

    // the mods of a save's profile, put in place by Play and back after it, also by a launcher started again meanwhile
    static void ExperienceMods(Action<bool, string> check, string docs, string root)
    {
        var game = new Game(root, Path.Combine(root, "Game", "Bin"), "TS3W.exe", Edition.Steam, "1.67.2");
        Directory.CreateDirectory(game.Bin);
        foreach (var n in new[] { "A", "B", "C" }) Pkg(Path.Combine(docs, "Mods", "Packages", n + ".package"), 0, Raw(Game, 0, n[0], [1]));
        List<ModFile> Now() => Mods.List(game, docs, kinds: false);
        string On() => string.Join("", Now().Where(m => m.Enabled).Select(m => m.Name[0]));
        void Play(string profile) => SaveExperiences.PutMods(docs, profile, ModProfiles.PlanFor(ModProfiles.All().Single(p => p.Name == profile), Now(), docs));
        ModProfiles.Create("Usual", Now().Select(m => m with { Enabled = m.Name[0] != 'C' }).ToList());
        ModProfiles.Create("Story", Now().Select(m => m with { Enabled = m.Name[0] == 'C' }).ToList(), activate: false);
        ModProfiles.Create("Bare", Now().Select(m => m with { Enabled = m.Name[0] == 'A' }).ToList(), activate: false);
        ModProfiles.Apply([], Now().Where(m => m.Name[0] == 'C').ToList(), docs, "Usual");
        var usual = On();
        Play("Story");
        var story = On() + ModProfiles.Active();
        ModProfiles.Reload(); // (the launcher closed while the game runs, and started again)
        SaveExperiences.RestoreMods(Now());
        check(usual == "AB" && story == "CStory" && On() == "AB" && ModProfiles.Active() == "Usual" && SaveExperiences.RestoreMods(Now()).Count == 0 && On() == "AB",
            "experience: the mods and the profile on before a save's own come back, also after the launcher was closed");
        Play("Story");
        Play("Bare"); // (played again before the first ones went back)
        var bare = On();
        SaveExperiences.RestoreMods(Now());
        var both = bare == "A" && On() == "AB" && ModProfiles.Active() == "Usual";
        ModProfiles.FailPoint = _ => throw new IOException("held");
        var told = Throws<IOException>(() => Play("Story"));
        ModProfiles.FailPoint = _ => { };
        check(both && told && On() == "AB" && SaveExperiences.Load().Mods is null, "experience: two saves played in a row go back to the player's own mods; a switch that fails leaves nothing to put back");
        Play("Story");
        ModProfiles.FailPoint = _ => throw new IOException("held");
        told = Throws<IOException>(() => SaveExperiences.RestoreMods(Now()));
        ModProfiles.FailPoint = _ => { };
        var still = On();
        SaveExperiences.RestoreMods(Now());
        check(told && still == "C" && On() == "AB" && ModProfiles.Active() == "Usual" && SaveExperiences.Load().Mods is null, "experience: mods that could not go back (a file held open) go back the next time");
        Play("Story");
        SaveExperiences.ForgetMods(); // (another profile chosen by hand)
        check(SaveExperiences.RestoreMods(Now()).Count == 0 && On() == "C" && ModProfiles.Active() == "Story", "experience: a profile chosen by hand stays, nothing of a save's is put back over it");
        foreach (var p in new[] { "Usual", "Story", "Bare" }) ModProfiles.Delete(p);
    }

    // the uninstall puts saves kept out of the game back in it (no launcher is left to show them), under a free name when
    // another save has theirs
    static void Uninstalled(Action<bool, string> check, string docs, string game)
    {
        SaveCopies.Store(docs, Make(docs, "Old"));
        SaveCopies.Store(docs, Make(docs, "Twin"));
        Make(docs, "Twin");
        var left = Uninstall.FromDocuments(new Game(game, Path.Combine(game, "Game", "Bin"), "TS3W.exe", Edition.Steam, "1.67.2"), docs, keepSettings: true);
        check(left.Count == 0 && SaveCopies.Stored(docs).Count == 0 && Saves.List(docs).Select(x => x.Name).Order().SequenceEqual(["Old", "Twin", "Twin (2)"]),
            "uninstall: saves kept out of the game go back in it, none lost or overwritten");
    }

    // OneDrive's files and folders carry the mark links have without being links: they are in every copy of the save, and going
    // back from one can be undone. A folder that is a link is not entered.
    static void Cloud(Action<bool, string> check, string docs, string far)
    {
        var s = Make(docs, "Cloud");
        var plain = Saves.Backup(s, docs);
        Directory.CreateDirectory(far);
        File.WriteAllText(Path.Combine(far, "part.dat"), "kept online");
        var sub = Path.Combine(s.Dir, "Sub");
        using (var mk = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe", $"/c mklink /J \"{sub}\" \"{far}\"") { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true })!) mk.WaitForExit();
        if (!File.Exists(Path.Combine(sub, "part.dat"))) { Console.WriteLine("  (no folder link could be made here: that check is skipped)"); return; }
        bool Has(string zip) { using var z = ZipFile.OpenRead(zip); return z.GetEntry("Cloud.sims3/Sub/part.dat") is not null; }
        var target = Saves.LinkTarget;
        try
        {
            Saves.LinkTarget = _ => "elsewhere";
            var link = Has(Saves.Backup(s, docs));
            Saves.LinkTarget = _ => null; // (the mark, and no link: what OneDrive's look like)
            var cloud = Has(Saves.Backup(s, docs)) && File.Exists(Path.Combine(SaveCopies.Duplicate(docs, s).Dir, "Sub", "part.dat"));
            SaveCopies.Restore(docs, s, SaveCopies.Timeline(docs, s).Single(p => p.Path == plain));
            var undo = SaveCopies.Timeline(docs, s).Single(p => p.Note == SaveCopies.BeforeRestore);
            check(!link && cloud && Has(undo.Path) && File.Exists(Path.Combine(far, "part.dat")), "copies: files and folders marked by OneDrive are in every copy of a save; a folder that is a link is not");
            // Apex Radiance's own folder in Documents, marked the same way: its settings go with an uninstall
            var (apex, sets) = (Path.Combine(docs, "Apex Radiance"), Path.Combine(far, "Settings"));
            Directory.CreateDirectory(sets);
            File.WriteAllText(Path.Combine(sets, "ApexRadiance.toml"), "");
            using (var mk = System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe", $"/c mklink /J \"{apex}\" \"{sets}\"") { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true })!) mk.WaitForExit();
            Saves.LinkTarget = _ => "elsewhere";
            var kept = Uninstall.ApexSettings(docs).Count == 0 && File.Exists(Path.Combine(sets, "ApexRadiance.toml"));
            Saves.LinkTarget = _ => null;
            check(kept && Uninstall.ApexSettings(docs).Count == 0 && !File.Exists(Path.Combine(sets, "ApexRadiance.toml")), "uninstall: settings in a folder marked by OneDrive go; ones behind a link stay");
        }
        finally { Saves.LinkTarget = target; }
    }

    static void Pictures(Action<bool, string> check)
    {
        var red = Dds.Decode(Dxt1(8, 2, 0xF800, 0x07E0));
        var small = Dds.Decode(Dxt1(8, 2, 0xF800, 0x07E0), 4);
        check(red is { Width: 8, Height: 8 } && red.Bgra.AsSpan(0, 4).SequenceEqual(new byte[] { 0, 0, 255, 255 }) && red.Bgra.AsSpan(63 * 4, 4).SequenceEqual(new byte[] { 0, 0, 255, 255 })
              && small is { Width: 4, Height: 4 } && small.Bgra.AsSpan(0, 4).SequenceEqual(new byte[] { 0, 255, 0, 255 }) && Dds.Decode(Dxt1(8, 2, 1, 1), 64) is { Width: 8 },
            "pictures: a DXT1 memory decodes, at full size or at the smaller size asked for");

        check(SaveHealth.RecentCopy(DateTime.Now.AddDays(-40), new("", "", DateTime.Now.AddDays(-50))) && SaveHealth.RecentCopy(DateTime.Now.AddDays(-3), new("", "", DateTime.Now))
              && !SaveHealth.RecentCopy(DateTime.Now.AddDays(-40), new("", "", DateTime.Now)) && !SaveHealth.RecentCopy(null, new("", "", DateTime.Now)),
            "copies: one made since the save was played, or not long ago, protects it");

        // DXT5: alpha 255 and 0 by index, over white
        var d5 = Dxt1(4, 1, 0xFFFF)[..128].Concat(new byte[] { 255, 0, 0x01, 0, 0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0 }).ToArray();
        Encoding.ASCII.GetBytes("DXT5").CopyTo(d5, 84);
        var a = Dds.Decode(d5);
        // plain 32-bit pixels with their masks
        var plain = Dxt1(4, 1, 0)[..128].Concat(Enumerable.Range(0, 16).SelectMany(_ => new byte[] { 10, 20, 30, 40 })).ToArray();
        new byte[4].CopyTo(plain, 84);
        BinaryPrimitives.WriteInt32LittleEndian(plain.AsSpan(80), 0x41); BinaryPrimitives.WriteInt32LittleEndian(plain.AsSpan(88), 32);
        BinaryPrimitives.WriteUInt32LittleEndian(plain.AsSpan(92), 0x00FF0000); BinaryPrimitives.WriteUInt32LittleEndian(plain.AsSpan(96), 0x0000FF00);
        BinaryPrimitives.WriteUInt32LittleEndian(plain.AsSpan(100), 0x000000FF); BinaryPrimitives.WriteUInt32LittleEndian(plain.AsSpan(104), 0xFF000000);
        check(a is not null && a.Bgra[3] == 0 && a.Bgra[7] == 255 && a.Bgra[0] == 255 && Dds.Decode(plain) is { } p32 && p32.Bgra.AsSpan(0, 4).SequenceEqual(new byte[] { 10, 20, 30, 40 }),
            "pictures: DXT5 alpha and plain 32-bit pixels decode");

        var huge = Dxt1(8, 1, 0);
        BinaryPrimitives.WriteInt32LittleEndian(huge.AsSpan(12), 1 << 20);
        check(Dds.Decode(huge) is null && Dds.Decode(Dxt1(8, 1, 0)[..140]) is null && Dds.Decode(new byte[200]) is null && Dds.Decode([]) is null,
            "pictures: a damaged picture (a huge size, cut short, not DDS) gives none and no exception");

        // the PNG reads back: unpacked and unfiltered, it is the pixels given
        var pic = new SavePicture(2, 2, [1, 2, 3, 255, 4, 5, 6, 255, 7, 8, 9, 128, 10, 11, 12, 0]);
        var png = pic.Png();
        var idat = png.AsSpan(8 + 25 + 8, BinaryPrimitives.ReadInt32BigEndian(png.AsSpan(8 + 25))).ToArray();
        var rows = new MemoryStream();
        using (var z = new ZLibStream(new MemoryStream(idat), CompressionMode.Decompress)) z.CopyTo(rows);
        var r = rows.ToArray();
        check(png.AsSpan(0, 8).SequenceEqual(new byte[] { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A }) && r.Length == 18 && r[0] == 1
              && r[1] == 3 && r[2] == 2 && r[3] == 1 && r[4] == 255 && (byte)(r[5] + r[1]) == 6 && (byte)(r[8] + r[4]) == 255 && r[9] == 1 && r[10] == 9 && r[13] == 128,
            "pictures: a PNG is written with the pixels' red, green, blue and alpha");
    }

    static void Info(Action<bool, string> check, string docs, Save s)
    {
        var i = SaveInfo.Of(s);
        check(i.World == "Town" && i.Household == "Davis" && i.Description == "Two adults." && i.Picture == 0x19 && i.Worlds.SequenceEqual(["Town", "Uni"])
              && i.Bytes == Directory.EnumerateFiles(s.Dir).Sum(f => new FileInfo(f).Length) && i.LastPlayed == s.LastPlayed && ReferenceEquals(i, SaveInfo.Of(s)),
            "info: world, household, description, the worlds (the one played first), size and last played, kept until a file changes");
        check(Saves.Photo(s) is { } photo && photo.AsSpan().SequenceEqual(Png("the Davis family")) && ReferenceEquals(photo, Saves.Photo(s)),
            "info: the household picture is the one Meta.data names, not the first in the world file");

        var broken = Path.Combine(docs, "Saves", "Broken.sims3");
        Directory.CreateDirectory(broken);
        File.WriteAllBytes(Path.Combine(broken, "Meta.data"), Enumerable.Repeat((byte)0xFF, 300).ToArray());
        File.WriteAllBytes(Path.Combine(broken, "1a5tf1l3.dat"), [.. Encoding.ASCII.GetBytes(@"..\..\Elsewhere_0x00000000"), 0]);
        // a count the file can't hold, and a resource that points past the end
        var count = Path.Combine(broken, "Elsewhere_0x00000000.nhd");
        Pkg(count, 0, Raw(Game, 0, 1, [1, 2, 3]));
        using (var f = File.OpenWrite(count)) { f.Position = 36; f.Write(BitConverter.GetBytes(0x7FFFFFFF)); }
        var past = Path.Combine(broken, "TravelDB.package");
        Pkg(past, 0, Raw(Img, Mem, 1, MemA));
        using (var f = File.OpenWrite(past)) { f.Position = new FileInfo(past).Length - 32 + 16; f.Write(BitConverter.GetBytes(0x7FFFFF00)); }
        var b = Saves.List(docs).First(x => x.Name == "Broken");
        var bi = SaveInfo.Of(b);
        var bc = SaveContents.Read(b.Dir);
        var plan = SaveClean.Plan(docs, b, CleanParts.Memories);
        check(bi.World == "Elsewhere" && bi.Household == "" && bi.Picture == 0 && Saves.Photo(b) is null && SaveInfo.Read(Path.Combine(docs, "Saves", "Nowhere.sims3")).Bytes == 0
              && bc.Files.Count(x => !x.Readable) == 2 && bc.Items(SaveKind.Memory).Count == 0 && bc.Bytes == bi.Bytes
              && !plan.CanRun && plan.Refusal is not null && Throws<SetupException>(() => SaveClean.Run(plan)),
            "info: a broken save (bad Meta.data, a huge count, a resource past the end) is told apart, never cleaned and never an exception");
        Directory.Delete(broken, true);
    }

    static void Contents(Action<bool, string> check, string docs, Save s)
    {
        var c = SaveContents.Read(s.Dir);
        var nhd = c.Files.First(f => f.Path.EndsWith("Town_0x00000000.nhd"));
        check(c.Of(SaveKind.Memory).Count == 4 && c.Of(SaveKind.Portrait).Count == 4 && c.Of(SaveKind.LotThumbnail).Count == 2 && c.Of(SaveKind.HouseholdPicture).Count == 3
              && c.Of(SaveKind.Generated).Count == 1 && c.Of(SaveKind.LotTexture).Count == 1 && c.Of(SaveKind.Game).Count == 7 && c.OwnPicture == 0x19
              && c.Of(SaveKind.Portrait).Bytes == Png("face one").Length + Png("face two").Length + Png("face two, small").Length + Png("face three").Length
              && nhd.Resources == 13 && nhd.DeadBytes == 13 * 7 && nhd.Kinds[SaveKind.Portrait].Count == 3 && c.DeadBytes == 13 * 7 + 5 * 3
              && c.Files.First(f => f.Path.EndsWith("ExportDB.package")).DeadBytes == 10 && c.Bytes == SaveInfo.Of(s).Bytes,
            "contents: counts and bytes per kind and per file, and the unused room (an unknown image group is the game's)");

        var groups = c.MemoryGroups();
        check(groups.Count == 2 && groups[0].Select(i => i.Instance).SequenceEqual(new ulong[] { 0xA1, 0xA2, 0xA3 }) && groups[1].Single().Instance == 0xC1 && ReferenceEquals(groups, c.MemoryGroups()),
            "contents: memories that are one picture are grouped by what they unpack to, however each is stored");

        var mem = c.Items(SaveKind.Memory)[0];
        check(SaveContents.Picture(mem) is { Width: 8 } && SaveContents.Picture(mem, 4) is { Width: 4 } && SaveContents.Png(mem) is { } png && png[1] == 'P'
              && SaveContents.Png(c.Items(SaveKind.LotThumbnail)[0])!.AsSpan().SequenceEqual(Png("lot one")) && SaveContents.Data(mem)!.AsSpan().SequenceEqual(MemA)
              && mem.Key == "00b2d882:0269d005:00000000000000a1",
            "contents: a picture on demand (a memory decoded, a lot as stored)");

        // stars and the Gallery
        SaveStars.Keep(s.Name, ["x"], ["x"]);
        SaveStars.Keep(s.Name, ["x", mem.Key], [mem.Key]);
        check(SaveStars.Of(s.Name).SetEquals([mem.Key]) && SaveStars.Of("Other").Count == 0, "stars: kept by save and key");
        File.WriteAllText(Path.Combine(Paths.Data, "save-stars.json"), "{ not json");
        var unread = SaveClean.Plan(docs, s, CleanParts.Memories);
        check(Throws<SetupException>(() => SaveStars.Of(s.Name)) && unread.Refusal is not null && !unread.CanRun, "stars: a star file that can't be read stops a clean, it never counts as no stars");
        File.Delete(Path.Combine(Paths.Data, "save-stars.json"));

        // a kept photo stays in a clean of them all
        var photo = c.Items(SaveKind.Generated).Single().Key;
        SaveStars.Keep(s.Name, [photo], [photo]);
        check(SaveClean.Plan(docs, s, CleanParts.None).Gains[CleanParts.Generated].Count == 0, "stars: a photo the player keeps is not in a clean");
        SaveStars.Keep(s.Name, [photo], []);
        var chosen = Path.Combine(docs, "Chosen");
        check(SaveContents.Export(s.Name, c.Items(SaveKind.Portrait), chosen).Count == 4 && Directory.GetFiles(chosen).Length == 4 && !Directory.GetFiles(chosen).Any(f => f.EndsWith(".part"))
              && SaveContents.Export(s.Name, c.Items(SaveKind.Portrait), chosen).Count == 4 && Directory.GetFiles(chosen).Length == 4, "pictures: any of them save to a chosen folder, once");
    }

    static void Clean(Action<bool, string> check, string docs, Save s)
    {
        var before = Snap(s.Dir);
        var all = Resources(s.Dir);
        var c = SaveContents.Read(s.Dir);
        long Stored(SaveKind k, Func<SaveItem, bool>? which = null) => c.Items(k).Where(i => SaveContents.Cleanable(i.File) && (which?.Invoke(i) ?? true)).Sum(i => (long)i.Size + 32);
        var none = SaveClean.Plan(docs, s, CleanParts.None, contents: c);
        check(none.CanRun && none.DeadBytes == 13 * 7 + 5 * 3 && none.After == none.Before - none.DeadBytes && none.Removed == 0
              && none.Gains[CleanParts.Portraits] == new CleanGain(4, Stored(SaveKind.Portrait)) && none.Gains[CleanParts.Generated].Count == 1
              && none.Gains[CleanParts.Thumbnails] == new CleanGain(4, Stored(SaveKind.LotThumbnail) + Stored(SaveKind.HouseholdPicture, i => i.Instance != 0x19))
              && none.Gains[CleanParts.RepeatedMemories] == new CleanGain(2, Stored(SaveKind.Memory, i => i.Instance is 0xA2 or 0xA3))
              && none.Gains[CleanParts.Memories] == new CleanGain(2, Stored(SaveKind.Memory, i => i.Instance is 0xA1 or 0xC1)),
            "clean: the plan says what each choice frees to the byte, the unused room apart, the save's own household picture never counted");

        // refused: the game running, a test run; nothing is written
        Games.IsRunning = () => true;
        var running = SaveClean.Plan(docs, s, CleanParts.Portraits);
        check(running.Refusal?.Key == Engine.CloseGameText && running.Gains[CleanParts.Portraits].Count == 4 && Throws<SetupException>(() => SaveClean.Run(running))
              && Throws<SetupException>(() => SaveCopies.Rename(docs, s, "Other")) && Throws<SetupException>(() => SaveCopies.Delete(s)) && Throws<SetupException>(() => SaveCopies.Store(docs, s)),
            "clean: refused while the game runs (the numbers are still told)");
        Games.IsRunning = () => false;
        Environment.SetEnvironmentVariable("APEX_SETUP_DRY_RUN", "1");
        var dry = SaveClean.Plan(docs, s, CleanParts.Portraits);
        check(!dry.CanRun && Throws<InvalidOperationException>(() => SaveClean.Run(dry)) && Throws<InvalidOperationException>(() => SaveCopies.Duplicate(docs, s)) && Same(before, Snap(s.Dir))
              && !Directory.Exists(Saves.BackupDir(docs)), "clean: a test run changes nothing");
        Environment.SetEnvironmentVariable("APEX_SETUP_DRY_RUN", null);

        // every step that can fail leaves the save byte for byte as it was, and no copy behind
        var plan = SaveClean.Plan(docs, s, CleanParts.Portraits | CleanParts.Thumbnails | CleanParts.RepeatedMemories | CleanParts.Generated);
        var asWas = true;
        foreach (var at in new[] { "copy", "write", "verify", "swap", "finish" })
        {
            var hits = 0;
            SaveClean.FailPoint = p => { if (p == at && ++hits == (at is "swap" or "verify" ? 2 : 1)) throw new IOException("stop at " + at); };
            asWas &= Throws<IOException>(() => SaveClean.Run(plan)) && Same(before, Snap(s.Dir)) && Snap(Saves.BackupDir(docs)).Count == 0;
        }
        SaveClean.FailPoint = _ => { };
        check(asWas, "clean: a failure while copying, writing, checking or swapping leaves the save exactly as it was");

        // a real damage in a new file is caught by the read-back, before anything moves
        SaveClean.FailPoint = p => { if (p == "write") { var made = Directory.GetFiles(s.Dir, "*.apex-new")[0]; var b = File.ReadAllBytes(made); b[100] ^= 1; File.WriteAllBytes(made, b); } };
        check(Throws<InvalidDataException>(() => SaveClean.Run(plan)) && Same(before, Snap(s.Dir)), "clean: a new file that does not read back like the original stops the clean");
        SaveClean.FailPoint = _ => { };

        var cancel = new CancellationTokenSource();
        cancel.Cancel();
        check(Throws<OperationCanceledException>(() => SaveClean.Run(plan, null, cancel.Token)) && Same(before, Snap(s.Dir)) && Snap(Saves.BackupDir(docs)).Count == 0, "clean: cancelled, the save is as it was");

        // the clean itself: a starred memory stays, a memory picked by key goes
        SaveStars.Keep(s.Name, [], ["00b2d882:0269d005:00000000000000a3"]);
        plan = SaveClean.Plan(docs, s, CleanParts.Portraits | CleanParts.Thumbnails | CleanParts.RepeatedMemories | CleanParts.Generated, ["00b2d882:0269d005:00000000000000c1", "00b2d882:0269d005:00000000000000a3"]);
        var steps = new List<CleanStep>();
        var r = SaveClean.Run(plan, new Sync(p => steps.Add(p.Step)));
        var after = SaveContents.Read(s.Dir);
        var kept = Resources(s.Dir);
        bool Stays(string key) => SaveContents.KindOf(Convert.ToUInt32(key.Split('|')[1][..8], 16), Convert.ToUInt32(key.Split('|')[1][9..17], 16)) is SaveKind.Game or SaveKind.LotTexture;
        string NoN(string key) => key[..key.LastIndexOf('|')];
        var keptKeys = kept.ToDictionary(x => NoN(x.Key), x => x.Value);
        check(after.Bytes == plan.After && r.After == plan.After && r.Before == plan.Before && after.DeadBytes == 0 && r.Removed == 4 + 4 + 2 + 1 + 1
              && after.Of(SaveKind.Portrait).Count == 0 && after.Of(SaveKind.LotThumbnail).Count == 0 && after.Of(SaveKind.Generated).Count == 0
              && after.Items(SaveKind.Memory).Single().Instance == 0xA3 && after.Items(SaveKind.HouseholdPicture).Single().Instance == 0x19
              && steps.Contains(CleanStep.Copy) && steps.Contains(CleanStep.Swap),
            "clean: the save is the planned size to the byte; a starred memory stays, a picked one goes, the save's own household picture stays");
        check(all.Where(x => Stays(x.Key)).All(x => keptKeys.TryGetValue(NoN(x.Key), out var v) && v == x.Value) && kept.Count == all.Count - r.Removed
              && Sha(Path.Combine(s.Dir, "Town_0x00000000ExportDB.package")) + File.GetLastWriteTimeUtc(Path.Combine(s.Dir, "Town_0x00000000ExportDB.package")).Ticks == before["Town_0x00000000ExportDB.package"]
              && before["Meta.data"] == Snap(s.Dir)["Meta.data"] && Saves.List(docs).First(x => x.Name == s.Name).LastPlayed == s.LastPlayed
              && !Directory.GetFiles(s.Dir).Any(f => f.Contains(".apex-")) && Saves.Photo(s)!.AsSpan().SequenceEqual(Png("the Davis family")),
            "clean: every game resource and lot texture is as it was, bytes and index fields; ExportDB and Meta.data are untouched; last played does not move");

        var point = SaveCopies.Timeline(docs, s).Single(p => p.Kind == CopyKind.Launcher);
        check(point.Path == r.Copy && point.Note == SaveCopies.BeforeClean && point.Bytes == plan.Before && SaveHealth.LastBackup(s, docs) is not null, "clean: the copy made first is a point on the timeline, marked as made before a clean");

        var undone = SaveClean.Undo(docs, r);
        check(Same(before.ToDictionary(x => x.Key, x => x.Value[..64]), Snap(undone.Dir).ToDictionary(x => x.Key, x => x.Value[..64]))
              && SaveCopies.Timeline(docs, s).Count(p => p.Note == SaveCopies.BeforeRestore && p.Bytes == plan.After) == 1, "clean: undo brings every file back identical, and the cleaned save stays as a copy");

        // a package with no unused room is rewritten byte for byte; one with room keeps every resource and index field
        var uni = Path.Combine(s.Dir, "Uni_0x0e41c954.nhd");
        var town = Path.Combine(s.Dir, "Town_0x00000000.nhd");
        SaveClean.Rewrite(uni, uni + ".copy");
        SaveClean.Rewrite(town, town + ".copy");
        SaveClean.Rewrite(Path.Combine(s.Dir, "Meta.data"), town + ".meta");
        static string One(string f) { var d = Path.Combine(Path.GetDirectoryName(f)!, "one"); Directory.CreateDirectory(d); File.Copy(f, Path.Combine(d, "x.package"), true); var h = string.Join(",", Resources(d).OrderBy(x => x.Key).Select(x => x.Key + x.Value)); Directory.Delete(d, true); return h; }
        check(Sha(uni) == Sha(uni + ".copy") && One(town) == One(town + ".copy") && new FileInfo(town + ".copy").Length == new FileInfo(town).Length - 13 * 7
              && Sha(Path.Combine(s.Dir, "Meta.data")) == Sha(town + ".meta") && Throws<IOException>(() => SaveClean.Rewrite(uni, uni + ".copy")),
            "clean: a rewrite with nothing removed is byte for byte the same when the file has no unused room, and never writes over a file");
        foreach (var f in Directory.GetFiles(s.Dir, "*.copy").Append(town + ".meta")) File.Delete(f);
        foreach (var f in Directory.GetFiles(Saves.BackupDir(docs))) File.Delete(f);
        SaveStars.Keep(s.Name, ["00b2d882:0269d005:00000000000000a3"], []);

        // a file that changed since the plan
        var stale = SaveClean.Plan(docs, s, CleanParts.Portraits);
        File.SetLastWriteTime(town, File.GetLastWriteTime(town).AddSeconds(2));
        check(Throws<SetupException>(() => SaveClean.Run(stale)) && Directory.GetFiles(Saves.BackupDir(docs)).Length == 0, "clean: a save that changed since the plan is not cleaned");
        File.SetLastWriteTime(town, new DateTime(2024, 3, 9, 10, 0, 0));
    }

    // a save with copies of itself inside it (the game reads only the top level): only the .sims3 folders go, measured to
    // the byte, in the zip made first, and back with Undo
    static void Nested(Action<bool, string> check, string docs)
    {
        var s = Make(docs, "Nest");
        var copy = Path.Combine(s.Dir, "Nest.sims3");
        Pkg(Path.Combine(copy, "Nest_0x00000000.nhd"), 4, Raw(Game, 0, 1, Encoding.ASCII.GetBytes("an old copy of the town")));
        Pkg(Path.Combine(copy, "Nest.sims3", "TravelDB.package"), 0, Raw(Game, 0, 2, Encoding.ASCII.GetBytes("and one more inside it")));
        Directory.CreateDirectory(Path.Combine(s.Dir, "Other"));
        File.WriteAllText(Path.Combine(s.Dir, "Other", "notes.txt"), "not a save");
        // (a save folder of another name inside: the player's own backup, never taken)
        var mine = Path.Combine(s.Dir, "Nest OLD 2023.sims3");
        Pkg(Path.Combine(mine, "Nest_0x00000000.nhd"), 0, Raw(Game, 0, 3, Encoding.ASCII.GetBytes("the player's own backup")));
        var bytes = Directory.EnumerateFiles(copy, "*", SearchOption.AllDirectories).Sum(f => new FileInfo(f).Length);
        var before = Snap(s.Dir);

        var none = SaveClean.Plan(docs, s, CleanParts.None);
        var plan = SaveClean.Plan(docs, s, CleanParts.NestedCopies);
        check(none.Gains[CleanParts.NestedCopies] == new CleanGain(1, bytes) && none.Before == SaveContents.Read(s.Dir).Bytes + bytes && none.After == none.Before - none.DeadBytes
              && plan.After == none.After - bytes, "clean: the copies of a save inside it are measured to the byte, and only a .sims3 folder counts");

        // (at the finish, every swap step was taken: the last one is the copy moved aside, where the second run stops)
        var (asWas, swaps) = (true, 0);
        foreach (var at in new[] { "finish", "swap" })
        {
            var hits = 0;
            SaveClean.FailPoint = p => { if (at == "finish" && p == "swap") swaps++; if (p == at && ++hits == (at == "swap" ? swaps : 1)) throw new IOException("stop at " + at); };
            asWas &= Throws<IOException>(() => SaveClean.Run(plan)) && Same(before, Snap(s.Dir));
        }
        asWas &= swaps == 3;
        SaveClean.FailPoint = _ => { };
        check(asWas, "clean: a failure once the copy inside is moved aside puts it back as it was");

        var binned = new List<string>();
        var recycle = SaveCopies.Recycle;
        SaveCopies.Recycle = p => { binned.Add(p); recycle(p); };
        var r = SaveClean.Run(plan);
        SaveCopies.Recycle = recycle;
        check(binned.Count == 1 && binned[0].EndsWith(Path.Combine("Nest.sims3", "Nest.sims3.apex-old")) && Directory.Exists(mine),
            "clean: the copy inside the save goes to the Recycle Bin, and a save folder of another name inside it stays");
        using (var z = ZipFile.OpenRead(r.Copy))
            check(!Directory.Exists(copy) && File.ReadAllText(Path.Combine(s.Dir, "Other", "notes.txt")) == "not a save" && r.Before - r.After == bytes + none.DeadBytes
                  && !Directory.EnumerateFileSystemEntries(s.Dir).Any(f => f.Contains(".apex-")) && z.GetEntry("Nest.sims3/Nest.sims3/Nest.sims3/TravelDB.package") is not null,
                "clean: the copy inside the save goes, the rest of the folder stays, and the zip made first holds it");
        var undone = SaveClean.Undo(docs, r);
        check(Snap(Path.Combine(undone.Dir, "Nest.sims3")).Count == 2 && before.Where(x => x.Key.StartsWith("Nest.sims3", StringComparison.OrdinalIgnoreCase))
              .All(x => Snap(undone.Dir).TryGetValue(x.Key, out var v) && v[..64] == x.Value[..64]), "clean: undo brings the copy inside the save back");

        // the launcher's own export of it comes in again whole
        var file = Path.Combine(docs, "Nest out.zip");
        SaveBackups.Export(new(CopyKind.Now, undone.Dir, undone.LastPlayed, 0, null), file);
        var came = SaveBackups.Import(docs, file);
        check(Same(Snap(undone.Dir).ToDictionary(x => x.Key, x => x.Value[..64]), Snap(came.Dir).ToDictionary(x => x.Key, x => x.Value[..64])), "import: an exported save with a copy of itself inside comes in again");

        // a clean cut short with the copy aside: the next start puts it back
        Directory.Move(Path.Combine(undone.Dir, "Nest.sims3"), Path.Combine(undone.Dir, "Nest.sims3.apex-old"));
        SaveCopies.Recover(docs);
        check(Directory.Exists(Path.Combine(undone.Dir, "Nest.sims3")) && !Directory.Exists(Path.Combine(undone.Dir, "Nest.sims3.apex-old")), "clean: a copy left aside goes back at the next start");
    }

    // what stops a clean before it changes anything: no room for the zip, a zip without a file the clean replaces, an
    // earlier clean not put right yet; and a cut-short clean of one save put right even when another save's leftover is stuck
    static void Guards(Action<bool, string> check, string docs)
    {
        var s = Make(docs, "Guard");
        var before = Snap(s.Dir);
        var zips = () => Directory.Exists(Saves.BackupDir(docs)) ? Directory.GetFiles(Saves.BackupDir(docs)).Length : 0;

        var free = Engine.FreeBytes;
        Engine.FreeBytes = _ => 1000;
        var full = Throws<SetupException>(() => SaveClean.Run(SaveClean.Plan(docs, s, CleanParts.Portraits)));
        Engine.FreeBytes = free;
        check(full && zips() == 0 && Same(before, Snap(s.Dir)), "clean: a drive without room for the zip and the new file refuses before copying");

        SaveClean.FailPoint = p =>
        {
            if (p != "copy") return;
            using var z = ZipFile.Open(Directory.GetFiles(Saves.BackupDir(docs), "*.zip").Single(), ZipArchiveMode.Update);
            z.GetEntry("Guard.sims3/Town_0x00000000.nhd")!.Delete();
        };
        string? key = null;
        try { SaveClean.Run(SaveClean.Plan(docs, s, CleanParts.Portraits)); } catch (SetupException e) { key = e.Key; }
        SaveClean.FailPoint = _ => { };
        check(key == "Some files of {0} could not go into the backup, so the save is left as it is." && zips() == 0 && Same(before, Snap(s.Dir)),
            "clean: a zip that lacks a file the clean would replace stops it with the save as it was");

        // save A: a leftover whose place is taken and that the Recycle Bin refuses; save B: its world file left aside
        var b = Make(docs, "Guard B");
        var nhdA = Path.Combine(s.Dir, "Town_0x00000000.nhd");
        var nhdB = Path.Combine(b.Dir, "Town_0x00000000.nhd");
        File.Copy(nhdA, nhdA + ".apex-old");
        File.Move(nhdB, nhdB + ".apex-old");
        var plan = SaveClean.Plan(docs, s, CleanParts.Portraits);
        var recycle = SaveCopies.Recycle;
        SaveCopies.Recycle = _ => throw new SetupException("Windows couldn't move the file to the Recycle Bin.");
        var ok = SaveCopies.Recover(docs);
        key = null;
        try { SaveClean.Run(plan); } catch (SetupException e) { key = e.Key; }
        SaveCopies.Recycle = recycle;
        check(!ok && File.Exists(nhdB) && !File.Exists(nhdB + ".apex-old"), "recover: a save's file left aside goes back even when another save's leftover can't be recycled");
        check(key == "An earlier clean of {0} was cut short and its files could not be put back yet. Close any program using the save, then try again." && File.Exists(nhdA + ".apex-old") && zips() == 0,
            "clean: a leftover of an earlier clean that can't be put right says so instead of asking to try again");
        check(SaveCopies.Recover(docs) && !File.Exists(nhdA + ".apex-old"), "recover: the stuck leftover goes once the Recycle Bin takes it");
    }

    sealed class Sync(Action<CleanProgress> a) : IProgress<CleanProgress> { public void Report(CleanProgress v) => a(v); }

    static void Copies(Action<bool, string> check, string docs, Save s)
    {
        var first = Snap(s.Dir);
        var zip = Saves.Backup(s, docs);
        var second = Saves.Backup(s, docs); // (the same second: never over the first)
        // the game's previous version, older; then the save changes
        var game = s.Dir + ".backup";
        Directory.CreateDirectory(game);
        foreach (var f in Directory.GetFiles(s.Dir)) File.Copy(f, Path.Combine(game, Path.GetFileName(f)));
        File.WriteAllText(Path.Combine(game, "1a5tf1l3.dat"), "Uni_0x0e41c954\0\n");
        foreach (var f in Directory.GetFiles(game)) File.SetLastWriteTime(f, new DateTime(2024, 3, 1, 8, 0, 0));
        var older = Snap(game);
        File.AppendAllText(Path.Combine(s.Dir, "TravelDB.package"), "played on");
        s = Saves.List(docs).First(x => x.Name == s.Name);
        var played = Snap(s.Dir);
        var line = SaveCopies.Timeline(docs, s);
        check(zip != second && line.Select(p => p.Kind).SequenceEqual([CopyKind.Game, CopyKind.Launcher, CopyKind.Launcher, CopyKind.Now]) && line[1].Path == zip && line[1].Note is null
              && line[1].Bytes == SaveInfo.Of(s).Bytes - 9 && line[0].When == new DateTime(2024, 3, 1, 8, 0, 0) && line[3].Bytes == SaveInfo.Of(s).Bytes && SaveInfo.Read(game).Worlds[0] == "Uni",
            "copies: the timeline lists the game's previous version, the launcher's copies and the save now, with each one's size and day");

        // a failure at each step leaves the save and the copies as they were
        var zips = Directory.GetFiles(Saves.BackupDir(docs)).Length;
        var asWas = true;
        foreach (var at in new[] { "extract", "swap" })
        {
            // (what is on its way waits inside Saves, on the saves' own drive, and is not listed as a save)
            SaveCopies.FailPoint = p =>
            {
                if (p != at) return;
                asWas &= Directory.Exists(Path.Combine(docs, "Saves", ".apex-work")) && Directory.GetDirectories(docs).All(d => !d.EndsWith(".apex-work"))
                         && Saves.List(docs).Concat(SaveCopies.Lost(docs)).All(x => x.Name.StartsWith("Town"));
                throw new IOException("stop at " + at);
            };
            asWas &= Throws<IOException>(() => SaveCopies.Restore(docs, s, line[1])) && Same(played, Snap(s.Dir)) && Directory.GetFiles(Saves.BackupDir(docs)).Length == zips
                     && !Directory.Exists(Path.Combine(docs, "Saves", ".apex-work"));
        }
        SaveCopies.FailPoint = _ => { };
        check(asWas, "copies: a restore that fails leaves the save as it was, and nothing behind");

        // names that point outside the save, in a zip made elsewhere
        var evil = Path.Combine(Saves.BackupDir(docs), "Town 2020-01-01 00.00.00.zip");
        using (var z = ZipFile.Open(evil, ZipArchiveMode.Create))
        {
            z.CreateEntry("Town.sims3/Town_0x00000000.nhd").Open().Dispose();
            using var o = z.CreateEntry("Town.sims3/../../../evil.txt").Open();
            o.Write("out"u8);
        }
        var bad = SaveCopies.Timeline(docs, s).First(p => p.Path == evil);
        File.WriteAllText(Path.Combine(Saves.BackupDir(docs), "Town 2020-01-02 00.00.00.zip"), "not a zip");
        check(Throws<SetupException>(() => SaveCopies.Restore(docs, s, bad)) && Same(played, Snap(s.Dir)) && !Directory.EnumerateFiles(Path.GetDirectoryName(docs)!, "evil.txt", SearchOption.AllDirectories).Any()
              && SaveCopies.Timeline(docs, s).Count == 5 && Directory.GetFiles(Saves.BackupDir(docs), "*.zip").Length == zips + 2, // (not what an antivirus puts beside one)
            "copies: a copy whose file names point outside the save is refused whole; a file that is not a zip is not offered");
        File.Delete(evil);
        File.Delete(Path.Combine(Saves.BackupDir(docs), "Town 2020-01-02 00.00.00.zip"));

        var back = SaveCopies.Restore(docs, s, line[1]);
        var now = SaveCopies.Timeline(docs, back);
        var keptZip = now.Single(p => p.Note == SaveCopies.BeforeRestore);
        using (var z = ZipFile.OpenRead(keptZip.Path))
            check(Same(first.ToDictionary(x => x.Key, x => x.Value[..64]), Snap(back.Dir).ToDictionary(x => x.Key, x => x.Value[..64])) && Math.Abs((back.LastPlayed - new DateTime(2024, 3, 9, 10, 0, 0)).TotalSeconds) <= 2
                  && new StreamReader(z.GetEntry("Town.sims3/TravelDB.package")!.Open()).ReadToEnd().EndsWith("played on") && keptZip.Bytes == line[3].Bytes
                  && !Directory.Exists(Path.Combine(docs, "Saves", ".apex-work")) && Directory.GetFiles(Saves.BackupDir(docs)).Length == zips + 1,
                "copies: going back to a copy gives its files again, and the save of now is kept as one more copy first");

        var prev = SaveCopies.Restore(docs, back, now.First(p => p.Kind == CopyKind.Game));
        check(Same(older, Snap(prev.Dir)) && Same(older, Snap(game)) && SaveInfo.Of(prev).Worlds[0] == "Uni", "copies: going back to the game's previous version copies it; the game's own copy stays");
        SaveCopies.Restore(docs, prev, line[1]);
    }

    static void Whole(Action<bool, string> check, string docs, string recycled)
    {
        var saves = Path.Combine(docs, "Saves");
        var s = Saves.List(docs).First(x => x.Name == "Town");
        var files = Snap(s.Dir);
        var game = Snap(s.Dir + ".backup");

        // a save the game only has the previous version of
        Directory.Move(Path.Combine(saves, "Town.sims3.backup"), Path.Combine(saves, "Gone.sims3.backup"));
        var lost = SaveCopies.Lost(docs);
        check(lost.Count == 1 && lost[0].Name == "Gone" && SaveInfo.Of(lost[0]).Household == "Davis" && SaveInfo.Photo(lost[0].Dir) is not null && Saves.List(docs).All(x => x.Name != "Gone"),
            "lost: a save that is only a .sims3.backup is found, with its household and picture");
        SaveCopies.FailPoint = p => { if (p == "copy") throw new IOException("stop"); };
        var failed = Throws<IOException>(() => SaveCopies.Rescue(docs, lost[0])) && !Directory.Exists(Path.Combine(saves, "Gone.sims3")) && !Directory.Exists(Path.Combine(saves, ".apex-work"));
        SaveCopies.FailPoint = _ => { };
        // (a crash left its folder with nothing of the save in it: still found, and that folder goes to the Recycle Bin)
        Directory.CreateDirectory(Path.Combine(saves, "Gone.sims3"));
        File.WriteAllText(Path.Combine(saves, "Gone.sims3", "Meta.data.tmp"), "a scan");
        var emptyFound = SaveCopies.Lost(docs).Any(x => x.Name == "Gone") && Saves.List(docs).All(x => x.Name != "Gone");
        // (one that can't be read for a moment is not taken for empty: not listed as lost, and Rescue leaves it as it is)
        var goneDir = new DirectoryInfo(Path.Combine(saves, "Gone.sims3"));
        var goneMeta = Path.Combine(goneDir.FullName, "Meta.data");
        File.WriteAllText(goneMeta, "the save of now");
        var deny = new System.Security.AccessControl.FileSystemAccessRule(System.Security.Principal.WindowsIdentity.GetCurrent().User!,
            System.Security.AccessControl.FileSystemRights.ListDirectory, System.Security.AccessControl.AccessControlType.Deny);
        var acl = goneDir.GetAccessControl();
        acl.AddAccessRule(deny);
        goneDir.SetAccessControl(acl);
        bool unreadable;
        try { unreadable = SaveCopies.Lost(docs).All(x => x.Name != "Gone") && Throws<SetupException>(() => SaveCopies.Rescue(docs, lost[0])); }
        finally { acl.RemoveAccessRule(deny); goneDir.SetAccessControl(acl); }
        check(unreadable && File.ReadAllText(goneMeta) == "the save of now", "lost: a save folder that can't be read for a moment is not offered for rescue, and Rescue leaves it");
        File.Delete(goneMeta);
        var binned = Directory.GetDirectories(recycled).Length;
        var rescued = SaveCopies.Rescue(docs, lost[0]);
        check(failed && emptyFound && Directory.GetDirectories(recycled).Length == binned + 1 && rescued.Name == "Gone" && Same(game, Snap(rescued.Dir)) && Same(game, Snap(lost[0].Dir))
              && SaveCopies.Lost(docs).Count == 0 && Throws<SetupException>(() => SaveCopies.Rescue(docs, lost[0])),
            "lost: it comes back under its own name as a checked copy, also over a folder a crash left empty; the game's copy stays");

        // a save only the launcher's zip still has
        var only = Saves.Backup(rescued, docs);
        var zips = Directory.GetFiles(Saves.BackupDir(docs), "*.zip").Length;
        var there = SaveCopies.Gone(docs).Count;
        Directory.Move(rescued.Dir, rescued.Dir + ".away");
        var gone = SaveCopies.Gone(docs).Where(x => x.Save.Name == "Gone").ToList();
        SaveCopies.FailPoint = p => { if (p == "swap") throw new IOException("stop"); };
        var stopped = Throws<IOException>(() => SaveCopies.Restore(docs, gone[0].Save, gone[0].Point)) && !Directory.Exists(rescued.Dir) && !Directory.Exists(Path.Combine(saves, ".apex-work"));
        SaveCopies.FailPoint = _ => { };
        var revived = SaveCopies.Restore(docs, gone[0].Save, gone[0].Point);
        check(there == 0 && gone.Count == 1 && gone[0].Point.Path == only && stopped && Same(Snap(rescued.Dir + ".away").ToDictionary(x => x.Key, x => x.Value[..64]), Snap(revived.Dir).ToDictionary(x => x.Key, x => x.Value[..64]))
              && SaveCopies.Gone(docs).Count == 0 && Directory.GetFiles(Saves.BackupDir(docs), "*.zip").Length == zips, "gone: a save only a zip still has comes back under its name, and a failure leaves nothing behind");
        Directory.Delete(revived.Dir, true);
        Directory.Move(rescued.Dir + ".away", rescued.Dir);
        File.Delete(only);

        // duplicate
        SaveStars.Keep("Town", [], ["k1"]);
        var twin = SaveCopies.Duplicate(docs, s);
        var named = SaveCopies.Duplicate(docs, s, " Twin ");
        check(twin.Name == "Town (2)" && named.Name == "Twin" && Same(files, Snap(twin.Dir)) && Same(files, Snap(s.Dir)) && !Directory.Exists(twin.Dir + ".backup")
              && SaveStars.Of("Town (2)").Contains("k1") && SaveStars.Of("Town").Contains("k1") && Throws<SetupException>(() => SaveCopies.Duplicate(docs, s, "Gone")),
            "duplicate: a second save with the same files and stars under a free name; a taken name is refused");

        // a save's backups never mix with another's: a name that only backups keep, or a save kept out of the game, is not free
        {
            var left = Path.Combine(Saves.BackupDir(docs), "Ghost 2026-01-02 03.04.05.zip");
            File.WriteAllText(left, "");
            var ghost = Throws<SetupException>(() => SaveCopies.Rename(docs, named, "ghost")) && Throws<SetupException>(() => SaveCopies.Duplicate(docs, s, "Ghost"));
            File.Move(left, Path.Combine(Saves.BackupDir(docs), "Town (3) 2026-01-02 03.04.05.zip"));
            var next = SaveCopies.Duplicate(docs, s);
            check(ghost && next.Name == "Town (4)", "names: one whose backups are kept is not taken by another save, nor by a copy");
            Directory.Delete(next.Dir, true);
            File.Delete(Path.Combine(Saves.BackupDir(docs), "Town (3) 2026-01-02 03.04.05.zip"));
            // the day in a name is the same in every region, and one an older launcher wrote in another calendar takes the file's own
            var was = CultureInfo.CurrentCulture;
            try { CultureInfo.CurrentCulture = new CultureInfo("th-TH"); check(Saves.Stamp(new DateTime(2026, 11, 25, 1, 2, 3)) == "2026-11-25 01.02.03", "names: a Thai, Arabic or Persian Windows writes the same day"); }
            finally { CultureInfo.CurrentCulture = was; }
            foreach (var day in new[] { "2569-11-25 01.02.03", "1405-02-31 01.02.03" })
            {
                var old = Path.Combine(Saves.BackupDir(docs), "Old " + day + ".zip");
                File.WriteAllText(old, "");
                check(SaveCopies.ZipFiles(docs).Single(z => z.Path == old).When == File.GetLastWriteTime(old), "names: a day of another calendar (" + day[..4] + ") takes the file's time");
                File.Delete(old);
            }
        }

        // rename: the folder, the game's copy, the launcher's zips and what it keeps by name
        SaveHealth.Check(docs);
        var g = Gallery.Load();
        Gallery.Info(g, @"C:\shots\a.png").Household = "gone";
        g.Custom.Add(new CustomAlbum { Name = "Trip", Household = "Gone" });
        Gallery.Look(g, "Gone").Font = "Arial";
        g.LastAlbum = "Gone";
        Gallery.Save(g);
        SaveStars.Keep("Gone", [], ["k2"]);
        var zip = Saves.Backup(rescued, docs);
        var refused = new[] { "", "  ", "a/b", @"..\x", "con", "Twin", "twin", new string('n', 200), "x:y" }.All(n => Throws<SetupException>(() => SaveCopies.Rename(docs, rescued, n)));
        SaveCopies.FailPoint = p => { if (p == "move") throw new IOException("stop"); };
        var half = Throws<IOException>(() => SaveCopies.Rename(docs, rescued, "Vila")) && Directory.Exists(rescued.Dir) && Directory.Exists(rescued.Dir + ".backup") && !Directory.Exists(Path.Combine(saves, "Vila.sims3"));
        SaveCopies.FailPoint = _ => { };
        var vila = SaveCopies.Rename(docs, rescued, " Vila ");
        g = Gallery.Load();
        check(refused && half && vila.Name == "Vila" && Same(game, Snap(vila.Dir)) && Same(game, Snap(vila.Dir + ".backup")) && !Directory.Exists(rescued.Dir) && !Directory.Exists(rescued.Dir + ".backup")
              && File.Exists(Path.Combine(Saves.BackupDir(docs), "Vila" + Path.GetFileName(zip)[4..])) && !File.Exists(zip) && SaveCopies.Timeline(docs, vila).Count(p => p.Kind == CopyKind.Launcher) == 1
              && SaveHealth.History("Vila").Count == 1 && SaveHealth.History("Gone").Count == 0 && SaveStars.Of("Vila").Contains("k2") && SaveStars.Of("Gone").Count == 0
              && g.Pictures[@"C:\shots\a.png"].Household == "Vila" && g.Custom[0].Household == "Vila" && g.Albums["Vila"].Font == "Arial" && g.LastAlbum == "Vila",
            "rename: invalid and taken names are refused; the folder, the game's copy, the launcher's copies, the size history, the stars and the Gallery's household follow");
        var cased = SaveCopies.Rename(docs, vila, "VILA");
        check(Directory.GetDirectories(saves).Select(Path.GetFileName).Contains("VILA.sims3") && Directory.GetDirectories(saves).Select(Path.GetFileName).Contains("VILA.sims3.backup") && cased.Name == "VILA"
              && SaveCopies.CleanName(docs, " New name ") == "New name" && Throws<SetupException>(() => SaveCopies.CleanName(docs, "vila")), "rename: only the letters' case can change too");

        // out of the game's sight and back
        var stored = SaveCopies.Store(docs, cased);
        var inSaves = Saves.List(docs).Any(x => x.Name == "VILA") || SaveCopies.Lost(docs).Count > 0;
        var listed = SaveCopies.Stored(docs);
        var withCopy = Directory.Exists(stored.Dir + ".backup");
        Directory.CreateDirectory(Path.Combine(saves, "VILA.sims3.backup")); // (the name was taken meanwhile)
        File.WriteAllText(Path.Combine(saves, "VILA.sims3.backup", "x.nhd"), "another");
        var home = SaveCopies.Unstore(docs, listed[0]);
        check(!inSaves && listed.Count == 1 && stored.Dir == Path.Combine(SaveCopies.StoredDir(docs), "VILA.sims3") && withCopy
              && home.Name == "VILA (2)" && Same(game, Snap(home.Dir)) && Same(game, Snap(home.Dir + ".backup")) && !Directory.Exists(SaveCopies.StoredDir(docs)) && SaveStars.Of("VILA (2)").Contains("k2")
              && File.ReadAllText(Path.Combine(saves, "VILA.sims3.backup", "x.nhd")) == "another",
            "store: a save and the game's copy of it leave the game's sight and come back, under a free name when its own was taken");

        // delete: to the Recycle Bin, whole
        var bin = Directory.GetDirectories(recycled).Length;
        SaveCopies.Delete(home);
        check(!Directory.Exists(home.Dir) && Directory.GetDirectories(recycled).Length == bin + 1 && Directory.Exists(home.Dir + ".backup") && SaveCopies.Lost(docs).Any(x => x.Name == "VILA (2)"),
            "delete: the save goes to the Recycle Bin whole; the game's copy stays and can bring it back");

        // what a change cut short leaves is put right at the next start
        var nhd = Path.Combine(s.Dir, "Town_0x00000000.nhd");
        var travel = Path.Combine(s.Dir, "TravelDB.package");
        File.Move(nhd, nhd + ".apex-old");                        // moved aside, nothing in its place
        File.Copy(travel, travel + ".apex-old");                  // moved aside, the new file in
        File.WriteAllText(Path.Combine(s.Dir, "Uni_0x0e41c954.nhd.apex-new"), "half written");
        var work = Path.Combine(saves, ".apex-work");
        Directory.CreateDirectory(Path.Combine(work, "Twin.sims3.new-1"));
        Directory.Move(named.Dir, Path.Combine(work, "Twin.sims3.old-2"));        // a save moved aside, nothing in its place
        Directory.CreateDirectory(Path.Combine(work, "Town.sims3.old-3"));        // one whose place was taken, and no zip holds
        File.WriteAllText(Path.Combine(work, "Town.sims3.old-3", "x"), "old");
        // (a save left aside whose name looks free, because only the game's copy of it shows)
        var aside = SaveCopies.Lost(docs).First(x => x.Name == "VILA (2)");
        Directory.CreateDirectory(Path.Combine(work, "VILA (2).sims3.old-4"));
        File.WriteAllText(Path.Combine(work, "VILA (2).sims3.old-4", "newer.nhd"), "the save as last played");
        bin = Directory.GetFileSystemEntries(recycled).Length;
        Games.IsRunning = () => true;
        var waited = !SaveCopies.Recover(docs) && File.Exists(nhd + ".apex-old") && Directory.Exists(work);
        Games.IsRunning = () => false;
        var first = Throws<SetupException>(() => SaveCopies.Rescue(docs, aside)) && File.ReadAllText(Path.Combine(saves, "VILA (2).sims3", "newer.nhd")) == "the save as last played";
        var recovered = waited && SaveCopies.Recover(docs) && Same(files, Snap(s.Dir)) && Same(files, Snap(named.Dir)) && !Directory.Exists(work) && Directory.GetFileSystemEntries(recycled).Length == bin + 1;
        var beside = Directory.GetDirectories(saves, "Town (*).sims3").Where(d => File.Exists(Path.Combine(d, "x")) && File.ReadAllText(Path.Combine(d, "x")) == "old").ToList();
        check(recovered && beside.Count == 1,
            "recover: a file or a save left aside goes back when its place is empty, a file to the Recycle Bin and a save beside it under a free name when it is taken; half-made copies go (not while the game runs, and it says it did not run)");
        beside.ForEach(d => Directory.Delete(d, true));
        check(first, "recover: bringing a lost save back puts a save left aside home first, so the game's older copy never takes its place");
    }

    // the automatic backups and how many stay, a zip's name and pin, the mods of the day, another save, the folder, and a
    // zip taken to and from somewhere else
    static void Backups(Action<bool, string> check, string docs, string recycled)
    {
        var choices = Path.Combine(Paths.Data, "backups.json");
        File.Delete(choices);
        Directory.CreateDirectory(Path.Combine(docs, "Mods", "Packages", "Sub"));
        foreach (var m in new[] { "one.package", @"Sub\two.package" }) File.WriteAllText(Path.Combine(docs, "Mods", "Packages", m), "x");
        var (a, b) = (Make(docs, "A"), Make(docs, "B"));
        // (oldest first; two of the same clock tick in the order the launcher has them)
        SavePoint[] Zips(string n) => SaveCopies.Zips(docs, x => x == n).Select(z => z.Point).OrderByDescending(p => p.When).Reverse().ToArray();
        var dir = Saves.BackupDir(docs);
        var beside = Path.GetDirectoryName(docs)!;

        // only the saves chosen for the moment, and only when they changed
        var none = SaveBackups.Run(docs, BackupMoment.Close).Made.Count + SaveBackups.Due(docs, BackupMoment.Close).Count + SaveBackups.Run(docs, BackupMoment.Play).Made.Count + SaveBackups.Run(docs, BackupMoment.Day).Made.Count;
        BackupChoices.Change(c => c.OnClose = true);
        var old = SaveBackups.Run(docs, BackupMoment.Close).Made.Count;
        foreach (var s in new[] { a, b }) File.SetLastWriteTime(Path.Combine(s.Dir, "TravelDB.package"), DateTime.Now.AddMinutes(-1));
        var first = SaveBackups.Run(docs, BackupMoment.Close);
        var again = SaveBackups.Run(docs, BackupMoment.Close);
        check(none + old == 0 && first is { Made.Count: 2, Error: null } && again.Made.Count == 0 && Zips("A") is [{ Note: SaveBackups.AutoClose, Pinned: false, Label: null, Stored: > 0 }]
              && Zips("A")[0].Bytes == SaveInfo.Of(a).Bytes, "backups: none is made until chosen; then when the game closes each save played lately gets one (an old one with none does not), the list of mods not counted as the save; with nothing new there is none");
        foreach (var s in new[] { a, b }) File.SetLastWriteTime(Path.Combine(s.Dir, "TravelDB.package"), DateTime.Now.AddMinutes(1));
        BackupChoices.Change(c => c.Saves["A"] = new() { Off = true });
        Games.IsRunning = () => true;
        var running = SaveBackups.Run(docs, BackupMoment.Close).Made.Count;
        Games.IsRunning = () => false;
        check(running == 0 && SaveBackups.Run(docs, BackupMoment.Close).Made.Select(x => x.Name).SequenceEqual(["B"]), "backups: a save set to none gets none, and nothing is made while the game runs");
        BackupChoices.Change(c => { c.Saves["A"] = new() { Daily = true, Keep = 2 }; c.OnClose = false; });
        var now = BackupChoices.Load();
        check(now.Of("a") == (false, false, true, 2) && now.Of("B") == (false, false, false, 5) && SaveBackups.Due(docs, BackupMoment.Close).Count == 0 && SaveBackups.Due(docs, BackupMoment.Day).Count == 0,
            "backups: a save's own choices win over those of every save, the rest follows them; one a day is one a day");

        // one cut short by a crash is not backed up
        var cut = Make(docs, "Cut");
        File.Delete(Path.Combine(cut.Dir, "Meta.data"));
        File.SetLastWriteTime(Path.Combine(cut.Dir, "TravelDB.package"), DateTime.Now);
        BackupChoices.Change(c => c.Saves["Cut"] = new() { OnClose = true });
        var skipped = SaveBackups.Due(docs, BackupMoment.Close).Count == 1 && SaveBackups.Run(docs, BackupMoment.Close) is { Made.Count: 0, Error: SetupException { Key: SaveBackups.Incomplete } };
        // (and one whose world file stops before its index)
        Meta(Path.Combine(cut.Dir, "Meta.data"), "Town", "Davis", "", 0);
        using (var h = File.OpenWrite(Path.Combine(cut.Dir, "Town_0x00000000.nhd"))) h.SetLength(h.Length - 40);
        File.SetLastWriteTime(Path.Combine(cut.Dir, "TravelDB.package"), DateTime.Now);
        skipped &= SaveBackups.Run(docs, BackupMoment.Close) is { Made.Count: 0, Error: SetupException } && !Directory.GetFiles(Saves.BackupDir(docs), "Cut *.zip").Any();
        Directory.Delete(cut.Dir, true);
        // read while another program writes it: the writer is not stopped, and a torn read is no backup
        var held = Path.Combine(a.Dir, "TravelDB.package");
        using (var w = new FileStream(held, FileMode.Open, FileAccess.ReadWrite, FileShare.Read)) skipped &= File.Exists(Saves.Backup(a, docs));
        check(skipped, "backups: a save cut short is left out and the player is told; a save another program has open for writing is still read");
        // the order is the order they were written in, whatever the clock says in their names; a newest one that no longer
        // opens protects nothing
        var dmg = Make(docs, "Dmg");
        File.SetLastWriteTime(Path.Combine(dmg.Dir, "TravelDB.package"), DateTime.Now.AddMinutes(-1));
        BackupChoices.Change(c => c.Saves["Dmg"] = new() { OnClose = true, Keep = 1 });
        var (z1, z2) = (Saves.Backup(dmg, docs, SaveBackups.AutoClose), Saves.Backup(dmg, docs, SaveBackups.AutoClose));
        var clockBack = Path.Combine(Path.GetDirectoryName(z2)!, "Dmg " + Saves.Stamp(DateTime.Now.AddHours(-1)) + ".zip");
        File.Move(z2, clockBack);
        File.SetLastWriteTimeUtc(clockBack, File.GetLastWriteTimeUtc(z1).AddSeconds(1)); // (not in the same clock tick)
        var order = SaveBackups.Extra(docs, dmg, 3).Select(x => x.Path).SequenceEqual([z1]) && !SaveBackups.Due(docs, BackupMoment.Close).Any(x => x.Name == "Dmg");
        File.Delete(z1);
        File.WriteAllText(clockBack, "not a zip any more");
        order &= SaveBackups.Due(docs, BackupMoment.Close).Any(x => x.Name == "Dmg");
        File.Delete(clockBack);
        Directory.Delete(dmg.Dir, true);
        BackupChoices.Change(c => c.Saves.Remove("Dmg"));
        check(order, "backups: the newest is the one written last even when the clock went back; a newest one that no longer opens does not count, so the save is backed up again");
        SaveBackups.Delete(Zips("A")[^1..]);

        // a name and a pin go in the zip; the zip stays whole and keeps its day
        var p = Zips("A")[0];
        var day = File.GetLastWriteTimeUtc(p.Path);
        SaveBackups.Mark(p, " Antes do casamento é 日\n", true);
        var named = Zips("A")[0];
        SaveBackups.Verify(named);
        SaveBackups.Mark(named, null, true);
        var pinned = Zips("A")[0];
        check(named is { Label: "Antes do casamento é 日", Pinned: true, Note: SaveBackups.AutoClose } && pinned is { Label: null, Pinned: true, Note: SaveBackups.AutoClose } && File.GetLastWriteTimeUtc(p.Path) == day,
            "backups: a name and a pin are kept in the zip, which still opens, and its day stays");

        // the newest of the automatic ones stay; pinned, named and asked-for ones are not counted
        Saves.Backup(a, docs);
        var bin = Directory.GetFiles(recycled).Length;
        for (var i = 0; i < 4; i++) Saves.Backup(a, docs, SaveBackups.AutoDay);
        SaveCopies.Thin(docs, a);
        check(Zips("A").Count(x => x.Note == SaveBackups.AutoDay) == 2 && Zips("A").Any(x => x.Pinned) && Zips("A").Any(x => x.Note is null) && Directory.GetFiles(recycled).Length == bin + 2,
            "backups: of the automatic ones as many stay as chosen; pinned and asked-for ones are not touched");
        // (two written in one clock tick: the later name is the newer one)
        foreach (var x in Zips("A").Where(x => x.Note == SaveBackups.AutoDay)) File.SetLastWriteTimeUtc(x.Path, Zips("A")[^1].Made);
        var over = SaveBackups.Extra(docs, a, 3, limit: 1);
        check(SaveBackups.Extra(docs, a, 3).Count == 0 && over.Count == 2 && over.All(x => SaveBackups.IsAuto(x.Note) && !x.Pinned) && !over.Any(x => x.Path == Zips("A")[^1].Path || x.Path == Zips("B")[^1].Path),
            "backups: past the limit the launcher's own go, never a save's newest, a pinned one or one asked for");

        // the mods of the day
        File.Delete(Path.Combine(docs, "Mods", "Packages", "Sub", "two.package"));
        var gone = SaveBackups.MissingMods(docs, Zips("A")[0]);
        var back = SaveCopies.Restore(docs, a, Zips("A")[0]);
        check(gone.SequenceEqual(["two.package"]) && !File.Exists(Path.Combine(back.Dir, SaveBackups.ModsName)), "backups: the mods that were on that day and are not now are told; the list is not put in the save");

        // as another save; the first one stays
        var was = Snap(back.Dir);
        var other = SaveCopies.RestoreAs(docs, back, Zips("A")[0]);
        check(other.Name == "A (2)" && Same(was, Snap(back.Dir)) && Snap(other.Dir).Count == was.Count, "backups: one opens as another save beside the first");

        // to another folder and back; one that stops moves nothing
        var away = Path.Combine(beside, "Away");
        var here = Snap(dir);
        using (var stop = new CancellationTokenSource())
            check(Throws<OperationCanceledException>(() => SaveBackups.MoveTo(docs, away, (i, _) => { if (i == 1) stop.Cancel(); }, stop.Token)) && Same(here, Snap(dir)) && Snap(away).Count == 0 && Saves.BackupDir(docs) == dir
                  && Throws<SetupException>(() => SaveBackups.MoveTo(docs, Path.Combine(docs, "Saves", "x"))), "backups: a stopped move to another folder moves nothing, and the game's own folders are refused");
        SaveBackups.MoveTo(docs, away);
        var moved = Saves.BackupDir(docs) == away && Same(here, Snap(away)) && !Directory.Exists(dir) && Zips("A").Length > 0;
        var file = Path.Combine(beside, "not-a-folder");
        File.WriteAllText(file, "");
        BackupChoices.Change(c => c.SetFolder(docs, file));
        var refused = Throws<SetupException>(() => Saves.Backup(a, docs));
        BackupChoices.Change(c => c.SetFolder(docs, away));
        // the same folder by another path moves nothing and removes nothing; nor can a folder out of reach
        var link = Path.Combine(beside, "Link");
        System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo("cmd.exe", $"/c mklink /J \"{link}\" \"{away}\"") { CreateNoWindow = true })!.WaitForExit();
        SaveBackups.MoveTo(docs, link);
        var linked = Directory.Exists(link) && Same(here, Snap(away)) && Saves.BackupDir(docs) == link;
        Directory.Delete(link);
        linked &= Throws<SetupException>(() => SaveBackups.MoveTo(docs, null)) && Saves.BackupDir(docs) == link;
        SaveBackups.MoveTo(docs, away, leave: true);
        check(linked && Same(here, Snap(away)) && Saves.BackupDir(docs) == away, "backups: the same folder by a link moves and removes nothing; a folder out of reach is told, not left behind");
        BackupChoices.Change(c => c.SetFolder(docs + "-other", Path.Combine(beside, "Other")));
        check(Throws<SetupException>(() => SaveBackups.MoveTo(docs, Path.Combine(beside, "Other"))), "backups: two games do not share a folder");
        // one held by another program stays listed, as the player's own; and goes with a move or stops it whole
        using (new FileStream(Zips("A")[0].Path, FileMode.Open, FileAccess.Read, FileShare.None))
            check(Zips("A").Length == SaveCopies.ZipFiles(docs).Count(z => z.Name == "A") && !SaveBackups.IsOwn(Zips("A")[0]) && Throws<IOException>(() => SaveBackups.MoveTo(docs, null)) && Saves.BackupDir(docs) == away && !Directory.Exists(dir) | Snap(dir).Count == 0,
                "backups: one another program holds stays listed and protected, and a move stops whole");
        // a different zip of the same name already in the new folder gives way to the one listed; one only read by another
        // program moves too, and the copy that stays behind is counted
        var other2 = Path.Combine(beside, "Other2");
        Directory.CreateDirectory(other2);
        var (firstA, shaA) = (Path.GetFileName(Zips("A")[0].Path), File.ReadAllBytes(Zips("A")[0].Path));
        File.WriteAllText(Path.Combine(other2, firstA), "an older copy");
        var heldB = Zips("B")[0].Path;
        int stayedN;
        using (new FileStream(heldB, FileMode.Open, FileAccess.Read, FileShare.Read)) stayedN = SaveBackups.MoveTo(docs, other2);
        var gaveWay = stayedN == 1 && File.ReadAllBytes(Path.Combine(other2, firstA)).AsSpan().SequenceEqual(shaA) && File.Exists(heldB) && Same(here, Snap(other2));
        check(gaveWay && SaveBackups.MoveTo(docs, away) == 0 && Same(here, Snap(away)) && !Directory.Exists(other2), "backups: a stale copy of the same name gives way, and copies left in use are counted");
        // choices that can't be read remove nothing
        var text = File.ReadAllText(choices);
        File.WriteAllText(choices, "{");
        var kept = Snap(away);
        SaveCopies.Thin(docs, a);
        File.WriteAllText(choices, text);
        check(Same(kept, Snap(away)), "backups: choices that can't be read remove nothing");
        SaveBackups.MoveTo(docs, null);
        check(moved && refused && Saves.BackupDir(docs) == dir && Same(here, Snap(dir)), "backups: they move to the chosen folder and back, each the same; a folder that is not there is told");
        // the folder older versions used, chosen while it still holds zips: those are already there and stay
        SaveBackups.MoveTo(docs, away);
        var legacy = Path.Combine(docs, "Saves backups (Apex Launcher)");
        Directory.CreateDirectory(legacy);
        var oldZip = Path.Combine(legacy, "Old 2020-01-01 10.00.00.zip");
        File.Copy(Zips("A")[0].Path, oldZip);
        SaveBackups.MoveTo(docs, legacy);
        var legacyKept = File.Exists(oldZip) && Snap(legacy).Count == here.Count + 1 && SaveCopies.ZipFiles(docs).Count(z => z.Name == "Old") == 1;
        SaveBackups.MoveTo(docs, null);
        legacyKept &= File.Exists(Path.Combine(dir, Path.GetFileName(oldZip))) && !Directory.Exists(legacy);
        File.Delete(Path.Combine(dir, Path.GetFileName(oldZip)));
        check(legacyKept && Same(here, Snap(dir)), "backups: choosing the folder older versions used keeps the zips already in it, listed once");
        // the chosen folder follows a Documents folder moved elsewhere (its id goes with it), never a copy of one still there
        var docsA = Path.Combine(beside, "DocsA", "The Sims 3");
        Directory.CreateDirectory(docsA);
        ApexSetup.Backups.Of(docsA);
        var chosenMine = Path.Combine(beside, "Mine");
        BackupChoices.Change(c => c.SetFolder(docsA, chosenMine));
        var docsCopy = Path.Combine(beside, "DocsC", "The Sims 3");
        Directory.CreateDirectory(docsCopy);
        File.Copy(Path.Combine(docsA, ApexSetup.Backups.IdFile), Path.Combine(docsCopy, ApexSetup.Backups.IdFile));
        var follows = BackupChoices.Load().FolderOf(docsCopy) is null;
        Directory.Delete(Path.Combine(beside, "DocsC"), true);
        var docsB = Path.Combine(beside, "DocsB", "The Sims 3");
        Directory.CreateDirectory(Path.GetDirectoryName(docsB)!);
        Directory.Move(docsA, docsB);
        follows &= BackupChoices.Load().FolderOf(docsB) == chosenMine;
        BackupChoices.Change(c => c.SetFolder(docsB, null));
        follows &= !BackupChoices.Load().Folders.Values.Contains(chosenMine, StringComparer.OrdinalIgnoreCase);
        check(follows, "backups: the chosen folder follows a Documents folder moved elsewhere, never a copy of one still there");

        // out and in
        var outside = Path.Combine(beside, "out.zip");
        SaveBackups.Export(Zips("B")[0], outside);
        var came = SaveBackups.Import(docs, outside);
        var deep = Path.Combine(beside, "deep.zip");
        using (var z = ZipFile.Open(deep, ZipArchiveMode.Create))
        {
            z.CreateEntry("readme.txt").Open().Dispose();
            foreach (var f in Directory.GetFiles(b.Dir)) z.CreateEntryFromFile(f, "My saves/From a friend.sims3/" + Path.GetFileName(f));
        }
        var friend = SaveBackups.Import(docs, deep);
        var flat = Path.Combine(beside, "Flat.zip");
        using (var z = ZipFile.Open(flat, ZipArchiveMode.Create))
        {
            foreach (var f in Directory.GetFiles(b.Dir)) z.CreateEntryFromFile(f, Path.GetFileName(f));
            using (var w = new StreamWriter(z.CreateEntry(SaveCompanions.Top + "SomeMod/data.txt").Open())) w.Write("a mod's data");
        }
        var flatSave = SaveBackups.Import(docs, flat);
        var flatOk = flatSave.Name == "Flat" && Snap(flatSave.Dir).Count == Snap(b.Dir).Count && !Directory.Exists(Path.Combine(flatSave.Dir, SaveCompanions.Top.TrimEnd('/')));
        File.Delete(flat);
        SaveCopies.Delete(flatSave);
        File.WriteAllText(deep, "no zip");
        var bad = Throws<SetupException>(() => SaveBackups.Import(docs, deep));
        File.Delete(deep);
        using (var z = ZipFile.Open(deep, ZipArchiveMode.Create)) z.CreateEntry("a.txt").Open().Dispose();
        bad &= Throws<SetupException>(() => SaveBackups.Import(docs, deep));
        check(flatOk && came.Name == "B (2)" && friend.Name == "From a friend" && Snap(friend.Dir).Count == Snap(b.Dir).Count && bad && !Directory.Exists(Path.Combine(docs, "Saves", ".apex-work")),
            "backups: one goes out and comes in as a save of its own, a save inside folders or at the top of the zip too (mods' data not in it); a file with no save in it is refused");

        // a damaged one is found, and not restored
        var hurt = Zips("B")[^1];
        var bytes = File.ReadAllBytes(hurt.Path);
        var at = bytes.AsSpan().IndexOf("TravelDB.package"u8) + 40;
        for (var i = 0; i < 24; i++) bytes[at + i] ^= 0x5A;
        File.WriteAllBytes(hurt.Path, bytes);
        was = Snap(b.Dir);
        check(Throws<SetupException>(() => SaveBackups.Verify(hurt)) && Throws<SetupException>(() => SaveCopies.Restore(docs, b, hurt)) && Same(was, Snap(b.Dir)), "backups: a damaged one is told, and restoring it changes nothing");

        // a renamed save keeps its own choices
        SaveCopies.Rename(docs, Saves.List(docs).First(x => x.Name == "A"), "Z");
        check(BackupChoices.Load().Saves.TryGetValue("Z", out var mine) && mine.Keep == 2 && !BackupChoices.Load().Saves.ContainsKey("A"), "backups: a renamed save keeps its own choices");
        SaveBackups.Delete(Zips("Z"));
        // the game's previous version: of a save that is there it stays, of one that is gone it goes
        var zz = Saves.List(docs).First(x => x.Name == "Z");
        Directory.CreateDirectory(zz.Dir + ".backup");
        File.Copy(Path.Combine(zz.Dir, "Meta.data"), Path.Combine(zz.Dir + ".backup", "Meta.data"));
        var game = new SavePoint(CopyKind.Game, zz.Dir + ".backup", DateTime.Now, 1, null);
        SaveBackups.Delete([game]);
        var stays = Directory.Exists(game.Path);
        Directory.Delete(zz.Dir, true);
        SaveBackups.Delete([game]);
        check(stays && !Directory.Exists(game.Path), "backups: the game's previous version goes only when its save is gone");
        check(Zips("Z").Length == 0, "backups: the ones chosen go");
        File.Delete(choices);
    }

    // two saves with one name, one of them out of the game: what the launcher keeps by name stays with the one that keeps
    // the name. And the launcher's own copies do not pile up.
    static void Namesakes(Action<bool, string> check, string docs, string recycled)
    {
        var kept = SaveCopies.StoredDir(docs);
        int Zips(string name) => Directory.Exists(Saves.BackupDir(docs)) ? Directory.GetFiles(Saves.BackupDir(docs), name + " 20*.zip").Length : 0;

        // put back in the game while a newer save has its name
        var old = Make(docs, "Smith");
        SaveStars.Keep("Smith", [], ["old-star"]);
        Saves.Backup(old, docs);
        SaveCopies.Store(docs, old);
        var live = Make(docs, "Smith");
        File.AppendAllText(Path.Combine(live.Dir, "TravelDB.package"), "another family");
        live = Saves.List(docs).First(x => x.Name == "Smith");
        SaveStars.Keep("Smith", [], ["new-star"]);
        Saves.Backup(live, docs);
        SaveHealth.Check(docs);
        var back = SaveCopies.Unstore(docs, SaveCopies.Stored(docs)[0]);
        check(back.Name == "Smith (2)" && Zips("Smith") == 2 && Zips("Smith (2)") == 0 && SaveCopies.Timeline(docs, live).Count(p => p.Kind == CopyKind.Launcher) == 2
              && SaveStars.Of("Smith").SetEquals(["old-star", "new-star"]) && SaveStars.Of("Smith (2)").Contains("old-star")
              && SaveHealth.History("Smith").Count == 1 && SaveHealth.History("Smith (2)").Count == 0 && !Directory.Exists(kept),
            "namesakes: a save put back under a free name leaves the copies, the stars and the history of the save that has its name; its own stars come with it");

        // a free name is not one whose save is gone and left its backups
        var lost = Make(docs, "Jones (2)");
        Saves.Backup(lost, docs);
        SaveCopies.Delete(lost);
        SaveCopies.Store(docs, Make(docs, "Jones"));
        Make(docs, "Jones");
        var jones = SaveCopies.Unstore(docs, SaveCopies.Stored(docs).Single(x => x.Name == "Jones"));
        check(jones.Name == "Jones (3)" && SaveCopies.Gone(docs).Any(g => g.Save.Name == "Jones (2)") && SaveCopies.Timeline(docs, jones).All(p => p.Kind != CopyKind.Launcher),
            "namesakes: a save put back under a free name never takes the backups of one that is gone");

        // renamed while a save out of the game has its name; kept out while one there has its name
        var r1 = Make(docs, "R");
        Directory.CreateDirectory(r1.Dir + ".backup");
        File.WriteAllText(Path.Combine(r1.Dir + ".backup", "x.nhd"), "the game's copy");
        SaveStars.Keep("R", [], ["r-star"]);
        Saves.Backup(r1, docs);
        r1 = SaveCopies.Store(docs, r1);
        var r2 = SaveCopies.Rename(docs, Make(docs, "R"), "R new");
        var renamed = r2.Name == "R new" && Zips("R") == 1 && Zips("R new") == 0 && SaveStars.Of("R").Contains("r-star") && SaveStars.Of("R new").Contains("r-star");
        var r3 = Make(docs, "R");
        SaveStars.Keep("R", [], ["third"]);
        r3 = SaveCopies.Store(docs, r3);
        check(renamed && r3.Name == "R (2)" && Zips("R") == 1 && Zips("R (2)") == 0 && SaveStars.Of("R").Contains("third") && SaveStars.Of("R (2)").Contains("third"),
            "namesakes: the same when a save is renamed, or kept out of the game, while another one has its name");

        // renamed while another program reads one of its backups: the others follow it
        var held = Make(docs, "Held");
        var three = new[] { Saves.Backup(held, docs), Saves.Backup(held, docs), Saves.Backup(held, docs) }.Order().ToArray();
        var wait = Fs.RetryDelay;
        Fs.RetryDelay = TimeSpan.Zero;
        using (new FileStream(three[0], FileMode.Open, FileAccess.Read, FileShare.Read)) SaveCopies.Rename(docs, held, "Held on");
        Fs.RetryDelay = wait;
        check(Zips("Held on") == 2 && Zips("Held") == 1 && File.Exists(three[0]), "names: a backup in use does not keep the others from following a renamed save");

        // a save out of the game is deleted with the game's copy of it; the last one takes the folder with it
        SaveCopies.Delete(r1);
        var gone = !Directory.Exists(r1.Dir) && !Directory.Exists(r1.Dir + ".backup") && SaveCopies.Stored(docs).Count == 1 && Directory.Exists(kept);
        var again = SaveCopies.Store(docs, Make(docs, "R"));
        SaveCopies.Delete(again);
        SaveCopies.Delete(r3);
        check(gone && again.Name == "R" && !Directory.Exists(kept), "delete: a save kept out of the game goes with the game's copy of it, so its name is free again there; the empty folder goes too");

        // the launcher's own copies: the newest three of a save stay, and the one holding its newest play; the ones the
        // player made all stay
        var asked = SaveCopies.Timeline(docs, live).First(p => p.Kind == CopyKind.Launcher);
        File.SetLastWriteTime(Path.Combine(live.Dir, "TravelDB.package"), DateTime.Now.AddMinutes(1));
        var bin = Directory.GetFiles(recycled).Length;
        live = SaveCopies.Restore(docs, live, asked);
        var head = SaveCopies.Timeline(docs, live).Single(p => p.Note == SaveCopies.BeforeRestore).Path;
        for (var i = 0; i < 4; i++) live = SaveCopies.Restore(docs, live, asked);
        var line = SaveCopies.Timeline(docs, live);
        check(line.Count(p => p.Note == SaveCopies.BeforeRestore) == 4 && File.Exists(head) && line.Count(p => p.Kind == CopyKind.Launcher && p.Note is null) == 2 && Zips("Smith") == 6 && Directory.GetFiles(recycled).Length == bin + 1,
            "copies: of the ones the launcher makes by itself the newest three of a save stay, and the one made before going back holds the newest play and stays; older ones go to the Recycle Bin; a copy the player made is never removed");
    }

    // a failure at every step of every change to a save leaves it, its copies and the folders around it as they were
    static bool Fuzz(string docs, Save s, CleanParts parts)
    {
        var copy = s.Dir + ".backup";
        Directory.CreateDirectory(copy);
        File.WriteAllText(Path.Combine(copy, "x.nhd"), "the game's copy");
        var zip = Saves.Backup(s, docs);
        var point = SaveCopies.Timeline(docs, s).First(p => p.Path == zip);
        var plan = SaveClean.Plan(docs, s, parts);
        var ok = true;
        void Fails(string what, string[] steps, Action act)
        {
            var before = Snap(docs);
            var dirs = Directory.GetDirectories(docs, "*", SearchOption.AllDirectories).Length;
            foreach (var at in steps)
            {
                SaveClean.FailPoint = SaveCopies.FailPoint = p => { if (p == at) throw new IOException("stop at " + at); };
                var held = Throws<IOException>(act);
                SaveClean.FailPoint = SaveCopies.FailPoint = _ => { };
                held = held && Same(before, Snap(docs)) && Directory.GetDirectories(docs, "*", SearchOption.AllDirectories).Length == dirs && SaveCopies.Recover(docs) && Same(before, Snap(docs));
                if (!held) Console.WriteLine($"     {s.Name}: {what} stopped at {at} left something changed");
                ok &= held;
            }
        }
        if (plan.CanRun) Fails("clean", ["copy", "write", "verify", "swap", "finish"], () => SaveClean.Run(plan));
        Fails("restore", ["extract", "swap"], () => SaveCopies.Restore(docs, s, point));
        Fails("rename", ["move"], () => SaveCopies.Rename(docs, s, "Fuzz name"));
        Fails("duplicate", ["copy"], () => SaveCopies.Duplicate(docs, s));
        Fails("rescue", ["copy"], () => SaveCopies.Rescue(docs, new Save(copy, "Fuzz ghost", s.LastPlayed)));
        Fails("store", ["move"], () => SaveCopies.Store(docs, s));
        // and each one done and undone gives the same files again
        var whole = Snap(docs);
        var stored = SaveCopies.Store(docs, s);
        Fails("put back", ["move"], () => SaveCopies.Unstore(docs, stored));
        var home = SaveCopies.Unstore(docs, stored);
        ok &= home.Dir == s.Dir && Same(whole, Snap(docs));
        ok &= SaveCopies.Rename(docs, SaveCopies.Rename(docs, home, "Fuzz name"), s.Name).Dir == s.Dir && Same(whole, Snap(docs));
        var files = Snap(s.Dir);
        ok &= Same(files.ToDictionary(x => x.Key, x => x.Value[..64]), Snap(SaveCopies.Restore(docs, home, point).Dir).ToDictionary(x => x.Key, x => x.Value[..64]));
        return ok;
    }

    // Data a mod keeps for each save outside Saves, declared in Save companions (Apex Launcher): backups, restore, rename,
    // duplicate, delete, export and import carry it; a declaration that points into Saves or Mods, or a zip whose names
    // leave the place, writes nothing.
    static void Companions(Action<bool, string> check, string docs, string recycled)
    {
        var decl = SaveCompanions.DeclDir(docs);
        Directory.CreateDirectory(decl);
        const string Good = """{ "paths": ["ModData/pages/{key}", "ModData/far/{key}.far"], "key": { "allowed": "A-Za-z0-9._-", "replace": "_", "maxLength": 100 } }""";
        File.WriteAllText(Path.Combine(decl, "pages.json"), Good);
        File.WriteAllText(Path.Combine(decl, "insaves.json"), """{ "paths": ["Saves/{key}", "Saves backups (Apex Launcher)/{key}"] }""");
        File.WriteAllText(Path.Combine(decl, "outside.json"), """{ "paths": ["../{key}"] }""");
        File.WriteAllText(Path.Combine(decl, "nokey.json"), """{ "paths": ["ModData/all"] }""");
        File.WriteAllText(Path.Combine(decl, "broken.json"), "{ paths");
        File.WriteAllText(Path.Combine(decl, "overlap.json"), """{ "paths": ["ModData/o/{key}", "ModData/o/{key}/x.dat"] }""");
        File.WriteAllText(Path.Combine(decl, "badkey.json"), """{ "paths": ["ModData/bk/{key}"], "key": { "allowed": "a](x+)+y[" } }""");
        File.WriteAllText(Path.Combine(decl, "nullpath.json"), """{ "paths": [null] }""");
        File.WriteAllText(Path.Combine(decl, "...json"), Good);
        var logged = new List<string>();
        var oldLog = Engine.Log;
        Engine.Log = e => logged.Add(e.Message);
        try
        {
            var of = SaveCompanions.Of(docs);
            check(of.Count == 1 && of[0].Mod == "pages" && logged.Count(l => l.StartsWith("save companion")) == 8,
                "companions: only a declaration with {key} in places outside Saves and Mods, none inside another, a plain key.allowed, text paths and a plain mod name is used; the rest are logged");

            string Pages(string key) => Path.Combine(docs, "ModData", "pages", key);
            string Far(string key) => Path.Combine(docs, "ModData", "far", key + ".far");
            Dictionary<string, string> Data(string key) => Directory.Exists(Pages(key))
                ? Directory.EnumerateFiles(Pages(key), "*", SearchOption.AllDirectories).ToDictionary(f => Path.GetRelativePath(Pages(key), f), Sha, StringComparer.OrdinalIgnoreCase)
                    .Append(new("far", File.Exists(Far(key)) ? Sha(Far(key)) : "-")).ToDictionary(x => x.Key, x => x.Value)
                : new() { ["far"] = File.Exists(Far(key)) ? Sha(Far(key)) : "-" };
            void Write(string path, string text) { Directory.CreateDirectory(Path.GetDirectoryName(path)!); File.WriteAllText(path, text); }

            var s = Make(docs, "Town");
            Write(Path.Combine(Pages("Town.sims3"), "a.page"), "page a");
            Write(Path.Combine(Pages("Town.sims3"), "sub", "b.page"), "page b");
            Write(Far("Town.sims3"), "far sims");
            var was = Data("Town.sims3");

            // a backup holds them beside the save's folder, and the backup still checks and lists as before
            var zip = Saves.Backup(s, docs);
            using (var z = ZipFile.OpenRead(zip))
                check(z.GetEntry("apex-companions/pages/ModData/pages/{key}/a.page") is not null && z.GetEntry("apex-companions/pages/ModData/pages/{key}/sub/b.page") is not null
                      && z.GetEntry("apex-companions/pages/ModData/far/{key}.far") is not null && z.Entries.Any(e => e.FullName == "Town.sims3/Meta.data"),
                    "companions: a backup holds the save's folder and each declared place under apex-companions/<mod>/");
            var point = SaveCopies.Timeline(docs, s).First(p => p.Path == zip);
            var verified = !Throws<SetupException>(() => SaveBackups.Verify(point));

            // a mod's file that can't be read (the game holds it) leaves that mod out of the backup, named in it; the save is in
            string held;
            using (new FileStream(Path.Combine(Pages("Town.sims3"), "a.page"), FileMode.Open, FileAccess.ReadWrite, FileShare.None)) held = Saves.Backup(s, docs);
            using (var z = ZipFile.OpenRead(held))
                check(!z.Entries.Any(e => e.FullName.StartsWith("apex-companions/")) && z.Entries.Any(e => e.FullName == "Town.sims3/Meta.data")
                      && SaveCopies.Timeline(docs, s).First(p => p.Path == held).Left == "pages" && logged.Any(l => l.Contains("pages: left out of the backup")),
                    "companions: a mod's file that can't be read leaves that mod out of the backup, which says so, and the backup is still made");
            File.Delete(held);

            // restore over the save: the data goes back to that day; what was there is in the "before restoring" backup
            File.WriteAllText(Path.Combine(Pages("Town.sims3"), "a.page"), "page a, later");
            Write(Path.Combine(Pages("Town.sims3"), "c.page"), "page c, later");
            File.Delete(Far("Town.sims3"));
            var later = Data("Town.sims3");
            s = SaveCopies.Restore(docs, s, point);
            var before = SaveCopies.Timeline(docs, s).First(p => p.Note == SaveCopies.BeforeRestore);
            using (var z = ZipFile.OpenRead(before.Path)) verified &= z.GetEntry("apex-companions/pages/ModData/pages/{key}/c.page") is not null;
            check(verified && Same(was, Data("Town.sims3")) && !Directory.Exists(Path.Combine(decl, ".apex-work")) && Directory.GetFiles(Path.Combine(docs, "ModData", "pages")).Length == 0
                  && Directory.GetDirectories(Path.Combine(docs, "ModData", "pages")).Length == 1,
                "companions: a restore puts the data back as it was, and the data it replaced is in the backup made before it");
            s = SaveCopies.Restore(docs, s, before);
            check(Same(later, Data("Town.sims3")), "companions: Undo of the restore brings the later data back");
            s = SaveCopies.Restore(docs, s, point);

            // a backup made before the mod declared anything leaves its data as it is
            File.Move(Path.Combine(decl, "pages.json"), Path.Combine(decl, "pages.off"));
            var plain = Saves.Backup(s, docs);
            File.Move(Path.Combine(decl, "pages.off"), Path.Combine(decl, "pages.json"));
            File.WriteAllText(Path.Combine(Pages("Town.sims3"), "a.page"), "page a, newer");
            var newer = Data("Town.sims3");
            s = SaveCopies.Restore(docs, s, SaveCopies.Timeline(docs, s).First(p => p.Path == plain));
            check(Same(newer, Data("Town.sims3")), "companions: a backup without the data leaves the data there as it is");
            s = SaveCopies.Restore(docs, s, point);

            // opened as another save: its own copy under its own key ("Town (2).sims3" -> "Town__2_.sims3")
            var other = SaveCopies.RestoreAs(docs, s, point);
            check(other.Name == "Town (2)" && Same(was, Data("Town__2_.sims3")) && Same(was, Data("Town.sims3")), "companions: a backup opened as another save gets its own copy of the data");

            // rename moves it, duplicate copies it, delete recycles only the deleted save's
            var renamed = SaveCopies.Rename(docs, other, "Harbour");
            check(Same(was, Data("Harbour.sims3")) && !Directory.Exists(Pages("Town__2_.sims3")) && !File.Exists(Far("Town__2_.sims3")), "companions: a rename moves the data to the new key");
            var twin = SaveCopies.Duplicate(docs, renamed, "Twin");
            check(Same(was, Data("Twin.sims3")) && Same(was, Data("Harbour.sims3")), "companions: a duplicate gets its own copy");
            var bin = Directory.GetFileSystemEntries(recycled).Length;
            SaveCopies.Delete(twin);
            check(!Directory.Exists(Pages("Twin.sims3")) && !File.Exists(Far("Twin.sims3")) && Directory.GetFileSystemEntries(recycled).Length == bin + 3 && Same(was, Data("Harbour.sims3")),
                "companions: a deleted save's data goes to the Recycle Bin with it; the other saves' stays");

            // two names one key rule makes alike share the place: deleting or renaming one leaves it to the other
            var (one, two) = (Make(docs, "a b"), Make(docs, "a_b"));
            Write(Path.Combine(Pages("a_b.sims3"), "a.page"), "shared");
            SaveCopies.Delete(one);
            var kept = Directory.Exists(Pages("a_b.sims3"));
            SaveCopies.Rename(docs, SaveCopies.Duplicate(docs, two, "a+b"), "Third");
            check(kept && Directory.Exists(Pages("a_b.sims3")) && !Directory.Exists(Pages("Third.sims3")), "companions: data two saves share is never deleted or moved away from one of them");

            // what a replace cut short set aside: back when its place is empty, to the Recycle Bin when the new data is there
            var aside = Pages("Lost.sims3") + ".apex-old-" + new string('a', 32);
            Write(Path.Combine(aside, "a.page"), "lost");
            var stale = Far("Done.sims3") + ".apex-old-" + new string('b', 32);
            Write(stale, "old far");
            Write(Far("Done.sims3"), "new far");
            check(SaveCopies.Recover(docs) && File.ReadAllText(Path.Combine(Pages("Lost.sims3"), "a.page")) == "lost" && !Directory.Exists(aside) && !File.Exists(stale)
                  && File.ReadAllText(Far("Done.sims3")) == "new far",
                "companions: at start, data a cut-short replace set aside goes back to its empty place, or to the Recycle Bin");

            // export and import: across machines the data arrives with the save; an import never writes over another's
            var export = Path.Combine(Path.GetDirectoryName(docs)!, "town-export.zip");
            SaveBackups.Export(SaveCopies.Timeline(docs, s).Last(), export);
            var docs2 = Path.Combine(Path.GetDirectoryName(docs)!, "DocsOther");
            Directory.CreateDirectory(SaveCompanions.DeclDir(docs2));
            File.WriteAllText(Path.Combine(SaveCompanions.DeclDir(docs2), "pages.json"), Good);
            var arrived = SaveBackups.Import(docs2, export);
            var data2 = Directory.EnumerateFiles(Path.Combine(docs2, "ModData", "pages", "Town.sims3"), "*", SearchOption.AllDirectories).Count();
            var here = SaveBackups.Import(docs, export);
            check(arrived.Name == "Town" && data2 == 2 && File.Exists(Path.Combine(docs2, "ModData", "far", "Town.sims3.far")) && here.Name == "Town (2)" && Same(was, Data("Town__2_.sims3")) && Same(was, Data("Town.sims3")),
                "companions: an exported save imported elsewhere brings its data, under the key of the name it gets");

            // a zip from anywhere: names that leave the place, or a mod not declared here, write nothing
            var evil = Path.Combine(Path.GetDirectoryName(docs)!, "evil.zip");
            using (var z = ZipFile.Open(evil, ZipArchiveMode.Create))
            {
                foreach (var f in Directory.EnumerateFiles(s.Dir)) z.CreateEntryFromFile(f, "Evil.sims3/" + Path.GetFileName(f));
                using (var o = new StreamWriter(z.CreateEntry("apex-companions/other/ModData/x/{key}/y.txt").Open())) o.Write("x");
                using (var o = new StreamWriter(z.CreateEntry("apex-companions/pages/ModData/pages/{key}/../../../../../../../../escaped.txt").Open())) o.Write("x");
            }
            var evilSave = SaveBackups.Import(docs, evil);
            check(evilSave.Name == "Evil" && !File.Exists(Path.Combine(Path.GetDirectoryName(docs)!, "escaped.txt")) && !File.Exists(Path.Combine(docs, "escaped.txt")) && !Directory.Exists(Pages("Evil.sims3"))
                  && !Directory.Exists(Path.Combine(docs, "ModData", "x")) && !Directory.Exists(Path.Combine(decl, ".apex-work")),
                "companions: an imported zip whose names leave the place, or that holds an undeclared mod's data, writes none of it");

            // a restore whose mods' data can't be laid out still brings the save's own files back, the mods' data left as it is
            var bad = Saves.Backup(s, docs);
            using (var z = ZipFile.Open(bad, ZipArchiveMode.Update))
                using (var o = new StreamWriter(z.CreateEntry("apex-companions/pages/../../outside.txt").Open())) o.Write("x");
            var dataNow = Data("Town.sims3");
            File.WriteAllText(Path.Combine(s.Dir, "Meta.data"), "changed after the backup");
            s = SaveCopies.Restore(docs, s, SaveCopies.Timeline(docs, s).First(p => p.Path == bad));
            check(File.ReadAllText(Path.Combine(s.Dir, "Meta.data")) != "changed after the backup" && Same(dataNow, Data("Town.sims3")) && !Directory.Exists(Path.Combine(decl, ".apex-work")),
                "companions: a restore whose mods' data is damaged still restores the save and leaves the mods' data as it is");

            // a duplicate into a place a gone save left: the leftover goes to the Recycle Bin, the copy is whole and nothing half-made stays
            Write(Path.Combine(Pages("Orphan.sims3"), "stale.page"), "a gone save's");
            SaveCopies.Duplicate(docs, s, "Orphan");
            check(Same(Data("Town.sims3"), Data("Orphan.sims3")) && !File.Exists(Path.Combine(Pages("Orphan.sims3"), "stale.page"))
                  && !Directory.EnumerateFileSystemEntries(Path.Combine(docs, "ModData"), "*.apex-*", SearchOption.AllDirectories).Any(),
                "companions: a duplicate replaces a gone save's leftover data with a whole copy of its own");

            // a copy cut short is never taken for the data: at start it goes to the Recycle Bin and what was set aside comes back
            var half = Pages("Half.sims3") + ".apex-new-" + new string('c', 32);
            Write(Path.Combine(half, "a.page"), "part");
            Write(Path.Combine(Pages("Half.sims3") + ".apex-old-" + new string('d', 32), "a.page"), "whole");
            check(SaveCopies.Recover(docs) && !Directory.Exists(half) && File.ReadAllText(Path.Combine(Pages("Half.sims3"), "a.page")) == "whole",
                "companions: at start, a copy cut short goes to the Recycle Bin and the data set aside comes back to its place");

            // a save the game still keeps the previous version of keeps its data and experience; one gone for good loses both
            var gone = Make(docs, "Gone");
            Directory.CreateDirectory(gone.Dir + ".backup");
            foreach (var f in Directory.EnumerateFiles(gone.Dir)) File.Copy(f, Path.Combine(gone.Dir + ".backup", Path.GetFileName(f)));
            Write(Path.Combine(Pages("Gone.sims3"), "a.page"), "gone's");
            SaveExperiences.Set("Gone", new SaveExperience { ModProfile = "Vanilla" });
            SaveCopies.Delete(gone);
            var lostKeeps = Directory.Exists(Pages("Gone.sims3")) && SaveExperiences.Of("Gone").ModProfile == "Vanilla";
            SaveCopies.Delete(SaveCopies.Lost(docs).First(l => l.Name == "Gone"));
            check(lostKeeps && !Directory.Exists(Pages("Gone.sims3")) && SaveExperiences.Of("Gone").Empty,
                "companions: a deleted save's .backup keeps its mods' data and experience for a rescue; deleting that too lets both go");
            var zipped = Make(docs, "Zipped");
            Saves.Backup(zipped, docs);
            SaveExperiences.Set("Zipped", new SaveExperience { ModProfile = "Mine" });
            SaveCopies.Delete(zipped);
            check(SaveExperiences.Of("Zipped").ModProfile == "Mine", "companions: a deleted save whose zips are kept keeps its experience for when it comes back");

            // a key rule that turns a save's name into Saves or Mods gives that save no place: nothing of the game's is touched
            File.WriteAllText(Path.Combine(decl, "upper.json"), """{ "paths": ["{key}"], "key": { "allowed": "A-Z", "replace": "" } }""");
            Write(Path.Combine(docs, "Mods", "keep.package"), "a mod");
            var caps = Make(docs, "SAVES");
            var mods = Make(docs, "MODS");
            var capsZip = Saves.Backup(caps, docs);
            bool capsEmpty;
            using (var z = ZipFile.OpenRead(capsZip)) capsEmpty = !z.Entries.Any(e => e.FullName.StartsWith("apex-companions/upper/"));
            SaveCopies.Delete(caps);
            SaveCopies.Delete(mods);
            check(capsEmpty && Directory.Exists(s.Dir) && File.Exists(Path.Combine(docs, "Mods", "keep.package")),
                "companions: a save whose key would name Saves or Mods has no place, so its backup and delete leave those folders alone");
            File.Delete(Path.Combine(decl, "upper.json"));
        }
        finally { Engine.Log = oldLog; }
    }

    // every save of a real Saves folder (a COPY: it is only read), each copied to the temporary folder first
    static void Real(Action<bool, string> check, string from, string root, string recycled)
    {
        var docs = Path.Combine(root, "Docs");
        var saves = Path.Combine(docs, "Saves");
        string Mb(long b) => (b / 1048576.0).ToString("0.00");
        var parts = new[] { CleanParts.Portraits, CleanParts.Thumbnails, CleanParts.RepeatedMemories, CleanParts.Memories, CleanParts.Generated };
        var everything = parts.Aggregate((a, b) => a | b);
        Console.WriteLine("REAL save | size MB | unused | portraits | thumbnails | repeated memories | memories | generated | all MB (n: count)");
        foreach (var src in Directory.GetDirectories(from).OrderBy(d => d))
        {
            var name = Path.GetFileName(src).Replace(".sims3.backup", " (game copy)").Replace(".sims3", "");
            var dir = Path.Combine(saves, name + ".sims3");
            Directory.CreateDirectory(dir);
            foreach (var f in Directory.GetFiles(src)) File.Copy(f, Path.Combine(dir, Path.GetFileName(f)));
            var s = Saves.List(docs).First(x => x.Dir == dir);
            var before = Snap(dir);
            var info = SaveInfo.Of(s);
            var photo = Saves.Photo(s);

            // 1. every package rewritten with nothing removed: the same resources, and which bytes differ
            long same = 0, differ = 0, diffBytes = 0, headBytes = 0;
            var ok = true;
            foreach (var f in Directory.GetFiles(dir).Where(f => !f.EndsWith(".dat")))
            {
                var to = Path.Combine(root, "rewrite.tmp");
                File.Delete(to);
                SaveClean.Rewrite(f, to);
                byte[] a = File.ReadAllBytes(f), b = File.ReadAllBytes(to);
                if (a.AsSpan().SequenceEqual(b)) same++;
                else
                {
                    differ++;
                    diffBytes += a.Length - b.Length;
                    for (var i = 0; i < 96; i++) if (a[i] != b[i]) headBytes++;
                    for (var i = 0; i < 96; i++) ok &= a[i] == b[i] || i is >= 36 and < 40 or >= 44 and < 48 or >= 64 and < 68;
                }
                var ea = ModConflicts.Package.Open(f).Entries;
                var eb = ModConflicts.Package.Open(to).Entries;
                ok &= ea.Count == eb.Count && b.Length == 96 + ea.Select(e => (e.Offset, e.FileSize)).Distinct().Sum(e => (long)e.FileSize) + BinaryPrimitives.ReadInt32LittleEndian(a.AsSpan(44));
                for (var i = 0; i < ea.Count && ok; i++)
                    ok &= ea[i] with { Offset = 0 } == eb[i] with { Offset = 0 } && a.AsSpan((int)ea[i].Offset, ea[i].FileSize).SequenceEqual(b.AsSpan((int)eb[i].Offset, eb[i].FileSize));
                File.Delete(to);
            }
            check(ok, $"REAL {name}: a rewrite with nothing removed keeps every resource and index field ({same} files byte-identical, {differ} differ: {diffBytes} unused bytes gone, {headBytes} header bytes for the index's new place)");

            // 2. what each choice frees, and the clean of everything against its plan
            var clock = System.Diagnostics.Stopwatch.StartNew();
            var c = SaveContents.Read(dir);
            var read = clock.ElapsedMilliseconds;
            c.MemoryGroups();
            var grouped = clock.ElapsedMilliseconds - read;
            // APEX_SAVES_REAL_PICS=<folder>: a few pictures of each save as PNG files, to look at
            if (Environment.GetEnvironmentVariable("APEX_SAVES_REAL_PICS") is { Length: > 0 } pics)
            {
                SaveContents.Export(name, new[] { SaveKind.Memory, SaveKind.Generated, SaveKind.Portrait, SaveKind.LotThumbnail, SaveKind.HouseholdPicture }.SelectMany(k => c.Items(k).Take(2)), pics);
                if (c.Items(SaveKind.Memory).FirstOrDefault() is { Size: > 0 } m && SaveContents.Png(m, 128) is { } small) File.WriteAllBytes(Path.Combine(pics, name + " small.png"), small);
            }
            var none = SaveClean.Plan(docs, s, CleanParts.None, contents: c);
            var each = parts.Select(p => SaveClean.Plan(docs, s, p, contents: c)).ToList();
            var all = SaveClean.Plan(docs, s, everything, contents: c);
            Console.WriteLine($"REAL {name} | {Mb(none.Before)} | {Mb(none.DeadBytes)} | " + string.Join(" | ", parts.Select((p, i) => $"{Mb(each[i].After)} (n {none.Gains[p].Count})")) + $" | {Mb(all.After)}"
                + $" | {info.Household}, {string.Join(" + ", info.Worlds)}, photo {(photo is null ? "none" : photo.Length + " B")}, memories {c.Of(SaveKind.Memory).Count} in {c.MemoryGroups().Count} pictures, ExportDB unused {Mb(c.Files.Where(f => f.Path.EndsWith("ExportDB.package")).Sum(f => f.DeadBytes))}, read in {read} ms, memories compared in {grouped} ms");
            ok = each.Select((p, i) => p.After == none.After - none.Gains[parts[i]].Bytes).All(x => x) && all.After == none.After - parts.Sum(p => none.Gains[p].Bytes);
            var game = Resources(dir, k => k is SaveKind.Game or SaveKind.LotTexture);
            if (all.CanRun)
            {
                var r = SaveClean.Run(all);
                var after = SaveContents.Read(dir);
                var left = Resources(dir, k => k is SaveKind.Game or SaveKind.LotTexture);
                ok &= after.Bytes == all.After && after.DeadBytes == 0 && Same(game, left) && after.Of(SaveKind.Portrait).Count + after.Of(SaveKind.Memory).Count + after.Of(SaveKind.LotThumbnail).Count + after.Of(SaveKind.Generated).Count == 0
                      && after.Of(SaveKind.HouseholdPicture).Count == (c.OwnPicture == 0 ? c.Of(SaveKind.HouseholdPicture).Count : c.Items(SaveKind.HouseholdPicture).Count(i => i.Instance == c.OwnPicture))
                      && (photo is null ? Saves.Photo(s) is null : Saves.Photo(s)!.AsSpan().SequenceEqual(photo)) && Saves.List(docs).First(x => x.Dir == dir).LastPlayed == s.LastPlayed;
                var undone = SaveClean.Undo(docs, r);
                ok &= Same(before.ToDictionary(x => x.Key, x => x.Value[..64]), Snap(undone.Dir).ToDictionary(x => x.Key, x => x.Value[..64]));
            }
            check(ok, $"REAL {name}: the plan is exact for every choice; cleaned of everything, each game resource and lot texture and its own household picture are as they were; undo brings every file back identical");
            check(Fuzz(docs, Saves.List(docs).First(x => x.Dir == dir), everything), $"REAL {name}: clean, go back, rename, duplicate, rescue, keep out and put back, each stopped at every step, leave everything as it was; done and undone they give the same files");
            Directory.Delete(docs, true);
            foreach (var d in Directory.GetDirectories(recycled)) Directory.Delete(d, true);
        }
    }
}

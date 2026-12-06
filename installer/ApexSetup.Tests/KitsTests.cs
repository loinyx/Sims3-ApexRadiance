using System.IO.Compression;
using System.Text;
using System.Text.Json.Nodes;
using ApexSetup;

// Test kits: the signature (RFC 8032 vectors), the manifest, the path rules, the release listing and a whole install and removal.
static class KitsTests
{
    static byte[] Hex(string h) => Convert.FromHexString(h);

    public static void Run(Action<bool, string> check)
    {
        // RFC 8032, 7.1, tests 1 and 2
        var (pk1, sig1) = Ed25519.Sign(Hex("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"), []);
        check(Convert.ToHexString(pk1).ToLowerInvariant() == "d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", "kits: Ed25519 public key of RFC 8032 test 1");
        check(Convert.ToHexString(sig1).ToLowerInvariant() == "e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b", "kits: Ed25519 signature of RFC 8032 test 1");
        check(Ed25519.Verify(Hex("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c"), [0x72],
            Hex("92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00")), "kits: Ed25519 verifies RFC 8032 test 2");
        check(!Ed25519.Verify(pk1, [1], sig1), "kits: a changed message fails the signature");
        var bad = (byte[])sig1.Clone(); bad[40] ^= 1;
        check(!Ed25519.Verify(pk1, [], bad), "kits: a changed signature fails");

        check(Kits.Inside(@"C:\G\Bin", "ApexRadiance.asi") == @"C:\G\Bin\ApexRadiance.asi" && Kits.Inside(@"C:\G\Bin", @"sub\a.dll") is not null, "kits: a plain path stays inside its folder");
        check(new[] { @"..\x.dll", @"a\..\..\x", @"C:\Windows\x.dll", @"\x.dll", "c:x", "a//b", "" }.All(p => Kits.Inside(@"C:\G\Bin", p) is null), "kits: rooted, drive and .. paths are refused");

        var list = JsonNode.Parse("""
            [{"tag_name":"kit-812-9","draft":false,"assets":[{"name":"manifest.json","browser_download_url":"u1"},{"name":"manifest.json.sig","browser_download_url":"u2"},{"name":"kit.zip","browser_download_url":"u3"}]},
             {"tag_name":"kit-812-10","draft":false,"assets":[{"name":"manifest.json","browser_download_url":"u1"},{"name":"manifest.json.sig","browser_download_url":"u2"},{"name":"kit.zip","browser_download_url":"u3"}]},
             {"tag_name":"kit-812-11","draft":true,"assets":[]},
             {"tag_name":"kit-900-1","draft":false,"assets":[{"name":"kit.zip","browser_download_url":"u3"}]},
             {"tag_name":"kit-77-1","draft":false,"assets":[{"name":"manifest.json","browser_download_url":"u1"},{"name":"manifest.json.sig","browser_download_url":"u2"},{"name":"kit.zip","browser_download_url":"u3"}]},
             {"tag_name":"v1.2.0","draft":false,"assets":[]}]
            """)!.AsArray();
        var picked = Kits.Pick(list, Releases.Apex, [812, 900]).GroupBy(k => k.Report).Select(g => g.MaxBy(k => k.Rev)!).ToList();
        check(picked.Count == 1 && picked[0].Tag == "kit-812-10" && picked[0].Repo == Releases.Apex, "kits: rev 10 beats rev 9 (as numbers), drafts, other reports and kits missing files are left out");
        check(Kits.ReportsOf([.. new[] { "https://github.com/rodneypantonial/sims3-modernization/issues/812", "https://github.com/loinyx/sims3-apexradiance/issues/5",
                "https://github.com/loinyx/Sims3-ApexRadiance/issues/812", "https://github.com/someone/else/issues/9" }.Select(u => new SentReport { IssueUrl = u })])
                .SequenceEqual([(Releases.Modernization, 812), (Releases.Apex, 5), (Releases.Apex, 812)]),
            "kits: issues of either kits' repo are the player's reports, the same number in two repos stays two reports, other repos are left out");
        check(Kits.Keys.Length > 0 && Kits.Keys.All(k => Convert.FromBase64String(k).Length == 32), "kits: the built-in keys are 32-byte Ed25519 keys");
        check(Kits.KeysOf(Releases.Apex).SequenceEqual(Kits.Keys) && !Kits.KeysOf(Releases.Modernization).Any(), "kits: Apex Radiance's key signs only its own repo's kits");
        check(Kits.EditionId(new Game("r", "b", "TS3W.exe", Edition.Steam, "1.67.2")) == "steam-1.67" && Kits.EditionId(new Game("r", "b", "TS3W.exe", Edition.EA, "1.69.47")) == "ea-1.69", "kits: edition ids");

        Parts(check);
        Install(check);
    }

    // a kit carries every Apex file; the bridge's and ts3wrap.exe go only where the game already has that piece
    static void Parts(Action<bool, string> check)
    {
        var bin = Path.Combine(Path.GetTempPath(), "KitsParts-" + Guid.NewGuid().ToString("N")[..8]);
        try
        {
            Directory.CreateDirectory(Path.Combine(bin, ".trex"));
            var g = new Game(bin, bin, "TS3W.exe", Edition.Steam, "1.67.2");
            var m = KitManifest.Parse(System.Text.Encoding.UTF8.GetBytes("""
                {"schema":1,"kitId":"kit-1-1","report":1,"title":"t","created":"2026-12-01T00:00:00Z","expires":"2026-12-31T00:00:00Z",
                 "files":[{"path":"ApexRadiance.asi","target":"bin","sha256":"00","size":1},
                          {"path":"ts3wrap.exe","target":"bin","sha256":"00","size":1,"part":"restart-host"},
                          {"path":".trex/d3d9vk_x64.dll","target":"bin","sha256":"00","size":1,"part":"bridge"},
                          {"path":"x.dll","target":"bin","sha256":"00","size":1,"part":"unknown"}]}
                """));
            string Goes() => string.Join(",", m.Files.Where(f => Kits.Applies(f, g)).Select(f => f.Path));
            check(m.Files[2].Part == "bridge" && m.Files[0].Part is null, "kits: a file's part is read from the manifest");
            check(Goes() == "ApexRadiance.asi", "kits: without the bridge and the restart host only the ASI goes in; an unknown part never");
            File.WriteAllText(Path.Combine(bin, "ts3wrap.exe"), "");
            File.WriteAllText(Path.Combine(bin, ".trex", "d3d9vk_x64.dll"), "");
            check(Goes() == "ApexRadiance.asi,ts3wrap.exe,.trex/d3d9vk_x64.dll", "kits: where the game has them, ts3wrap.exe and the bridge's files go in too");
        }
        finally { try { Directory.Delete(bin, true); } catch (IOException) { } }
    }

    static void Install(Action<bool, string> check)
    {
        var root = Path.Combine(Path.GetTempPath(), "KitsTest-" + Guid.NewGuid().ToString("N")[..8]);
        var keepData = Paths.LocalAppData;
        var keepRunning = Games.IsRunning;
        try
        {
            Paths.LocalAppData = Path.Combine(root, "local");
            Games.IsRunning = () => false;
            var bin = Path.Combine(root, "Game", "Bin");
            var docs = Path.Combine(root, "Docs");
            Directory.CreateDirectory(bin);
            Directory.CreateDirectory(Scan.Packages(docs));
            File.WriteAllText(Path.Combine(bin, "ApexRadiance.asi"), "release asi");
            var g = new Game(root, bin, "TS3W.exe", Edition.Steam, "1.67.2");
            var s = new State("4.2.3", Layer.Native, "wininet.dll", false, false, false, false, false, false, false, new Manifest());

            // the kit's folder as the download leaves it
            var seed = new byte[32]; seed[0] = 7;
            var dir = Kits.DirOf(Releases.Apex, "kit-812-2");
            Directory.CreateDirectory(dir);
            var asi = Encoding.UTF8.GetBytes("kit asi");
            var pkg = Encoding.UTF8.GetBytes("kit package");
            using (var z = ZipFile.Open(Path.Combine(dir, "kit.zip"), ZipArchiveMode.Create))
            {
                using (var e = z.CreateEntry("ApexRadiance.asi").Open()) e.Write(asi);
                using (var e = z.CreateEntry("ts3fixes.package").Open()) e.Write(pkg);
            }
            string Sha(byte[] b) => Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(b));
            string Manifest(string expires, string asiPath = "ApexRadiance.asi") => $$$"""
                {"schema":1,"kitId":"kit-812-2","report":812,"title":"Speed keys","created":"2026-12-03T06:00:00Z","expires":"{{{expires}}}",
                 "game":{"editions":["steam-1.67","ea-1.69"]},"apex":{"baseRelease":"4.2.3","repo":"rodneypantonial/Sims3-ApexRadiance","sha":"d149","pr":"loinyx/Sims3-ApexRadiance#183"},
                 "ours":{"repo":"rodneypantonial/sims3-modernization","sha":"abc"},
                 "files":[{"path":"{{{asiPath}}}","target":"bin","sha256":"{{{Sha(asi)}}}","size":{{{asi.Length}}}},{"path":"ts3fixes.package","target":"mods","sha256":"{{{Sha(pkg)}}}","size":{{{pkg.Length}}}}],
                 "containsFixes":[{"repo":"loinyx/Sims3-ApexRadiance","pr":183,"sha":"d149"}],
                 "confirm":{"logChecks":[{"file":"ApexRadiance_LOG.txt","pattern":"asked for editInGameMode","min":2,"meaning":"guard ran"}]}}
                """;
            void Write(string json, byte[]? key = null)
            {
                var bytes = Encoding.UTF8.GetBytes(json);
                File.WriteAllBytes(Path.Combine(dir, "manifest.json"), bytes);
                File.WriteAllText(Path.Combine(dir, "manifest.json.sig"), Convert.ToBase64String(Ed25519.Sign(key ?? seed, bytes).Signature));
            }
            var key = Convert.ToBase64String(Ed25519.Sign(seed, []).PublicKey);
            string? Refused(Action a) { try { a(); return null; } catch (KitException e) { return e.Message; } }

            Write(Manifest("2026-12-31T00:00:00Z"), new byte[32]);
            check(Refused(() => Kits.Open(dir, [key])) == "This test fix is not signed by the developers.", "kits: a manifest signed by another key is refused");
            Write(Manifest("2026-12-31T00:00:00Z"));
            var m = Kits.Open(dir, [key]);
            check(m.KitId == "kit-812-2" && m.Files.Count == 2 && m.Checks[0].Min == 2 && m.Apex?.BaseRelease == "4.2.3", "kits: a signed manifest is read whole");
            check(Kits.Problem(m, g, s, docs, new DateTime(2027, 1, 1, 0, 0, 0, DateTimeKind.Utc)) == "This test fix has expired.", "kits: an expired kit is refused");
            check(Kits.Problem(m, g, s with { ApexVersion = "4.3.0" }, docs, new DateTime(2026, 12, 4)) == "This test fix needs Apex Radiance {0}.", "kits: another Apex Radiance release is refused");
            check(Kits.Problem(m, new Game(root, bin, "TS3.exe", Edition.Other, "1.69.43 (Origin)"), s, docs, new DateTime(2026, 12, 4)) is not null, "kits: another edition of the game is refused");

            var now = new DateTime(2026, 12, 4, 10, 0, 0, DateTimeKind.Utc);
            var st = Kits.Install(Releases.Apex, dir, g, s, docs, now, [key]);
            var pkgDest = Path.Combine(Scan.Packages(docs), "ts3fixes.package");
            check(File.ReadAllText(Path.Combine(bin, "ApexRadiance.asi")) == "kit asi" && File.Exists(pkgDest) && Kits.Active()?.Phase == "installed" && st.HoldsApex && st.HoldsOurs && Kits.Active()?.Repo == Releases.Apex,
                "kits: install copies the files and records the kit");

            var record = Kits.LoadRecord(bin);
            check(record is { Phase: "installed", Files.Count: 2 } && File.Exists(Path.Combine(Kits.RecordDir(bin), "backup", "0")) && File.Exists(Path.Combine(Kits.RecordDir(bin), "files", "0")),
                "kits: the record, the staged files and the backups are in the game's own backup folder");
            // the log checks: two sessions, one match each
            var apexDir = Scan.ApexDir(docs);
            Directory.CreateDirectory(apexDir);
            var log = Path.Combine(apexDir, "ApexRadiance_LOG.txt");
            File.WriteAllText(log, "The scripts asked for editInGameMode\n");
            Kits.Count(st, m, docs, DateTime.UtcNow.AddMinutes(-5));
            check(!Kits.Confirmed(st, m) && Kits.Runs(st) == 1, "kits: one match of two is not confirmed yet");
            Kits.Count(st, m, docs, DateTime.UtcNow.AddMinutes(-5));
            check(Kits.Confirmed(st, m), "kits: the counters confirm once every check reaches its minimum");
            Kits.Count(st, m, docs, DateTime.UtcNow.AddHours(1));
            check(Kits.Runs(st) == 2, "kits: a log the session did not write is not counted");
            var fb = Kits.Feedback(st, m, "counters", "works", "steam-1.67", "4.2.3");
            check(fb["logChecks"]![0]!["count"]!.GetValue<int>() == 2 && fb["kitId"]!.GetValue<string>() == "kit-812-2" && fb["repo"]!.GetValue<string>() == Releases.Apex, "kits: the feedback carries counts and the issue's repo, never log text");

            Kits.Remove(bin, docs);
            check(File.ReadAllText(Path.Combine(bin, "ApexRadiance.asi")) == "release asi" && !File.Exists(pkgDest) && Kits.Active() is null && !Directory.Exists(dir) && !Directory.Exists(Kits.RecordDir(bin)),
                "kits: removal puts back the replaced file, deletes the new one and forgets the kit");
            // a record changed to point outside the game is not followed
            var outside = Path.Combine(root, "outside.dll");
            File.WriteAllText(outside, "keep me");
            Directory.CreateDirectory(Path.Combine(Kits.RecordDir(bin), "backup"));
            File.WriteAllText(Path.Combine(Kits.RecordDir(bin), "backup", "0"), "not the player's");
            File.WriteAllText(Path.Combine(Kits.RecordDir(bin), "kit.json"), "{\"KitId\":\"x\",\"Phase\":\"installed\",\"Files\":[{\"Dest\":" + System.Text.Json.JsonSerializer.Serialize(outside) + ",\"Kept\":true}]}");
            Kits.Remove(bin, docs);
            check(File.ReadAllText(outside) == "keep me" && !Directory.Exists(Kits.RecordDir(bin)), "kits: a record entry outside the game's folders is left alone");

            // a kit that cannot be copied whole leaves the game as it was
            Directory.CreateDirectory(dir);
            File.WriteAllText(Path.Combine(bin, "ApexRadiance.asi"), "release asi");
            using (var z = ZipFile.Open(Path.Combine(dir, "kit.zip"), ZipArchiveMode.Create))
            {
                using (var e = z.CreateEntry("ApexRadiance.asi").Open()) e.Write(asi);
                using (var e = z.CreateEntry("ts3fixes.package").Open()) e.Write(pkg);
            }
            Write(Manifest("2026-12-31T00:00:00Z"));
            File.WriteAllText(pkgDest, "player's own");
            using (new FileStream(pkgDest, FileMode.Open, FileAccess.Read, FileShare.Read))
                check(Refused(() => Kits.Install(Releases.Apex, dir, g, s, docs, now, [key])) == "The test fix could not be copied into the game. Nothing was changed.", "kits: a file in use stops the install");
            Kits.Remove(bin, docs); // (what the next start does with the record the locked file kept)
            check(File.ReadAllText(Path.Combine(bin, "ApexRadiance.asi")) == "release asi" && File.ReadAllText(pkgDest) == "player's own" && Kits.Active() is null && Kits.LoadRecord(bin) is null,
                "kits: a stopped install puts every file back");

            // a mod the player has in another folder is replaced there, and the kit's file is the launcher's
            void Fresh()
            {
                Directory.CreateDirectory(dir);
                using (var z = ZipFile.Open(Path.Combine(dir, "kit.zip"), ZipArchiveMode.Create))
                {
                    using (var e = z.CreateEntry("ApexRadiance.asi").Open()) e.Write(asi);
                    using (var e = z.CreateEntry("ts3fixes.package").Open()) e.Write(pkg);
                }
                Write(Manifest("2026-12-31T00:00:00Z"));
            }
            File.Delete(pkgDest);
            var fixes = Path.Combine(Scan.Packages(docs), "Fixes", "ts3fixes.package");
            Directory.CreateDirectory(Path.GetDirectoryName(fixes)!);
            File.WriteAllText(fixes, "player's own");
            Fresh();
            Kits.Install(Releases.Apex, dir, g, s, docs, now, [key]);
            check(!File.Exists(pkgDest) && File.ReadAllText(fixes) == "kit package" && Mods.List(g, docs, kinds: false).Single(x => x.Name == "ts3fixes.package").Locked,
                "kits: a mod the player has in another folder is replaced where it is, never loaded twice, and can't be moved or turned off");
            // the player puts another version there meanwhile: it stays, and the original goes to Backups
            File.WriteAllText(fixes, "newer");
            Kits.Remove(bin, docs);
            var leftovers = Backups.Of(docs, "Kit leftovers");
            check(File.ReadAllText(fixes) == "newer" && File.ReadAllText(Path.Combine(leftovers, "ts3fixes.package")) == "player's own" && Kits.LoadRecord(bin) is null,
                "kits: removal leaves a file the player changed since, and keeps the original in Backups");
            // the folder renamed meanwhile: the original is kept in Backups, not deleted with the record
            File.WriteAllText(fixes, "player's own");
            Fresh();
            Kits.Install(Releases.Apex, dir, g, s, docs, now, [key]);
            Directory.Move(Path.GetDirectoryName(fixes)!, Path.Combine(Scan.Packages(docs), "Fixes2"));
            Kits.Remove(bin, docs);
            check(File.ReadAllText(Path.Combine(leftovers, "ts3fixes (2).package")) == "player's own" && Kits.LoadRecord(bin) is null,
                "kits: removal keeps the original in Backups when its folder is gone");

            Games.IsRunning = () => true;
            Directory.CreateDirectory(dir);
            check(Refused(() => Kits.Install(Releases.Apex, dir, g, s, docs, now, [key])) == "Close the game first", "kits: nothing is installed while the game runs");
        }
        finally
        {
            Paths.LocalAppData = keepData;
            Games.IsRunning = keepRunning;
            try { Directory.Delete(root, true); } catch (Exception e) when (e is IOException or UnauthorizedAccessException) { }
        }
    }
}

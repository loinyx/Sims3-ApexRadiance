// Offline checks of the ts3native.ini merge on an update (IniMerge), on made-up files.
using System.Text;
using ApexSetup;

static class IniMergeTests
{
    const string V1 = "; settings\r\n[GC]\r\n; heap\r\nInitialHeapMB=352\r\nGrowthStepMB=32\r\n; old switch\r\nOld=1\r\n\r\n[Route]\r\nEnabled=0\r\n";
    const string V2 = "; settings\r\n[GC]\r\n; heap\r\nInitialHeapMB=512\r\nGrowthStepMB=64\r\n; new switch\r\nBudget=7\r\n\r\n[Clouded]\r\n; level\r\nLevel=1\r\n\r\n[Route]\r\nEnabled=1\r\nFast=1\r\n";

    public static void Run(Action<bool, string> check)
    {
        // the player kept InitialHeapMB at the shipped 352 and changed GrowthStepMB, Old and Route Enabled
        var player = V1.Replace("GrowthStepMB=32", "GrowthStepMB = 48").Replace("Enabled=0", "Enabled=1").Replace("; heap\r\n", "; heap\r\n; my note\r\n");
        var m = IniMerge.Merge(player, V2, V1);
        check(m.Contains("Budget=7") && m.Contains("[Clouded]\r\n; level\r\nLevel=1") && m.Contains("Fast=1") && m.Contains("; new switch\r\nBudget=7"),
            "ini merge: the release's new keys and sections are added with their comments");
        check(m.Contains("GrowthStepMB = 48") && m.Contains("; my note") && !m.Contains("GrowthStepMB=64"), "ini merge: a value the player changed is kept");
        check(m.Contains("InitialHeapMB=512") && !m.Contains("InitialHeapMB=352"), "ini merge: a value left at the old default takes the new default");
        check(!m.Contains("Old=1") && !m.Contains("; old switch"), "ini merge: a key the release dropped goes when unchanged, with its comment");
        check(m.IndexOf("Budget=7") > m.IndexOf("GrowthStepMB") && m.IndexOf("[Clouded]") < m.IndexOf("[Route]") && m.IndexOf("Fast=1") > m.IndexOf("[Route]")
              && m.Split("Enabled=").Length == 2, "ini merge: additions sit in the release's order, nothing duplicated");
        check(IniMerge.Merge(V1.Replace("Old=1", "Old=0"), V2, V1).Contains("Old=0"), "ini merge: a dropped key the player changed is kept");
        // first update: no shipped copy, so only missing keys are added
        var first = IniMerge.Merge(player, V2, null);
        check(first.Contains("InitialHeapMB=352") && first.Contains("Old=1") && first.Contains("Budget=7") && first.Contains("Level=1") && first.Contains("GrowthStepMB = 48"),
            "ini merge: the first update (no shipped copy) only adds missing keys");
        check(IniMerge.Merge(V2, V2, V1) == V2 && IniMerge.Merge("player switches", "ini 2", "ini 1") == "player switches", "ini merge: nothing to do leaves the file as it is");
        check(IniMerge.Merge(player.Replace("\r\n", "\n"), V2, V1) is var lf && !lf.Contains('\r') && lf.Contains("Budget=7"), "ini merge: the player's line ends are kept");

        // on disk: the old file kept as .bak, bytes outside ASCII passed through, UTF-16 left alone
        var dir = Directory.CreateTempSubdirectory("ApexIniMergeTest-").FullName;
        try
        {
            string ini = Path.Combine(dir, "ts3native.ini"), shipped = Path.Combine(dir, "new.ini");
            var latin = player.Replace("; my note", "; café");
            File.WriteAllText(ini, latin, Encoding.Latin1);
            File.WriteAllText(ini + ".shipped", V1, Encoding.Latin1);
            File.WriteAllText(shipped, V2, Encoding.Latin1);
            IniMerge.Update(ini, shipped);
            var after = File.ReadAllBytes(ini);
            check(File.ReadAllText(ini + ".bak", Encoding.Latin1) == latin && Encoding.Latin1.GetString(after).Contains("Budget=7") && after.Contains((byte)0xE9),
                "ini merge on disk: the file as it was kept as .bak, other bytes passed through");
            File.WriteAllText(ini, "[GC]\r\nInitialHeapMB=352\r\n", Encoding.Unicode);
            var utf16 = File.ReadAllBytes(ini);
            IniMerge.Update(ini, shipped);
            check(File.ReadAllBytes(ini).SequenceEqual(utf16), "ini merge on disk: a UTF-16 file is left as it is");
        }
        finally { Directory.Delete(dir, true); }
    }
}

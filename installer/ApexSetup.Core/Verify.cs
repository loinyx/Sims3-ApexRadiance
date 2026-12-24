using System.Security.Cryptography;

namespace ApexSetup;

// "Check installation": the install's own files, beside the checks of Compat (which the same screen runs). apex: the latest Apex
// Radiance release when Setup could read it (null offline). A finding with no Fix is set right by Repair (install again).
public static class Verify
{
    public static List<Finding> Files(Game g, State s, Release? apex, string? docs = null)
    {
        var f = new List<Finding>();
        string B(string rel) => Path.Combine(g.Bin, rel);
        if (s.ApexVersion is null)
            f.Add(new(Severity.Error, "Apex Radiance is not installed in this game.", Array.Empty<string>()));
        if (s.Loader is null)
            f.Add(new(Severity.Error, "No ASI loader in Game\\Bin: Apex Radiance and the other .asi mods do not load.", Array.Empty<string>()));
        if (s.Layer == Layer.Bridge)
            foreach (var rel in new[] { "bridge.conf", @".trex\bridge.conf", @".trex\NvRemixBridge.exe", @".trex\d3d9vk_x64.dll" })
                // only Setup's bridge (vanilla DXVK server) loads d3d9vk_x64.dll; NVIDIA's own Remix has none
                if (!File.Exists(B(rel)) && (!rel.EndsWith("d3d9vk_x64.dll") || s.Installed(Components.Bridge) is not null))
                    f.Add(new(Severity.Error, "{0} is missing: the RTX Remix bridge does not start.", new[] { rel }));
        // what setup.json has and is no longer there (an antivirus took it): every switch reads the component as off, so only this
        // says it
        if (Gone(g, s, Components.Bridge, "d3d9.dll"))
            f.Add(new(Severity.Error, "{0} is missing: the RTX Remix bridge does not start.", new[] { "d3d9.dll" }));
        foreach (var (c, file) in new[] { (Components.Dxvk, "d3d9.dll"), (Components.S3ss, "Sims3SettingsSetter.asi"), (Components.MonoPatcher, "MonoPatcher.asi"),
                     (Components.RestartHost, "ts3wrap.exe"), (Components.Modernization, "ts3native.asi") })
            if (Gone(g, s, c, file) && (c != Components.Modernization || g.ModernizationSupported) && (c != Components.RestartHost || !Engine.RestartHostOff(docs ?? Scan.DocumentsFor(g))))
                f.Add(new(Severity.Warning, "{0} is missing, so {1} is off. Use Repair or remove to put it back.", new[] { file, Components.Name(c) }));
        return f;
    }

    // (Scan.FindAsi: a mod can be in the loader's scripts or plugins folder)
    static bool Gone(Game g, State s, string c, string file) => s.Installed(c) is not null && Scan.FindAsi(g.Bin, file) is null;

    // what Repair installs again: what is there, and what the launcher installed whose file is gone
    public static List<string> ToRepair(Game g, State s, string? docs = null)
    {
        var l = new List<string>();
        if (s.Layer == Layer.Bridge || Gone(g, s, Components.Bridge, "d3d9.dll")) l.Add(Components.Bridge);
        else if (s.Layer == Layer.Dxvk && s.Installed(Components.Dxvk) is not null || Gone(g, s, Components.Dxvk, "d3d9.dll")) l.Add(Components.Dxvk);
        if (s.S3ss || Gone(g, s, Components.S3ss, "Sims3SettingsSetter.asi")) l.Add(Components.S3ss);
        if (s.MonoPatcher || Gone(g, s, Components.MonoPatcher, "MonoPatcher.asi")) l.Add(Components.MonoPatcher);
        if (s.RestartHost || Gone(g, s, Components.RestartHost, "ts3wrap.exe") && !Engine.RestartHostOff(docs ?? Scan.DocumentsFor(g))) l.Add(Components.RestartHost);
        if ((s.Modernization || Gone(g, s, Components.Modernization, "ts3native.asi")) && g.ModernizationSupported) l.Add(Components.Modernization);
        return l;
    }

    // A test build: a -dev / -test version, a version newer than the latest release, or that release's version with other bytes
    // (a development build carries the number of the version it leads to only once it is released). Not an error: the status says
    // so and offers the official file.
    public static bool TestBuild(Game g, State s, Release? apex)
    {
        if (s.ApexVersion is not { } v || v == "?") return false;
        if (Releases.IsTestBuild(v)) return true;
        if (apex is null) return false;
        if (Version.TryParse(v.Split('-')[0], out var have) && Version.TryParse(apex.Version.Split('-')[0], out var rel) && have > rel) return true;
        return v == apex.Version && apex.Assets.FirstOrDefault(a => a.Name == "ApexRadiance.asi")?.Sha256 is { } want &&
               !Sha256Of(Path.Combine(g.Bin, "ApexRadiance.asi")).Equals(want, StringComparison.OrdinalIgnoreCase);
    }

    public static string Sha256Of(string path)
    {
        using var stream = File.OpenRead(path);
        return Convert.ToHexString(SHA256.HashData(stream));
    }
}

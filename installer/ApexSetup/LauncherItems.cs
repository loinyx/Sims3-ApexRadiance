using System.ComponentModel;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using static ApexSetup.Strings;

namespace ApexSetup;

// The items the launcher's lists show through compiled bindings (x:Bind in MainWindow.xaml), so the trimmed exe keeps them.

public sealed class ModRow : INotifyPropertyChanged
{
    public ModFile File { get; private set; }
    public IReadOnlyList<string> Findings { get; private set; }
    // every kind it holds, for the filters ("Script", "Hair", "Objects"...); the first is what the row shows
    public IReadOnlyList<string> Kinds { get; set; }
    public bool IsNew { get; set; }
    // what of it replaces the game's own resources (a default replacement), when the game's index is read
    public Replacements Defaults { get; set; } = Replacements.None;
    public string? DuplicateOf { get; set; }
    // of the mods inside a merge, how many the list holds a newer version of
    public int NewVersions { get; set; }
    // a merge: how many mods it holds (the row says so, and shows as a merge)
    public int Inside => InsideNames.Count;
    // and their names, so a search finds the merge that holds a mod
    public IReadOnlyList<string> InsideNames { get; set; } = [];

    public string Name => File.FileType == "package" ? System.IO.Path.GetFileNameWithoutExtension(File.Name) : File.Name;
    public string FullName => File.Name + "\n" + Place(File);
    public string Kind => KindOverride ?? KindName(File.Kind);
    public string KindIcon => KindIconOverride ?? IconOf(File.Kind);
    // what the package index says, and the row's label and icon when the player chose its type
    public IReadOnlyList<string> DetectedKinds { get; set; } = [];
    public string? KindOverride { get; set; }
    public string? KindIconOverride { get; set; }
    public string Size => SizeText(File.Size);
    // (a very large package: worth knowing, it slows loading)
    public Brush SizeBrush => File.Size > 200L << 20 ? Res("ApexWarningBrush") : Res("ApexMutedBrush");
    public Brush TileBrush => App.Brush("ApexTileBrush");
    public static bool ShowPlace = true;
    public string Sub => NewVersions == 0 ? Line : (NewVersions == 1 ? T("1 new version") : T("{0} new versions", NewVersions)) + (Line.Length > 0 ? " · " + Line : "");
    // (the count first: a long finding is cut at the end)
    string Line => Findings.Count > 0 ? (Findings.Count > 1 ? $"+{Findings.Count - 1} · " : "") + Findings[0]
        : DuplicateOf is { } d ? T("Same as {0}", d)
        : ModNotes.Get(File.Rel)?.Notes is { Length: > 0 } n ? n.Split('\n')[0]
        : string.Join(" · ", new[] { ShowPlace ? Place(File) : "", Inside > 0 ? T("{0} mods inside", Inside) : "" }.Where(x => x.Length > 0));
    public Brush SubBrush => Findings.Count > 0 || NewVersions > 0 || DuplicateOf is not null ? Res("ApexWarningBrush") : Res("ApexMutedBrush");
    public Visibility LookVisible => Findings.Count > 0 || DuplicateOf is not null ? Visibility.Visible : Visibility.Collapsed;
    public Visibility TagsVisible => TagPills.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
    public Visibility SubVisible => Sub.Length > 0 || TagPills.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
    public Visibility NewVisible => IsNew ? Visibility.Visible : Visibility.Collapsed;
    public string NewText => T("New");
    // up to two tags as pills, then "+n"
    public List<TagDot> TagPills
    {
        get
        {
            var tags = ModNotes.TagsOf(File.Rel);
            var list = tags.Take(2).Select(t => TagDot.Of(t, ModNotes.ColorOf(t))).ToList();
            if (tags.Count > 2) list.Add(new TagDot($"+{tags.Count - 2}", Res("ApexMutedBrush"), Res("ApexPillBrush")));
            return list;
        }
    }
    public bool IsOn => File.Enabled;
    public double TextOpacity => File.Enabled ? 1 : 0.5;
    public Visibility OffVisible => File.Enabled ? Visibility.Collapsed : Visibility.Visible;
    public string OffText => T("Off");
    public Visibility ToggleVisible => File.Locked ? Visibility.Collapsed : Visibility.Visible;
    public Visibility LockVisible => File.Locked ? Visibility.Visible : Visibility.Collapsed;
    public string LockTip => LockText(File);
    public Visibility Placeholder => _image is null ? Visibility.Visible : Visibility.Collapsed;

    // the list's columns, narrowed on a small window (set before the rows are shown)
    public static GridLength KindColumn { get; set; } = new(132);
    public static GridLength SizeColumn { get; set; } = new(80);

    // the screen's handler: switch the file and return the moved file, or null when it stayed (the reason shown there)
    public static Func<ModRow, bool, Task>? Toggle;

    public ModRow(ModFile f, IReadOnlyList<string> findings)
    {
        File = f;
        Findings = findings;
        Kinds = [f.Kind.ToString()];
    }

    // (neutral, as every icon: a mod's picture is its colour; of the theme in use)
    public Brush GlyphBrush => App.Brush("ApexSoftTextBrush");

    // the row's checkbox mirrors the list's selection; a click on it adds or takes the row out (the screen's handler)
    bool _picked;
    public bool Picked { get => _picked; set { if (_picked != value) { _picked = value; Changed(nameof(Picked), nameof(CheckOpacity)); } } }
    // the box on its picture: under the pointer, with the keyboard on it, or chosen
    bool _over;
    public double CheckOpacity => _over || _picked ? 1 : 0;
    public void OnOver() { _over = true; Changed(nameof(CheckOpacity)); }
    public void OnOut() { _over = false; Changed(nameof(CheckOpacity)); }
    public static Action<ModRow>? Check;
    public void OnCheck() => Check?.Invoke(this);

    static Windows.UI.Color Rgb(byte r, byte g, byte b) => Windows.UI.Color.FromArgb(255, r, g, b);
    static Brush Res(string k) => App.Brush(k);

    public static string IconOf(ModKind k) => k switch
    {
        ModKind.Script => "code-xml", ModKind.Cas => "shirt", ModKind.Objects => "sofa", ModKind.Lighting => "lamp", ModKind.Sound => "music",
        ModKind.Textures => "image", ModKind.Tuning => "sliders-vertical", ModKind.Interface => "app-window", ModKind.Asi => "plug",
        _ => "puzzle",
    };

    // in the launcher's language; whole MB from 10 on
    public static string SizeText(long n)
    {
        var (v, unit) = n >= 1L << 30 ? (n / (1024.0 * 1024 * 1024), "GB") : n >= 1 << 20 ? (n / (1024.0 * 1024), "MB") : (n == 0 ? 0 : Math.Max(1, n / 1024), "KB");
        return v.ToString(unit == "GB" || v < 10 ? "0.#" : "0", MainWindow.LangCulture()) + " " + unit;
    }

    // where a mod is, as the side pane names it ("Packages › NRaas"); the game folder
    public static string Place(ModFile f) => f.FileType switch
    {
        "asi" => T("Game folder"),
        _ => string.Join(" \u203a ", f.Folder.Split(System.IO.Path.DirectorySeparatorChar).Skip(1)) is { Length: > 0 } p ? p : "Mods",
    };

    public static string LockText(ModFile f) => f.FileType switch
    {
        "asi" => T("In the game folder. Install or remove it in Components or by hand."),
        _ => T("Installed by the launcher. Turn it on or off in Components."),
    };

    public static string KindName(ModKind k) => k switch
    {
        ModKind.Script => T("Script mod"), ModKind.Cas => T("Create a Sim"), ModKind.Objects => T("Objects"), ModKind.Lighting => T("Lighting"),
        ModKind.Sound => T("Music and sound"), ModKind.Textures => T("Textures"), ModKind.Tuning => T("Tuning"), ModKind.Interface => T("Interface"),
        ModKind.Asi => T("ASI plugin"), _ => T("Other"),
    };

    ImageSource? _image;
    public ImageSource? Image { get => _image; set { _image = value; Changed(nameof(Image), nameof(Placeholder)); } }

    // the file moved, was renamed or switched (the same row stays in the list)
    public void Update(ModFile f)
    {
        File = f;
        Changed(nameof(Name), nameof(FullName), nameof(Sub), nameof(SubVisible), nameof(IsOn), nameof(TextOpacity), nameof(OffVisible), nameof(ToggleVisible), nameof(LockVisible), nameof(TagPills), nameof(TagsVisible));
    }

    public void SetFindings(IReadOnlyList<string> findings) { Findings = findings; Refresh(); }

    // notes, tags, findings or the New mark changed
    public void Refresh() => Changed(nameof(Sub), nameof(SubVisible), nameof(SubBrush), nameof(LookVisible), nameof(TagPills), nameof(TagsVisible), nameof(NewVisible), nameof(Kind), nameof(KindIcon), nameof(SizeBrush), nameof(GlyphBrush), nameof(TileBrush));

    public async void OnToggled(object sender, RoutedEventArgs e)
    {
        if (sender is not Microsoft.UI.Xaml.Controls.ToggleSwitch t || t.IsOn == File.Enabled) return; // (the binding setting it back)
        if (Toggle is { } toggle) await toggle(this, t.IsOn);
        Changed(nameof(IsOn)); // (moved or not, the switch shows where the file is)
    }

    // (the name a screen reader and UI tests read for the list item)
    public override string ToString() => Name;

    public event PropertyChangedEventHandler? PropertyChanged;
    void Changed(params string[] names) { foreach (var n in names) PropertyChanged?.Invoke(this, new PropertyChangedEventArgs(n)); }
}

public sealed record TagDot(string Name, Brush Fill, Brush Back)
{
    public static TagDot Of(string name, string hex) => new(name, BrushOf(hex), BrushOf(hex, 0x26));

    public static Brush BrushOf(string hex, byte alpha = 255)
    {
        var c = Convert.ToUInt32(hex.TrimStart('#'), 16);
        return new SolidColorBrush(Windows.UI.Color.FromArgb(alpha, (byte)(c >> 16), (byte)(c >> 8), (byte)c));
    }
}

// the pictures of a save as something an Image shows
public static class SaveCard
{
    // image bytes from a package (a JPEG or PNG the game stored) as something an Image shows; null when not an image
    // (width: decoded no wider than that)
    public static async Task<ImageSource?> ImageOf(byte[]? bytes, int width = 0)
    {
        if (bytes is null || bytes.Length < 8) return null;
        try
        {
            var bmp = new BitmapImage();
            if (width > 0) bmp.DecodePixelWidth = width;
            using var ms = new Windows.Storage.Streams.InMemoryRandomAccessStream();
            await ms.WriteAsync(System.Runtime.InteropServices.WindowsRuntime.WindowsRuntimeBufferExtensions.AsBuffer(bytes));
            ms.Seek(0);
            await bmp.SetSourceAsync(ms);
            return bmp;
        }
        catch (Exception) { return null; } // (a thumbnail in a format Windows does not read: the placeholder stays)
    }

    // the household photo cut to its Sims (the game draws them small in a wide transparent frame); the whole photo when
    // it has no transparent edge
    // (small: one Sim alone, tall and thin, from the head to the waist, so a small picture still tells who it is)
    public static async Task<ImageSource?> SimsOf(byte[]? bytes, bool small = false)
    {
        if (bytes is null || bytes.Length < 8) return null;
        try
        {
            using var ms = new Windows.Storage.Streams.InMemoryRandomAccessStream();
            await ms.WriteAsync(System.Runtime.InteropServices.WindowsRuntime.WindowsRuntimeBufferExtensions.AsBuffer(bytes));
            ms.Seek(0);
            var dec = await Windows.Graphics.Imaging.BitmapDecoder.CreateAsync(ms);
            var sb = await dec.GetSoftwareBitmapAsync(Windows.Graphics.Imaging.BitmapPixelFormat.Bgra8, Windows.Graphics.Imaging.BitmapAlphaMode.Premultiplied);
            int w = sb.PixelWidth, h = sb.PixelHeight;
            var px = new byte[w * h * 4];
            sb.CopyToBuffer(System.Runtime.InteropServices.WindowsRuntime.WindowsRuntimeBufferExtensions.AsBuffer(px));
            int x0 = w, y0 = h, x1 = -1, y1 = -1;
            for (int y = 0; y < h; y++)
                for (int x = 0; x < w; x++)
                    if (px[(y * w + x) * 4 + 3] > 24) { if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; }
            if (x1 < 0 || (x1 - x0 + 1) * (y1 - y0 + 1) > w * h * 0.9) return await ImageOf(bytes);
            int cw = x1 - x0 + 1, ch = y1 - y0 + 1;
            if (small && cw < ch * 0.7)
            {
                // (the shadow at the feet is wider than the Sim)
                (ch, x0, x1) = (ch / 2, w, -1);
                for (int y = y0; y < y0 + ch; y++)
                    for (int x = 0; x < w; x++)
                        if (px[(y * w + x) * 4 + 3] > 24) { if (x < x0) x0 = x; if (x > x1) x1 = x; }
                cw = x1 - x0 + 1;
            }
            var cut = new Windows.Graphics.Imaging.SoftwareBitmap(Windows.Graphics.Imaging.BitmapPixelFormat.Bgra8, cw, ch, Windows.Graphics.Imaging.BitmapAlphaMode.Premultiplied);
            var rows = new byte[cw * ch * 4];
            for (int y = 0; y < ch; y++) Buffer.BlockCopy(px, ((y0 + y) * w + x0) * 4, rows, y * cw * 4, cw * 4);
            cut.CopyFromBuffer(System.Runtime.InteropServices.WindowsRuntime.WindowsRuntimeBufferExtensions.AsBuffer(rows));
            var src = new Microsoft.UI.Xaml.Media.Imaging.SoftwareBitmapSource();
            await src.SetBitmapAsync(cut);
            return src;
        }
        catch (Exception) { return await ImageOf(bytes); }
    }
}

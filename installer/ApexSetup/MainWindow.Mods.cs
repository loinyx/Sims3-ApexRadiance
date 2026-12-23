using System.Collections.ObjectModel;
using System.Diagnostics;
using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Imaging;
using Windows.ApplicationModel.DataTransfer;
using static ApexSetup.Strings;

namespace ApexSetup;

// The Mods screen. The side pane lists places in four groups: the library (all mods, new since the last game, what needs a
// look, duplicates, what is off), the player's folders, their tags and the game folder's ASI plugins. The list shows the chosen place through the search, the filters (file type, kind, state, tags, age, size) and
// the sort; the details pane shows the chosen mod or what several chosen mods share. Moves, renames, removals and merges go
// through ModLibrary and ModMerge, notes and tags through ModNotes.
public sealed partial class MainWindow
{
    const string DefaultMods = "*default", AllMods = "*all", NewMods = "*new", LookMods = "*look", DupMods = "*dup", OffMods = "*off", MergedMods = "*merged",
        AsiMods = "*asi", NewTag = "*newtag";

    string _modPlace = AllMods;
    List<ModRow> _modRows = [];
    readonly RowCollection _modShown = [];

    // the shown rows: Reset swaps them all with one change event (a list of thousands raised one per row before)
    sealed class RowCollection : ObservableCollection<ModRow>
    {
        public void Reset(IEnumerable<ModRow> rows)
        {
            Items.Clear();
            foreach (var row in rows) Items.Add(row);
            OnPropertyChanged(new System.ComponentModel.PropertyChangedEventArgs(nameof(Count)));
            OnPropertyChanged(new System.ComponentModel.PropertyChangedEventArgs("Item[]"));
            OnCollectionChanged(new System.Collections.Specialized.NotifyCollectionChangedEventArgs(System.Collections.Specialized.NotifyCollectionChangedAction.Reset));
        }
    }
    Dictionary<string, List<string>> _modFindings = new(StringComparer.OrdinalIgnoreCase); // by path: the findings' texts
    Func<string, bool>? _modLoadedBy;
    List<string> _modDirs = [];
    string _folderSig = "";
    bool _fillingMods, _modsAgain;
    List<ModRow>? _dragRows;
    string? _dragFolder;
    Action? _modUndo;
    GameIndex? _gameIndex;

    // filters: each a set of chosen values; a mod matches any value of a group and every group in use
    readonly HashSet<string> _fFiles = [], _fKinds = [], _fStates = [], _fTags = [], _fCreators = [];
    Dictionary<string, string> _modCreatorGuess = new(StringComparer.OrdinalIgnoreCase);
    string? CreatorOf(ModFile m) => ModCreators.Of(m, _modCreatorGuess).Name;
    int _fAddedDays, _fSizeMb, _modSort, _filterGroup = 1;
    HashSet<string>? _fOnly; // (Show in Mods: these mods alone, by Rel: one turned off there stays listed)
    bool _pickOnce;          // ... and chosen once they are listed
    bool _modsGrid;
    readonly HashSet<string> _collapsed = [];

    // ---------- loading ----------

    bool _mergesRecovered;

    async Task LoadModsAsync()
    {
        if (_game is not { } g) return;
        // (a change made while the list is read: the list is read again once this read ends)
        if (_modsLoading) { _modsAgain = true; return; }
        _modsLoading = true;
        _modsAgain = false;
        _added.Clear();
        ModsSummary.Text = T("Reading your mods…");
        var docs = Docs;
        // (only at the first read: no merge of this launcher runs yet, and a merge that fails later rolls itself back)
        var recover = !_mergesRecovered;
        _mergesRecovered = true;
        try
        {
            var since = ModViewPrefs.LastPlay;
            var (mods, found, dirs, loaded, dups, kinds, gone, stopped) = await Task.Run(() =>
            {
                if (recover) ModMerge.Recover(docs); // (a merge stopped during the move: its originals back first)
                var m = Mods.List(g, docs);
                // every kind each package holds (read once per file; ModKinds never throws)
                var k = m.Where(x => x.FileType == "package").ToDictionary(x => x.Path, x => ModKinds.Read(x.Path), StringComparer.OrdinalIgnoreCase);
                return (m, ModChecks.Run(m, g, docs), ModLibrary.Folders(docs), ModLibrary.LoadedBy(docs), ModLibrary.Duplicates(m), k, ModMerge.Orphans(docs), ModProfiles.Pending());
            });
            _mods = mods;
            _modFindings = new(StringComparer.OrdinalIgnoreCase);
            // (a duplicate script mod the player ignored as the conflict scan's card in Health is ignored here too)
            bool Ignored(ModFinding f) => IsIgnored(new(f.Finding, HealthArea.Mods, f.Files))
                || DuplicateAssembly.Is(f.Finding.Text) && ConflictsNow(ignored: true).Any(c => c.Id.Split('|')[0] is "assembly" or "duplicate" && f.Files.Count(x => c.Files.Contains(x, StringComparer.OrdinalIgnoreCase)) >= 2);
            foreach (var f in found.Where(f => !Ignored(f)))
                foreach (var file in f.Files)
                    (_modFindings.TryGetValue(file, out var l) ? l : _modFindings[file] = []).Add(T(f.Finding.Text, f.Finding.Args));
            _modLooks = _modFindings.Keys.ToHashSet(StringComparer.OrdinalIgnoreCase);
            _modDirs = dirs;
            // (no Resource.cfg yet: adding a mod writes the standard one, so the folders are judged by it)
            _modLoadedBy = loaded ?? (rel => Compat.CfgReads(Engine.ResourceCfg, rel));
            _modCreatorGuess = ModCreators.Guess(mods);
            _modRows = mods.Select(m => new ModRow(m, _modFindings.TryGetValue(m.Path, out var l) ? l : [])
            {
                IsNew = since is { } s && Added(m) > s,
                InsideNames = m.FileType == "package" ? ModMerge.Info(docs, m)?.Originals.Select(o => o.Rel).ToList() ?? [] : [],
                DuplicateOf = dups.TryGetValue(m.Path, out var d) ? Path.GetFileNameWithoutExtension(d) : null,
                DetectedKinds = kinds.TryGetValue(m.Path, out var k) && k.Kinds.Any() ? k.Kinds.Select(x => x.ToString()).ToList()
                    : [m.FileType == "asi" ? "Asi" : m.Kind.ToString()],
            }).ToList();
            foreach (var r in _modRows) ApplyKinds(r);
            _modsLoaded = true;
            OfferResume(stopped);
            OfferPutBack(gone);
            Safe(LoadModPicturesAsync(_modRows));
            Safe(LoadMergeUpdatesAsync(LoadDefaultsAsync(g, _modRows), _modRows));
        }
        catch (Exception e) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Error, T("The launcher couldn't read your mods"), ErrorText(e)); }
        finally { _modsLoading = false; }
        _folderSig = "";
        // (after a failed read FillMods would start the read again, without end: the next visit or change tries again)
        if (_modsLoaded) FillMods(); else ModsSummary.Text = T("The launcher couldn't read your mods");
        if (_modsAgain) await LoadModsAsync();
    }

    // the game's own keys (cached; read once, in a second or two, when the game's files change) and which mods replace them
    async Task LoadDefaultsAsync(Game g, List<ModRow> rows)
    {
        try
        {
            DefaultReplacements.ForgetModIndexes();
            var found = await Task.Run(() =>
            {
                using var cts = new CancellationTokenSource(TimeSpan.FromSeconds(60));
                var gi = DefaultReplacements.Cached(g) ?? DefaultReplacements.Index(g, null, cts.Token);
                return (gi, rows.Where(r => r.File.FileType == "package").Select(r => (r, DefaultReplacements.Analyze(gi, r.File))).ToList());
            });
            if (!ReferenceEquals(rows, _modRows)) return; // (the list was read again meanwhile)
            _gameIndex = found.gi;
            foreach (var (r, d) in found.Item2) r.Defaults = d;
            _folderSig = "";
            FillMods();
        }
        catch (Exception e) when (e is not OutOfMemoryException) { App.Log(e); }
    }

    // when a mod arrived: the later of its creation (a copy) and last change (an update)
    // (read once per file and list read: the sort, the age filter and its counts ask for every mod again)
    static DateTime Added(ModFile m) => _added.GetOrAdd(m.Path, p =>
    {
        try { var fi = new FileInfo(p); return fi.CreationTime > fi.LastWriteTime ? fi.CreationTime : fi.LastWriteTime; }
        catch (IOException) { return DateTime.MinValue; }
    });
    static readonly System.Collections.Concurrent.ConcurrentDictionary<string, DateTime> _added = new(StringComparer.OrdinalIgnoreCase);

    // the player's own picture first, else the one inside the package; one at a time, behind the list
    // (a newer list read stops an older loader: every install, merge or removal reads the list again)
    async Task LoadModPicturesAsync(List<ModRow> rows)
    {
        var whole = ReferenceEquals(rows, _modRows);
        foreach (var r in rows)
        {
            if (whole && !ReferenceEquals(rows, _modRows)) return;
            try
            {
                var bytes = await Task.Run(() => ModNotes.PicturePath(r.File.Rel) is { } own ? File.ReadAllBytes(own) : Mods.Thumbnail(r.File));
                r.Image = await SaveCard.ImageOf(bytes);
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException) { }
        }
    }

    // a package's folder under Mods ("Packages\NRaas"; "" for Mods itself)
    static string DirOf(ModFile m) => m.FileType != "package" ? "" : Path.GetRelativePath("Mods", m.Folder) is var r && r == "." ? "" : r;
    static bool InDir(ModFile m, string dir) => m.FileType == "package"
        && (DirOf(m).Equals(dir, StringComparison.OrdinalIgnoreCase) || DirOf(m).StartsWith(dir + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase));
    bool Loaded(ModFile m) => m.FileType != "package" || _modLoadedBy is not { } by || by(Path.GetRelativePath("Mods", m.Rel));
    // (a folder the game loads, or one Resource.cfg names a file of, like PackedFile TinyUIFix/tiny-ui-fix.package)
    bool FolderLoaded(string dir) => _modLoadedBy is not { } by || by(Path.Combine(dir, "x.package")) || _mods.Any(m => InDir(m, dir) && m.Enabled && Loaded(m));
    static bool IsFolder(string place) => !place.StartsWith('*') && !place.StartsWith('#');

    // ---------- filling the screen ----------

    void FillMods()
    {
        FillProfileButton();
        if (_game is null) { ModsSummary.Text = T("Choose the game first."); return; }
        if (!_modsLoaded) { if (!_modsLoading) Safe(LoadModsAsync()); return; }
        _fillingMods = true;
        try
        {
            ModRow.Toggle = ToggleMod;
            ModRow.Check = OnModCheck;
            if (ModList.ItemsSource is null) { ModList.ItemsSource = _modShown; ModGrid.ItemsSource = _modShown; LoadViewPrefs(); }
            FillSide();
            var inPlace = _modRows.Where(r => _fOnly?.Contains(r.File.Rel) ?? InPlace(r, _modPlace)).ToList();
            var shown = Sorted(inPlace.Where(Matches)).ToList();
            // (the rows already made say where they are, or stop saying it, with the place shown)
            if (ModRow.ShowPlace == IsFolder(_modPlace)) { ModRow.ShowPlace = !ModRow.ShowPlace; foreach (var r in _modRows) r.Refresh(); }
            Sync(shown);
            ModsSelectAll.Visibility = ModsSelectNone.Visibility = Visibility.Visible;
            ModList.Visibility = ModListHead.Visibility = _modsGrid ? Visibility.Collapsed : Visibility.Visible;
            ModGrid.Visibility = _modsGrid ? Visibility.Visible : Visibility.Collapsed;
            ModsViewList.IsChecked = !_modsGrid;
            ModsViewGallery.IsChecked = _modsGrid;
            ModsViewListIcon.Stroke = Res(_modsGrid ? "ApexMutedBrush" : "TextFillColorPrimaryBrush");
            ModsViewGalleryIcon.Stroke = Res(_modsGrid ? "TextFillColorPrimaryBrush" : "ApexMutedBrush");
            HuntBanner();
            ShowMergeUpdates();

            // empty: say what to do here
            ModsEmpty.Visibility = shown.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
            (ModsEmptyIcon.Kind, ModsEmptyText.Text) = inPlace.Count > 0 ? ("search", T("No mod matches your search and filters. Clear them to see all {0}.", inPlace.Count))
                : _modPlace switch
                {
                    NewMods => ("sparkles", T("Nothing new since you last played.")),
                    LookMods => ("circle-check", T("No mod needs a look.")),
                    DupMods => ("circle-check", T("No duplicate mods.")),
                    OffMods => ("power", T("Every mod is on.")),
                    _ when _modPlace.StartsWith('#') => ("tag", T("No mod has this tag yet. Drag mods onto it, or add it in a mod's details.")),
                    _ => ("folder-open", T("Nothing here yet. Drag mods here, drop files from Explorer, or use Add.")),
                };

            // the header: where this is, what it holds
            var (crumb, title) = PlaceTitle(_modPlace);
            ModsCrumb.Text = crumb;
            ModsCrumb.Visibility = crumb.Length > 0 ? Visibility.Visible : Visibility.Collapsed;
            ModsTitle.Text = title;
            ModsPlacesText.Text = title;
            var off = inPlace.Count(r => !r.File.Enabled);
            var looks = inPlace.Count(NeedsLook);
            ModsSummary.Text = string.Join(" · ", new[]
            {
                inPlace.Count == 1 ? T("1 file") : T("{0} files", inPlace.Count), ModRow.SizeText(inPlace.Sum(r => r.File.Size)),
                off > 0 ? T("{0} off", off) : null, looks > 0 ? T("{0} need a look", looks) : null,
                IsFolder(_modPlace) && !FolderLoaded(_modPlace) ? T("the game does not load this folder") : null,
            }.Where(x => x is not null));
            ModsAdd.IsEnabled = true; // (from a place that is no folder, files go into Mods › Packages; the preview says where)
            FillTypes(inPlace);
            FillChips(); // (after the types: it leaves out the ones they show)
            FillSortText();
            FillFooter();
        }
        finally { _fillingMods = false; }
        if (_pickOnce)
        {
            _pickOnce = false;
            var list = _modsGrid ? (ListViewBase)ModGrid : ModList;
            list.SelectedItems.Clear();
            foreach (var r in _modShown) list.SelectedItems.Add(r);
        }
        FillModDetails();
        FindFollows();
        OrderFollows();
    }

    // the shown list changed: remove and insert rows in place, so the list animates instead of being rebuilt
    void Sync(List<ModRow> shown)
    {
        if (_modShown.SequenceEqual(shown)) return;
        var keep = shown.ToHashSet();
        var had = _modShown.ToHashSet();
        // a big change (a search over thousands of mods, a new sort order) is one reset, the selection put back; animating
        // it would raise and animate an event per row
        var changes = _modShown.Count(r => !keep.Contains(r)) + shown.Count(r => !had.Contains(r));
        if (changes > 200 || shown.Count > 200 && !_modShown.Where(keep.Contains).SequenceEqual(shown.Where(had.Contains)))
        {
            var picked = Picked().Where(keep.Contains).ToList();
            _modShown.Reset(shown);
            var list = _modsGrid ? (ListViewBase)ModGrid : ModList;
            foreach (var row in picked) list.SelectedItems.Add(row);
            return;
        }
        var chosen = Picked().Where(keep.Contains).ToList();
        for (int i = _modShown.Count - 1; i >= 0; i--) if (!keep.Contains(_modShown[i])) _modShown.RemoveAt(i);
        for (int i = 0; i < shown.Count; i++)
        {
            if (i < _modShown.Count && ReferenceEquals(_modShown[i], shown[i])) continue;
            var at = _modShown.IndexOf(shown[i]);
            if (at >= 0) _modShown.Move(at, i); else _modShown.Insert(i, shown[i]);
        }
        // (a row moved to its new place is no longer chosen)
        var view = _modsGrid ? (ListViewBase)ModGrid : ModList;
        foreach (var row in chosen.Except(Picked()).ToList()) view.SelectedItems.Add(row);
    }

    (string Crumb, string Title) PlaceTitle(string place) => place switch
    {
        AllMods => ("", T("All mods")), NewMods => ("", T("New since last play")), DefaultMods => ("", T("Default replacements")), LookMods => ("", T("Needs a look")), DupMods => ("", T("Duplicates")),
        OffMods => ("", T("Turned off")), MergedMods => ("", T("Merges")), AsiMods => ("", T("Game plugins")),
        _ when place.StartsWith('#') => (T("Tag"), place[1..]),
        "" => ("", "Mods"),
        _ => (string.Join(" › ", new[] { "Mods" }.Concat(place.Split(Path.DirectorySeparatorChar).SkipLast(1))), Path.GetFileName(place)),
    };

    bool InPlace(ModRow r, string place)
    {
        var m = r.File;
        return place switch
        {
            AllMods => m.FileType == "package",
            NewMods => r.IsNew,
            DefaultMods => r.Defaults.IsDefault,
            LookMods => NeedsLook(r),
            DupMods => r.DuplicateOf is not null,
            OffMods => !m.Enabled,
            MergedMods => r.Inside > 0,
            AsiMods => m.FileType == "asi",
            _ when place.StartsWith('#') => ModNotes.TagsOf(m.Rel).Contains(place[1..], StringComparer.OrdinalIgnoreCase),
            _ => InDir(m, place),
        };
    }

    // a finding, or on in a place the game does not load: the side pane's Needs a look, the state filter and the summary alike
    bool NeedsLook(ModRow r) => r.Findings.Count > 0 || !Loaded(r.File) && r.File.Enabled;

    bool Matches(ModRow r)
    {
        var m = r.File;
        var q = ModSearch.Text?.Trim() ?? "";
        if (q.Length > 0 && !(m.Rel.Contains(q, StringComparison.OrdinalIgnoreCase)
            || (ModNotes.Get(m.Rel)?.Notes?.Contains(q, StringComparison.OrdinalIgnoreCase) ?? false)
            || ModNotes.TagsOf(m.Rel).Any(t => t.Contains(q, StringComparison.OrdinalIgnoreCase))
            || (CreatorOf(m)?.Contains(q, StringComparison.OrdinalIgnoreCase) ?? false)
            || r.Kinds.Any(k => KindLabel(k).Contains(q, StringComparison.OrdinalIgnoreCase))
            || r.InsideNames.Any(n => n.Contains(q, StringComparison.OrdinalIgnoreCase))
            || _contentNames.TryGetValue(m.Path, out var c) && c.Any(n => n.Contains(q, StringComparison.OrdinalIgnoreCase))))
            return false;
        if (_fFiles.Count > 0 && !_fFiles.Contains(m.FileType)) return false;
        if (_fKinds.Count > 0 && !r.Kinds.Any(_fKinds.Contains)) return false;
        if (_fStates.Count > 0 && !_fStates.Any(s => s switch
            {
                "on" => m.Enabled, "off" => !m.Enabled, "look" => NeedsLook(r), "new" => r.IsNew, "dup" => r.DuplicateOf is not null, "default" => r.Defaults.IsDefault, _ => false,
            })) return false;
        if (_fTags.Count > 0 && !_fTags.Any(t => t == "" ? ModNotes.TagsOf(m.Rel).Count == 0 : ModNotes.TagsOf(m.Rel).Contains(t, StringComparer.OrdinalIgnoreCase))) return false;
        if (_fCreators.Count > 0 && !_fCreators.Contains(CreatorOf(m) ?? "")) return false;
        if (_fAddedDays != 0 && !AddedWithin(m, _fAddedDays)) return false;
        if (_fSizeMb > 0 && m.Size < (long)_fSizeMb << 20) return false;
        return true;
    }

    IEnumerable<ModRow> Sorted(IEnumerable<ModRow> rows) => _modSort switch
    {
        1 => rows.OrderByDescending(r => r.File.Size),
        2 => rows.OrderBy(r => KindLabel(r.Kinds[0])).ThenBy(r => r.Name, StringComparer.OrdinalIgnoreCase),
        3 => rows.OrderBy(r => r.File.Folder, StringComparer.OrdinalIgnoreCase).ThenBy(r => r.Name, StringComparer.OrdinalIgnoreCase),
        4 => rows.OrderByDescending(r => Added(r.File)),
        5 => rows.OrderBy(r => r.Findings.Count > 0 || r.DuplicateOf is not null ? 0 : 1).ThenBy(r => r.Name, StringComparer.OrdinalIgnoreCase),
        _ => rows.OrderBy(r => r.Name, StringComparer.OrdinalIgnoreCase),
    };

    List<ModRow> Picked() => (_modsGrid ? ModGrid.SelectedItems : ModList.SelectedItems).OfType<ModRow>().ToList();
    static bool Mine(ModRow r) => !r.File.Locked && r.File.FileType == "package";
    // (objects, build items or Create a Sim parts: a save that uses them loses them when it is saved without the mod)
    static bool HasItems(ModRow r) => r.Kinds.Any(k => k.StartsWith("Buy") || k.StartsWith("Build") || KindGroup(k) is 1 or 2 or 3);

    // ---------- the side pane ----------

    sealed record Place(string Key, string Label, string Icon, int Count, int Depth = 0, string? Color = null, bool Warn = false);

    void FillSide()
    {
        var dirs = _modDirs.Concat(_mods.Where(m => m.FileType == "package").Select(DirOf).Where(d => d.Length > 0))
            .Distinct(StringComparer.OrdinalIgnoreCase).Order(StringComparer.OrdinalIgnoreCase).ToList();
        int N(string place) => _modRows.Count(r => InPlace(r, place));
        // each package counted in its folder and every folder above, in one pass (a count per folder walked every mod)
        var perDir = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        foreach (var m in _mods.Where(m => m.FileType == "package"))
            for (var d = DirOf(m); d.Length > 0; d = Path.GetDirectoryName(d) ?? "") perDir[d] = perDir.GetValueOrDefault(d) + 1;
        var groups = new List<(string Key, string Label, string? Add, List<Place> Items)>
        {
            ("library", T("Library"), null, new List<Place> { new(AllMods, T("All mods"), "layers", N(AllMods)) }
                .Concat(new[] { new Place(AsiMods, T("Game plugins (ASI)"), "plug", N(AsiMods)), new(NewMods, T("New since last play"), "sparkles", N(NewMods)), new(DefaultMods, T("Default replacements"), "replace", N(DefaultMods)), new(LookMods, T("Needs a look"), "triangle-alert", N(LookMods), Warn: true),
                    new(DupMods, T("Duplicates"), "copy", N(DupMods)), new(MergedMods, T("Merges"), "merge", N(MergedMods)), new(OffMods, T("Turned off"), "power-off", N(OffMods)) }.Where(p => p.Count > 0 || p.Key == _modPlace)).ToList()),
            ("folders", T("Folders"), "folder", dirs.Select(d => new Place(d, Path.GetFileName(d), "folder", perDir.GetValueOrDefault(d), d.Count(c => c == Path.DirectorySeparatorChar))).ToList()),
            ("tags", T("Tags"), "tag", ModNotes.Tags.Select(t => new Place("#" + t.Name, t.Name, "", N("#" + t.Name), Color: t.Color)).ToList()),
        };
        if (!groups.SelectMany(g => g.Items).Any(p => p.Key.Equals(_modPlace, StringComparison.OrdinalIgnoreCase))) _modPlace = AllMods;

        // a search keeps the places whose name has it, and the folders above a folder that has it (so the tree still reads)
        var q = _sideQuery;
        if (q.Length > 0)
            for (int gi = 0; gi < groups.Count; gi++)
            {
                var hits = groups[gi].Items.Where(p => p.Label.Contains(q, StringComparison.OrdinalIgnoreCase)).ToList();
                var keep = groups[gi].Items.Where(p => hits.Contains(p) || groups[gi].Key == "folders" && hits.Any(h => h.Key.StartsWith(p.Key + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))).ToList();
                groups[gi] = groups[gi] with { Items = keep };
            }
        var sig = q + "?" + string.Join("|", groups.Select(g => g.Key + (_collapsed.Contains(g.Key) ? "-" : "+") + string.Join(",", g.Items.Select(p => $"{p.Key}:{p.Count}:{p.Color}")))) + Lang;
        if (sig == _folderSig) { SelectPlace(); return; }
        _folderSig = sig;
        var items = new List<FrameworkElement>();
        foreach (var (key, label, add, places) in groups)
        {
            if (q.Length > 0 && places.Count == 0) continue;
            items.Add(GroupHeader(key, label, add));
            if (_collapsed.Contains(key) && q.Length == 0) continue;
            foreach (var p in places) items.Add(PlaceItem(p));
            if (key == "tags" && q.Length == 0) items.Add(PlaceItem(new Place(NewTag, T("New tag"), "plus", -1)));
        }
        if (q.Length > 0 && items.Count == 0) items.Add(new TextBlock { Text = T("No folders or tags match “{0}”.", q), Style = (Style)Application.Current.Resources["ApexMuted"], Margin = new Thickness(10, 4, 10, 0) });
        ModFolders.ItemsSource = items;
        SelectPlace();
    }

    string _sideQuery = "";
    int _sideTyped;
    void OnModSideSearch(object sender, TextChangedEventArgs e)
    {
        var mine = ++_sideTyped;
        After(220, () =>
        {
            if (mine != _sideTyped || ModSideSearch.Text.Trim() == _sideQuery) return;
            _sideQuery = ModSideSearch.Text.Trim();
            var typing = ModSideSearch.FocusState != FocusState.Unfocused;
            FillSide();
            if (typing) ModSideSearch.Focus(FocusState.Programmatic); // (the rebuilt list must not take the keys still being typed)
        });
    }
    void OnModSideSearchKey(object sender, Microsoft.UI.Xaml.Input.KeyRoutedEventArgs e)
    {
        if (e.Key == Windows.System.VirtualKey.Escape && ModSideSearch.Text.Length > 0) { ModSideSearch.Text = ""; e.Handled = true; }
    }

    void SelectPlace() => ModFolders.SelectedItem = (ModFolders.ItemsSource as List<FrameworkElement>)?.FirstOrDefault(i => i.Tag as string == _modPlace);

    FrameworkElement GroupHeader(string key, string label, string? add) => SideGroup(key, label, () => { _folderSig = ""; FillSide(); },
        add is null ? null : (add == "tag" ? T("New tag") : T("New folder"), () => { if (add == "tag") Safe(NewTagAsync(null)); else Safe(NewFolderAsync(NewFolderParent())); }));

    FrameworkElement PlaceItem(Place p)
    {
        // (as tall as the row, a little wider than its text: a held mod sees a full row light up, not a thin line)
        var g = new Grid { ColumnSpacing = 12, Tag = p.Key, Padding = new Thickness(16 * p.Depth + 6, 0, 6, 0), Margin = new Thickness(-6, 2, -6, 2), MinHeight = 28, Background = Res("ApexClearBrush") };
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        g.ColumnDefinitions.Add(new ColumnDefinition());
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var dim = IsFolder(p.Key) && !FolderLoaded(p.Key);
        var fg = p.Warn ? Res("ApexWarningBrush") : Res("ApexMutedBrush");
        g.Children.Add(p.Color is { } c
            ? new Microsoft.UI.Xaml.Shapes.Ellipse { Width = 10, Height = 10, Fill = TagDot.BrushOf(c), Margin = new Thickness(3, 0, 3, 0), VerticalAlignment = VerticalAlignment.Center }
            : PlaceIcon());
        FrameworkElement PlaceIcon() { var i = Lucide.Icon(p.Icon, 16, fg); (i.VerticalAlignment, i.Opacity) = (VerticalAlignment.Center, dim || p.Count == 0 ? 0.55 : 1); return i; }
        var name = new TextBlock { Text = p.Label, FontSize = 13, TextTrimming = TextTrimming.CharacterEllipsis, VerticalAlignment = VerticalAlignment.Center, Opacity = dim || p.Count == 0 ? 0.55 : 1 };
        if (p.Warn) name.Foreground = fg;
        Grid.SetColumn(name, 1);
        g.Children.Add(name);
        var n = new TextBlock { Text = p.Count <= 0 ? "" : p.Count.ToString(), FontSize = 12, Foreground = fg, VerticalAlignment = VerticalAlignment.Center };
        Grid.SetColumn(n, 2);
        g.Children.Add(n);
        ToolTipService.SetToolTip(g, dim ? T("{0}: the game does not load packages from this folder (Mods\\Resource.cfg).", p.Label) : p.Label);
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(g, p.Count < 0 ? p.Label : $"{p.Label} {p.Count}");

        if (IsFolder(p.Key))
        {
            var dir = p.Key;
            DropTarget(g, () => _dragFolder is { } f ? CanNest(f, dir) : _dragRows is not null,
                () => _dragFolder is { } f ? T("Move {0} into {1}", Path.GetFileName(f), p.Label) : T("Move to {0}", p.Label),
                () => { if (_dragFolder is { } f) Safe(MoveFolderAsync(f, dir)); else if (_dragRows is { } rows) MoveMods(rows, dir); });
            g.DoubleTapped += (_, _) => BeginRename(g, name, dir);
            g.KeyDown += (_, e) => { if (e.Key == Windows.System.VirtualKey.F2) { e.Handled = true; BeginRename(g, name, dir); } };
            var menu = new MenuFlyout();
            menu.Items.Add(MenuItem(T("Rename"), () => BeginRename(g, name, dir), "pencil", Windows.System.VirtualKey.F2));
            menu.Items.Add(MenuItem(T("New folder inside"), () => Safe(NewFolderAsync(dir)), "folder-plus"));
            menu.Items.Add(MenuItem(T("Turn on all mods inside"), () => SetMods(_modRows.Where(r => InDir(r.File, dir) && Mine(r)).ToList(), true), "power"));
            menu.Items.Add(MenuItem(T("Turn off all mods inside"), () => SetMods(_modRows.Where(r => InDir(r.File, dir) && Mine(r)).ToList(), false), "power-off"));
            menu.Items.Add(MenuItem(T("Merge this folder…"), () => Safe(MergeAsync(_modRows.Where(r => InDir(r.File, dir) && Mine(r)).ToList(), Path.GetFileName(dir), dir)), "merge"));
            menu.Items.Add(MenuItem(T("Open folder"), () => OpenFolder(Path.Combine(Docs, "Mods", dir)), "folder-search"));
            menu.Items.Add(new MenuFlyoutSeparator());
            menu.Items.Add(MenuItem(T("Delete folder"), () => Safe(DeleteFolderAsync(dir)), "trash-2"));
            g.ContextFlyout = menu;
        }
        else if (p.Key.StartsWith('#'))
        {
            var tag = p.Label;
            DropTarget(g, () => _dragRows is not null, () => T("Tag as {0}", tag), () => { if (_dragRows is { } rows) TagMods(rows, tag, true); });
            var menu = new MenuFlyout();
            menu.Items.Add(MenuItem(T("Edit tag"), () => Safe(EditTagAsync(tag)), "pencil"));
            menu.Items.Add(MenuItem(T("Delete tag"), () => Safe(DeleteTagAsync(tag)), "trash-2"));
            g.ContextFlyout = menu;
        }
        else if (p.Key == OffMods) DropTarget(g, () => _dragRows is not null, () => T("Turn off"), () => { if (_dragRows is { } rows) SetMods(rows, false); });
        return g;
    }

    // a folder can be dragged into another; the list drags it (a row made draggable itself takes the click, and a click on a
    // folder then picked nothing)
    void OnFolderDragStart(object sender, DragItemsStartingEventArgs e)
    {
        if (e.Items.FirstOrDefault() is FrameworkElement { Tag: string key } && IsFolder(key))
        {
            _dragFolder = key;
            _dragRows = null;
            e.Data.SetText(key);
            e.Data.RequestedOperation = DataPackageOperation.Move;
        }
        else e.Cancel = true;
    }

    void OnFolderDragDone(ListViewBase sender, DragItemsCompletedEventArgs e) { _dragFolder = null; DragEnded?.Invoke(); }

    // (a drag that ends anywhere, Esc included, puts out every lit target)
    static event Action? DragEnded;

    static bool CanNest(string folder, string into) =>
        !into.Equals(folder, StringComparison.OrdinalIgnoreCase) && !into.StartsWith(folder + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)
        && !string.Equals(Path.GetDirectoryName(folder) ?? "", into, StringComparison.OrdinalIgnoreCase);

    // a place that takes a drop: it lights up and grows a little while something is held over it
    static void DropTarget(Grid g, Func<bool> can, Func<string> caption, Action drop)
    {
        g.AllowDrop = true;
        var normal = g.Background;
        g.CornerRadius = new CornerRadius(4);
        g.BorderThickness = new Thickness(1);
        g.Padding = new Thickness(Math.Max(0, g.Padding.Left - 1), 0, Math.Max(0, g.Padding.Right - 1), 0); // (the edge it lights up takes no room)
        g.BorderBrush = Res("ApexClearBrush");
        // (the tint fades in and out; no scaling, which blurred the text and shifted the row under the pointer)
        if (AnimationsOn) g.BackgroundTransition = new BrushTransition { Duration = TimeSpan.FromMilliseconds(100) };
        var lit = false;
        void Light(bool on)
        {
            if (on == lit) return;
            lit = on;
            g.Background = on ? new SolidColorBrush(((SolidColorBrush)Res("ApexAccentBrush")).Color) { Opacity = 0.28 } : normal;
            g.BorderBrush = on ? Res("ApexAccentBrush") : Res("ApexClearBrush");
        }
        g.DragEnter += (_, _) => { if (can()) Light(true); };
        void Out() => Light(false);
        g.Loaded += (_, _) => DragEnded += Out;
        g.Unloaded += (_, _) => DragEnded -= Out;
        // (leaving for the row's own text also raises a leave: only a pointer really outside the row puts the light out)
        g.DragLeave += (_, e) =>
        {
            var at = e.GetPosition(g);
            if (at.X <= 0 || at.Y <= 0 || at.X >= g.ActualWidth || at.Y >= g.ActualHeight) Light(false);
        };
        g.DragOver += (_, e) =>
        {
            if (!can()) return;
            Light(true);
            e.AcceptedOperation = DataPackageOperation.Move;
            e.DragUIOverride.Caption = caption();
        };
        g.Drop += (_, _) => { Light(false); if (can()) drop(); };
    }

    static bool AnimationsOn => new Windows.UI.ViewManagement.UISettings().AnimationsEnabled;

    static IconElement MenuIcon(string name, Brush? brush = null) => Lucide.Element(name, brush);

    static MenuFlyoutItem MenuItem(string text, Action click, string? icon = null, Windows.System.VirtualKey? key = null, bool danger = false)
    {
        var i = new MenuFlyoutItem { Text = text };
        if (icon is not null) i.Icon = MenuIcon(icon, danger ? Res("ApexErrorBrush") : null);
        if (key is { } k) i.KeyboardAcceleratorTextOverride = k == Windows.System.VirtualKey.Space ? T("Space") : k.ToString();
        if (danger) i.Foreground = Res("ApexErrorBrush");
        i.Click += (_, _) => click();
        return i;
    }

    void OnModFolderPicked(object sender, SelectionChangedEventArgs e)
    {
        if (_fillingMods) return;
        if (ModFolders.SelectedItem is not FrameworkElement { Tag: string key } || key == "-") { DispatcherQueue.TryEnqueue(SelectPlace); return; }
        if (key == NewTag) { DispatcherQueue.TryEnqueue(() => { SelectPlace(); Safe(NewTagAsync(null)); }); return; }
        if (key == _modPlace) return; // (the side pane filled again, folded or searched, picks the same place: "Show in Mods" and the selection stay)
        (_modPlace, _fOnly) = (key, null);
        ClearModSearch();
        ModList.SelectedItems.Clear();
        ModGrid.SelectedItems.Clear();
        SaveViewPrefs();
        DispatcherQueue.TryEnqueue(FillMods);
    }

    // a narrow window: the side pane becomes this button's menu
    void OnModsPlaces(object sender, RoutedEventArgs e)
    {
        var menu = new MenuFlyout();
        menu.Items.Add(MenuItem(T("Profile: {0}", ProfileName()), () => DispatcherQueue.TryEnqueue(() => ShowProfiles(ModsPlaces)), "layers"));
        menu.Items.Add(new MenuFlyoutSeparator());
        void Add(string key, string label, string icon)
        {
            var i = new ToggleMenuFlyoutItem { Text = label, IsChecked = key == _modPlace, Icon = MenuIcon(icon) };
            i.Click += (_, _) => { (_modPlace, _fOnly) = (key, null); ClearModSearch(); SaveViewPrefs(); _folderSig = ""; FillMods(); };
            menu.Items.Add(i);
        }
        foreach (var (k, l, i) in new[] { (AllMods, T("All mods"), "layers"), (AsiMods, T("Game plugins (ASI)"), "plug"), (NewMods, T("New since last play"), "sparkles"), (DefaultMods, T("Default replacements"), "replace"), (LookMods, T("Needs a look"), "triangle-alert"),
                     (DupMods, T("Duplicates"), "copy"), (MergedMods, T("Merges"), "merge"), (OffMods, T("Turned off"), "power-off") }) Add(k, l, i);
        menu.Items.Add(new MenuFlyoutSeparator());
        foreach (var d in _modDirs) Add(d, new string(' ', 3 * d.Count(c => c == Path.DirectorySeparatorChar)) + Path.GetFileName(d), "folder");
        if (ModNotes.Tags.Count > 0) menu.Items.Add(new MenuFlyoutSeparator());
        foreach (var t in ModNotes.Tags) Add("#" + t.Name, t.Name, "tag");
        menu.ShowAt(ModsPlaces);
    }

    // ---------- renaming a folder in place ----------

    void BeginRename(Grid row, TextBlock label, string dir)
    {
        if (row.Children.OfType<TextBox>().Any()) return;
        var box = new TextBox { Text = Path.GetFileName(dir), MinWidth = 0, Padding = new Thickness(6, 2, 6, 2), FontSize = 13 };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(box, T("New name"));
        Grid.SetColumn(box, 1);
        Grid.SetColumnSpan(box, 2);
        label.Visibility = Visibility.Collapsed;
        row.Children.Add(box);
        box.Loaded += (_, _) => { box.Focus(FocusState.Programmatic); box.SelectAll(); };
        var done = false;
        void End(bool save)
        {
            if (done) return;
            done = true;
            row.Children.Remove(box);
            label.Visibility = Visibility.Visible;
            if (save && box.Text.Trim() is { Length: > 0 } name && name != Path.GetFileName(dir)) Safe(RenameFolderAsync(dir, name));
        }
        box.KeyDown += (_, e) =>
        {
            if (e.Key == Windows.System.VirtualKey.Enter) { e.Handled = true; End(true); }
            else if (e.Key == Windows.System.VirtualKey.Escape) { e.Handled = true; End(false); }
        };
        box.LostFocus += (_, _) => End(OnScreen(box));
    }

    // (a rebuild, as a resize into another layout makes, takes a rename box away and its focus with it: that is not the
    // player done typing, so the half-typed name is not saved)
    bool OnScreen(UIElement e)
    {
        for (DependencyObject? p = e; p is not null; p = Microsoft.UI.Xaml.Media.VisualTreeHelper.GetParent(p))
        {
            if (p is UIElement { Visibility: Visibility.Collapsed }) return false;
            if (p == Content) return true;
        }
        return false;
    }

    // ---------- folders ----------

    async Task<string?> AskName(string title, string initial, string yes)
    {
        var box = new TextBox { Text = initial, Width = Design.Dialogs.Small };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(box, title);
        box.Loaded += (_, _) => box.SelectAll();
        var d = new ContentDialog { Tag = "pencil", Title = title, Content = box, PrimaryButtonText = yes, CloseButtonText = T("Cancel"), DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot };
        void Check() => d.IsPrimaryButtonEnabled = box.Text.Trim().Length > 0;
        box.TextChanged += (_, _) => Check();
        Check();
        return await ShowDialog(d) == ContentDialogResult.Primary && box.Text.Trim().Length > 0 ? box.Text : null;
    }

    // new folders and files go in the chosen folder, else in Packages (made then, when the game loads it), else in Mods
    string NewFolderParent() => IsFolder(_modPlace) ? _modPlace : _modDirs.FirstOrDefault(d => d.Equals("Packages", StringComparison.OrdinalIgnoreCase)) 
        ?? (FolderLoaded("Packages") ? "Packages" : "");

    async Task NewFolderAsync(string parent)
    {
        if (await AskName(T("New folder"), T("New folder"), T("Create")) is not { } name) return;
        await ModsChange(() => { _modPlace = ModLibrary.CreateFolder(Docs, parent, name); }, T("Folder created"));
    }

    async Task RenameFolderAsync(string dir, string name)
    {
        string? to = null;
        var locked = LockedFiles();
        await ModsChange(() =>
        {
            to = ModLibrary.RenameFolder(Docs, dir, name, locked);
            if (_modPlace.Equals(dir, StringComparison.OrdinalIgnoreCase) || _modPlace.StartsWith(dir + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
                _modPlace = to + _modPlace[dir.Length..];
        }, T("Folder renamed"), () => { if (to is not null) Safe(RenameFolderAsync(to, Path.GetFileName(dir))); });
    }

    async Task MoveFolderAsync(string dir, string into)
    {
        string? to = null;
        var from = Path.GetDirectoryName(dir) ?? "";
        var locked = LockedFiles();
        await ModsChange(() =>
        {
            to = ModLibrary.MoveFolder(Docs, dir, into, locked);
            if (_modPlace.Equals(dir, StringComparison.OrdinalIgnoreCase)) _modPlace = to;
        }, T("{0} moved into {1}", Path.GetFileName(dir), Path.GetFileName(into)), () => { if (to is not null) Safe(MoveFolderAsync(to, from)); });
    }

    async Task DeleteFolderAsync(string dir)
    {
        if (!await Confirm(T("Delete this folder?"), T("{0} is deleted. Only empty folders can be deleted, so no mod is lost.", Path.GetFileName(dir)), T("Delete"), danger: true)) return;
        await ModsChange(() => { ModLibrary.DeleteFolder(Docs, dir); _modPlace = Path.GetDirectoryName(dir) is { Length: > 0 } up ? up : AllMods; }, T("Folder deleted"));
    }

    // ---------- changes made outside the launcher ----------

    // The game's Documents folder is watched, and the Gallery's folders kept elsewhere. A change made while the launcher's
    // window is not in front (in Explorer, a download, the game saving or taking a picture) shows on its screen a moment
    // later, or when that screen is opened. The launcher's own changes show themselves.
    // shortcut: a change made while the window is in front (a download finishing behind it) waits for the next visit or change.
    readonly List<FileSystemWatcher> _docsWatch = [];
    string _docsWatched = "";
    List<string> _galDirs = [];
    readonly HashSet<int> _outside = []; // (the screens a change touched; lock: the watchers' threads)
    volatile bool _windowFront = true;
    DispatcherTimer? _outsideSettle;

    void WatchDocs()
    {
        var docs = _game is null ? "" : Docs;
        List<string> gal = [], dirs = [];
        try
        {
            gal = docs.Length == 0 ? [] : Gallery.PictureFolders(docs).Concat(Gallery.VideoFolders(docs)).Select(d => Path.GetFullPath(d).TrimEnd(Path.DirectorySeparatorChar)).ToList();
            dirs = docs.Length == 0 ? [] : gal.Prepend(Path.GetFullPath(docs).TrimEnd(Path.DirectorySeparatorChar)).Where(Directory.Exists).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
        }
        catch (Exception e) { App.Log(e); }
        if (string.Join('|', dirs).Equals(_docsWatched, StringComparison.OrdinalIgnoreCase)) return;
        _docsWatched = string.Join('|', dirs);
        _galDirs = gal;
        foreach (var w in _docsWatch) w.Dispose();
        _docsWatch.Clear();
        foreach (var dir in dirs)
            try
            {
                var w = new FileSystemWatcher(dir) { IncludeSubdirectories = dir == dirs[0], NotifyFilter = NotifyFilters.FileName | NotifyFilters.DirectoryName | NotifyFilters.LastWrite | NotifyFilters.Size, InternalBufferSize = 64 * 1024 };
                var root = dirs[0];
                w.Created += (_, e) => Seen(ScreenOf(root, e.FullPath));
                w.Deleted += (_, e) => Seen(ScreenOf(root, e.FullPath));
                w.Changed += (_, e) => Seen(ScreenOf(root, e.FullPath));
                w.Renamed += (_, e) => { Seen(ScreenOf(root, e.OldFullPath)); Seen(ScreenOf(root, e.FullPath)); };
                w.Error += (_, _) => { foreach (var s in new[] { ModsScreen, SavesScreen, GalleryScreen, WorldsScreen }) Seen(s); }; // (too many changes at once, a game save or load: all read again once the window is back)
                w.EnableRaisingEvents = true;
                _docsWatch.Add(w);
            }
            catch (Exception e) when (e is IOException or ArgumentException or UnauthorizedAccessException) { App.Log(e); }
    }

    // the screen that shows what is at this path, or -1
    int ScreenOf(string docs, string path)
    {
        var dir = Path.GetDirectoryName(path) ?? "";
        if (_galDirs.Any(g => g.Equals(dir, StringComparison.OrdinalIgnoreCase))) return GalleryScreen;
        if (!path.StartsWith(docs + "\\", StringComparison.OrdinalIgnoreCase)) return -1;
        var top = path[(docs.Length + 1)..].Split(Path.DirectorySeparatorChar)[0];
        return top.ToLowerInvariant() switch { "mods" => ModsScreen, "saves" => SavesScreen, "installedworlds" => WorldsScreen, _ => -1 };
    }

    void Seen(int screen)
    {
        if (screen < 0 || _windowFront) return;
        lock (_outside) _outside.Add(screen);
        // (shown once the changes settle: a save or a copy is many files)
        DispatcherQueue.TryEnqueue(() =>
        {
            if (_outsideSettle is null)
            {
                _outsideSettle = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(1200) };
                _outsideSettle.Tick += (_, _) => { _outsideSettle.Stop(); OutsideCheck(); };
            }
            _outsideSettle.Stop();
            _outsideSettle.Start();
        });
    }

    void OnWindowActivated(object sender, WindowActivatedEventArgs e)
    {
        _windowFront = e.WindowActivationState != WindowActivationState.Deactivated;
        if (_windowFront) { WatchDocs(); OutsideCheck(); }
    }

    // the screen in view read again when a change outside touched it (not while the launcher applies changes: it stays
    // marked until the next look). A read under way reads again once it ends.
    void OutsideCheck()
    {
        if (_busy || !AppWindow.IsVisible) return; // (hidden while playing: read when the window comes back)
        lock (_outside) if (!_outside.Remove(_step)) return;
        switch (_step)
        {
            case ModsScreen: Safe(ModsAgain()); break;
            case SavesScreen: FillSaves(); break;
            case WorldsScreen: BuildWorlds(); break;
            // (laid again only for a picture come or gone: the board keeps its place otherwise)
            case GalleryScreen:
                if (_behind || _game is null || _gal is null) break;
                if (!Gallery.List(Docs).Select(p => p.Path).SequenceEqual(_galPics.Select(p => p.Path), StringComparer.OrdinalIgnoreCase)) BuildGallery();
                break;
        }
    }

    // a change to the folders or files: done off the window's thread (one another program holds is waited for), said on the bar
    // (with Undo when it can be undone), the list read again
    async Task ModsChange(Action work, string done, Action? undo = null)
    {
        if (ModsBusy()) return;
        try { await ModWork(() => { work(); return 0; }); ModsResult(done, undo); }
        catch (Exception e) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Error, T("Nothing was changed"), ErrorText(e)); }
        _modsLoaded = false;
        _folderSig = "";
        await LoadModsAsync();
    }

    // the same for a change that takes a while, off the window's thread
    async Task ModsWork(Action work, string done)
    {
        try { await ModWork(() => { work(); return 0; }); ModsResult(done, null); }
        catch (Exception e) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Error, T("The launcher could not finish"), ErrorText(e)); }
        await ModsAgain();
    }

    // read again, with the health check: what it said may be about files that are no longer there
    async Task ModsAgain()
    {
        _modsLoaded = false;
        _folderSig = "";
        await LoadModsAsync();
        RefreshGame();
    }

    void ModsResult(string done, Action? undo, string detail = "", InfoBarSeverity severity = InfoBarSeverity.Success)
    {
        _modUndo = undo;
        SetInfo(ModsInfo, severity, done, detail, undo is null ? null : T("Undo"), undo is null ? null : () =>
        {
            // (other work moves files now: Undo stays for after it)
            if (_busy) { ModsInfo.Message = T("The launcher is applying changes"); return; }
            var u = _modUndo;
            _modUndo = null;
            ModsInfo.IsOpen = false;
            u?.Invoke();
        });
        // (what went well goes by itself, as in Saves; what can be undone and the rest stay until they are closed)
        var mine = ++_modsNote;
        if (severity == InfoBarSeverity.Success && undo is null) After(7000, () => { if (mine == _modsNote && ModsInfo.Title == done) ModsInfo.IsOpen = false; });
    }
    int _modsNote;

    // ---------- moving, switching, adding ----------

    void OnModDragStart(object sender, DragItemsStartingEventArgs e)
    {
        _dragFolder = null;
        _dragRows = e.Items.OfType<ModRow>().Where(Mine).ToList();
        if (_dragRows.Count == 0) { e.Cancel = true; _dragRows = null; return; }
        e.Data.RequestedOperation = DataPackageOperation.Move;
        e.Data.SetText(string.Join("\n", _dragRows.Select(r => r.Name)));
    }

    // (a drag let go outside a target or cancelled with Esc: a later drop from Explorer must not act on these rows)
    void OnModDragDone(ListViewBase sender, DragItemsCompletedEventArgs e) { _dragRows = null; DragEnded?.Invoke(); }

    // the files the launcher installed (Components turns them on and off): a folder holding one stays where it is
    List<string> LockedFiles() => _mods.Where(m => m.Locked).Select(m => m.Path).ToList();

    // true while other work (a profile switch, a merge) moves files, which a change here would make fail: nothing is done, and
    // the switches go back to what the mods are
    bool ModsBusy()
    {
        if (!_busy) return false;
        _dragRows = null;
        SetInfo(ModsInfo, InfoBarSeverity.Informational, T("The launcher is applying changes"), "");
        DispatcherQueue.TryEnqueue(FillMods);
        return true;
    }

    async void MoveMods(List<ModRow> rows, string dir)
    {
        if (ModsBusy()) return;
        var todo = rows.Where(Mine).ToList();
        _dragRows = null;
        // (the moves off the UI thread and inside the busy mark, as SetMods: then the rows on this thread)
        var docs = Docs;
        var done = await ModWork(() =>
        {
            var list = new List<(ModRow Row, string From, ModFile? Moved, Exception? Error)>();
            foreach (var r in todo)
                try { list.Add((r, DirOf(r.File), ModLibrary.Move(r.File, docs, dir), null)); }
                catch (Exception e) { list.Add((r, "", null, e)); }
            return list;
        });
        var back = new List<(ModRow Row, string Dir)>();
        string? error = null;
        foreach (var (r, from, moved, e) in done)
        {
            if (moved is null) { App.Log(e!); error ??= ErrorText(e!); continue; }
            if (!ReferenceEquals(moved, r.File)) { Replace(r, moved); back.Add((r, from)); }
        }
        if (back.Count > 0) App.Event("Mods", $"moved to {Path.Combine("Mods", dir)}:{string.Join(", ", back.Select(b => Path.GetFileName(b.Row.File.Path) + " from " + Path.Combine("Mods", b.Dir)))}");
        var where = Path.GetFileName(dir) is { Length: > 0 } f ? f : "Mods";
        async Task Undo()
        {
            var undone = await ModWork(() =>
            {
                var list = new List<(ModRow Row, ModFile? Moved, Exception? Error)>();
                foreach (var (r, d) in back)
                    try { list.Add((r, ModLibrary.Move(r.File, docs, d), null)); }
                    catch (Exception e) { list.Add((r, null, e)); }
                return list;
            });
            string? failed = null;
            foreach (var (r, moved, e) in undone)
                if (moved is null) { App.Log(e!); failed ??= ErrorText(e!); } else Replace(r, moved);
            if (failed is not null) SetInfo(ModsInfo, InfoBarSeverity.Error, T("Some mods were not moved"), failed);
            await ModsAgain(); // (the list may have been read again since: its rows are new ones)
        }
        // (some moved, some not: the ones that moved can still be undone)
        if (error is not null && back.Count == 0) SetInfo(ModsInfo, InfoBarSeverity.Error, T("Some mods were not moved"), error);
        else if (error is not null) ModsResult(T("Some mods were not moved"), () => Safe(Undo()), error, InfoBarSeverity.Warning);
        else if (back.Count > 0) ModsResult(back.Count == 1 ? T("Mod moved to {0}", where) : T("{0} mods moved to {1}", back.Count, where), () => Safe(Undo()));
        _folderSig = "";
        FillMods();
    }

    // the row and the list keep the mod's new place
    void Replace(ModRow r, ModFile moved)
    {
        var i = _mods.IndexOf(r.File);
        if (i >= 0) _mods[i] = moved;
        if (_modFindings.Remove(r.File.Path, out var f)) _modFindings[moved.Path] = f;
        r.Update(moved);
    }

    // (the row switch moves its file off the UI thread too: a held file or Backups on another drive takes seconds)
    Task ToggleMod(ModRow row, bool on) => SetModsAsync([row], on);

    async void SetMods(List<ModRow> rows, bool on, bool undo = false) => await SetModsAsync(rows, on, undo);
    async Task SetModsAsync(List<ModRow> rows, bool on, bool undo = false)
    {
        if (ModsBusy()) return;
        var todo = rows.Where(r => !r.File.Locked && r.File.Enabled != on).ToList();
        _dragRows = null;
        if (todo.Count == 0) return;
        // (one or many: the moves off the UI thread, which a file held by an antivirus could otherwise freeze for seconds): the moves off the UI thread, then the rows and the list once (a refresh per mod froze it for minutes)
        var docs = Docs;
        var done = await ModWork(() =>
        {
            var list = new List<(ModRow Row, string? Path, Exception? Error)>();
            var loaded = on && !undo ? ModMerge.LoadedPackages(docs) : null; // (never a second copy of a mod the game loads from another folder; an undo puts back what was on together before)
            foreach (var r in todo)
                try { var to = Mods.SetEnabled(r.File, on, docs, loaded); Mods.Said(on ? "on" : "off", docs, r.File.Path, to); list.Add((r, to, null)); } // (logged here: a line per mod is a file write)
                catch (Exception e) { list.Add((r, null, e)); if (e is SetupException { Key: Engine.CloseGameText } or InvalidOperationException and not SetupException) break; } // (game running, dry run: so would every other; another copy on stops only that mod)
            return list;
        });
        if (_modsLoading) _modsAgain = true; // (a reading of the mods under way saw the files where they were)
        var at = _mods.Select((m, i) => (m.Path, i)).ToDictionary(x => x.Path, x => x.i, StringComparer.OrdinalIgnoreCase);
        var changed = new List<ModRow>();
        Exception? error = null;
        foreach (var (r, path, e) in done)
        {
            if (path is null) { App.Log(e!); error ??= e; continue; }
            var moved = r.File with { Path = path, Enabled = on };
            if (at.TryGetValue(r.File.Path, out var i)) _mods[i] = moved;
            if (_modFindings.Remove(r.File.Path, out var f)) _modFindings[moved.Path] = f;
            r.Update(moved);
            changed.Add(r);
        }
        _folderSig = "";
        if (undo) Safe(ModsAgain()); else FillMods(); // (an undo's rows may be old ones: the list may have been read again since)
        // (some moved, some not: the ones that moved can still be undone)
        if (error is not null && changed.Count == 0) SetInfo(ModsInfo, InfoBarSeverity.Error, todo.Count == 1 ? T("The mod was not moved") : T("Some mods were not moved"), ErrorText(error));
        else if (error is not null) ModsResult(on ? T("{0} of {1} mods turned on", changed.Count, todo.Count) : T("{0} of {1} mods turned off", changed.Count, todo.Count), () => SetMods(changed, !on, true), ErrorText(error), InfoBarSeverity.Warning);
        else if (changed.Count > 1) ModsResult(on ? T("{0} mods turned on", changed.Count) : T("{0} mods turned off", changed.Count), () => SetMods(changed, !on, true));
    }

    async void OnModsAdd(object sender, RoutedEventArgs e)
    {
        var picker = new Microsoft.Windows.Storage.Pickers.FileOpenPicker(AppWindow.Id);
        foreach (var x in ModAdd.Extensions.Concat(ModAdd.Packs)) picker.FileTypeFilter.Add(x);
        var files = await picker.PickMultipleFilesAsync();
        if (files is null || files.Count == 0) return;
        await InstallFilesAsync(files.Select(f => f.Path).ToList());
    }

    void OnModFilesOver(object sender, DragEventArgs e)
    {
        if (!e.DataView.Contains(StandardDataFormats.StorageItems)) return;
        e.AcceptedOperation = DataPackageOperation.Copy;
        e.DragUIOverride.Caption = T("Add to {0}", PlaceTitle(IsFolder(_modPlace) ? _modPlace : NewFolderParent()).Title);
    }

    async void OnModFilesDrop(object sender, DragEventArgs e)
    {
        if (!e.DataView.Contains(StandardDataFormats.StorageItems)) return;
        var items = await e.DataView.GetStorageItemsAsync();
        await InstallFilesAsync(items.Select(i => i.Path).Where(p => p is { Length: > 0 }).ToList());
    }

    void OnModSearchFocus(object sender, RoutedEventArgs e)
    {
        foreach (var (box, field) in new[] { (ModSearchBox, ModSearch), (ModSideBox, ModSideSearch) })
            box.BorderBrush = field.FocusState != FocusState.Unfocused ? Res("ApexAccentBrush") : Res("ApexInputBorderBrush");
    }

    // the list follows the search once typing pauses (each keystroke refiltered every mod before)
    Microsoft.UI.Dispatching.DispatcherQueueTimer? _searchTimer;
    void OnModSearch(object sender, TextChangedEventArgs e)
    {
        if (_searchCleared && ModSearch.Text.Length == 0) { _searchCleared = false; return; } // (the place's own fill shows it)
        if (!_modsLoaded || _fillingMods) return;
        if (_searchTimer is null)
        {
            _searchTimer = DispatcherQueue.CreateTimer();
            _searchTimer.Interval = TimeSpan.FromMilliseconds(200);
            _searchTimer.IsRepeating = false;
            _searchTimer.Tick += (_, _) => FillMods();
        }
        _searchTimer.Stop();
        _searchTimer.Start();
    }

    // another place opens unsearched, as a folder does in Explorer (the filters stay: they are chips the player sees)
    bool _searchCleared;
    void ClearModSearch()
    {
        if (ModSearch.Text.Length == 0) return;
        _searchCleared = true;
        ModSearch.Text = "";
    }

    // Backspace in an empty search takes away the last filter chip
    void OnModSearchKey(object sender, KeyRoutedEventArgs e)
    {
        if (e.Key != Windows.System.VirtualKey.Back || ModSearch.Text.Length > 0) return;
        if (_fTags.Count > 0) _fTags.Remove(_fTags.Last());
        else if (_fStates.Count > 0) _fStates.Remove(_fStates.Last());
        else if (_fKinds.Count > 0) _fKinds.Remove(_fKinds.Last());
        else if (_fFiles.Count > 0) _fFiles.Remove(_fFiles.Last());
        else if (_fCreators.Count > 0) _fCreators.Remove(_fCreators.Last());
        else if (_fAddedDays != 0) _fAddedDays = 0;
        else if (_fSizeMb > 0) _fSizeMb = 0;
        else if (_fOnly is not null) _fOnly = null;
        else return;
        e.Handled = true;
        FillMods();
    }

    void OnModsFind(KeyboardAccelerator sender, KeyboardAcceleratorInvokedEventArgs e) { e.Handled = true; ModSearch.Focus(FocusState.Keyboard); }
    void OnModsView(object sender, RoutedEventArgs e) { _modsGrid = sender == ModsViewGallery; SaveViewPrefs(); FillMods(); }
    void OnModPicked(object sender, SelectionChangedEventArgs e)
    {
        foreach (var r in e.AddedItems.OfType<ModRow>()) r.Picked = true;
        foreach (var r in e.RemovedItems.OfType<ModRow>()) r.Picked = false;
        if (_fillingMods || AskPickedElsewhere()) return;
        FillModDetails();
        FillFooter();
    }

    // a row's checkbox: in or out of the selection, the rest stays picked
    void OnModCheck(ModRow r)
    {
        var list = _modsGrid ? (ListViewBase)ModGrid : ModList;
        if (list.SelectedItems.Contains(r)) list.SelectedItems.Remove(r); else list.SelectedItems.Add(r);
        r.Picked = list.SelectedItems.Contains(r);
    }
    void OnModsSelectAll(object sender, RoutedEventArgs e) { if (_modsGrid) ModGrid.SelectAll(); else ModList.SelectAll(); }
    void OnModsPickAll(object sender, RoutedEventArgs e)
    {
        if (_modShown.Count > 0 && Picked().Count < _modShown.Count) ModList.SelectAll(); else CloseModDetails();
        FillFooter();
    }

    // a click on a column's name sorts by it
    void OnModColumn(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: string t } || !int.TryParse(t, out var at) || at == _modSort) return;
        _modSort = at;
        SaveViewPrefs();
        FillMods();
    }

    void OnModsSelectNone(object sender, RoutedEventArgs e) => CloseModDetails();
    void FillFooter()
    {
        var picked = Picked();
        ModsFooter.Text = string.Join(" · ", new[]
        {
            _modShown.Count == 1 ? T("1 shown") : T("{0} shown", _modShown.Count),
            picked.Count == 1 ? T("1 selected") : picked.Count > 0 ? T("{0} selected", picked.Count) : null,
            picked.Count > 0 ? ModRow.SizeText(picked.Sum(r => r.File.Size)) : null,
        }.Where(x => x is not null));
        ModsSelectNone.Visibility = picked.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        ModsSelectAll.Visibility = _modsGrid && picked.Count < _modShown.Count ? Visibility.Visible : Visibility.Collapsed; // (the list has its box over the column)
        // (with all of the place shown and none chosen, the head already says it)
        ModsFoot.Visibility = _modShown.Count > 0 && (_modsGrid || ModSearch.Text.Trim().Length > 0 || FilterCount > 0) ? Visibility.Visible : Visibility.Collapsed;
        ModsPickAll.IsChecked = picked.Count == 0 ? false : picked.Count == _modShown.Count ? true : null;
        FillSelectionBar(picked);
    }

    // ---------- the filters ----------

    // the types the mods here are, the most common first: a click shows only that one, All shows every one again
    readonly List<string> _typesShown = [];
    void FillTypes(List<ModRow> inPlace)
    {
        ModTypes.Children.Clear();
        var all = inPlace.Where(r => r.Kinds.Count > 0).GroupBy(r => r.Kinds[0]).OrderByDescending(x => x.Count()).ThenBy(x => KindLabel(x.Key)).Take(7).ToList();
        ModTypesScroll.Visibility = all.Count > 1 ? Visibility.Visible : Visibility.Collapsed;
        if (!_typesWatched)
        {
            _typesWatched = true;
            ModTypesScroll.ViewChanged += (_, _) => TypesMore();
            ModTypesScroll.SizeChanged += (_, _) => TypesMore();
            ModTypes.SizeChanged += (_, _) => TypesMore();
            Design.Parts.Sideways(ModTypesScroll);
            Design.Parts.Sideways(ModChipsScroll);
            Design.Parts.Sideways(ModSelectionScroll);
            // (an arrow at each end, round as the pills and as high: the one back only once the row has moved)
            var row = (Grid)ModTypesScroll.Parent;
            _typesLess = new Border { Width = 72, Margin = new Thickness(0, 0, 0, 12), HorizontalAlignment = HorizontalAlignment.Left, IsHitTestVisible = false, Visibility = Visibility.Collapsed };
            row.Children.Add(_typesLess);
            _typesBack = TypesArrow("chevron-left", T("Scroll left"), -1);
            _typesOn = TypesArrow("chevron-right", T("Scroll right"), 1);
            (_typesBack.HorizontalAlignment, _typesOn.HorizontalAlignment) = (HorizontalAlignment.Left, HorizontalAlignment.Right);
            row.Children.Add(_typesBack);
            row.Children.Add(_typesOn);
        }
        TypesMore();
        _typesShown.Clear();
        if (all.Count < 2) return;
        _typesShown.AddRange(all.Select(x => x.Key));
        Add(T("All"), inPlace.Count, _fKinds.Count == 0, () => _fKinds.Clear());
        foreach (var k in all) Add(KindLabel(k.Key), inPlace.Count(r => r.Kinds.Contains(k.Key)), _fKinds.Count == 1 && _fKinds.Contains(k.Key), () => { _fKinds.Clear(); _fKinds.Add(k.Key); });

        void Add(string text, int count, bool on, Action pick)
        {
            var words = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
            words.Children.Add(new TextBlock { Text = text, FontSize = 13, Foreground = Res(on ? "ApexInkBrush" : "ApexSoftTextBrush") });
            words.Children.Add(new TextBlock { Text = count.ToString(), FontSize = 12, Opacity = 0.7, VerticalAlignment = VerticalAlignment.Center, Foreground = Res(on ? "ApexInkBrush" : "ApexMutedBrush") });
            var b = new Button { Content = words, Height = 32, Padding = new Thickness(14, 0, 14, 0), CornerRadius = new CornerRadius(16) };
            if (on) b.Style = (Style)Application.Current.Resources["AccentButtonStyle"];
            Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(b, T("{0}, {1}", text, count));
            Microsoft.UI.Xaml.Automation.AutomationProperties.SetItemStatus(b, on ? T("Selected") : "");
            b.Tag = text;
            // (the pills are new ones after it: the keyboard stays on the same)
            b.Click += (_, _) => { pick(); FillMods(); DispatcherQueue.TryEnqueue(() => ModTypes.Children.OfType<Button>().FirstOrDefault(x => Equals(x.Tag, text))?.Focus(FocusState.Programmatic)); };
            ModTypes.Children.Add(b);
        }
    }

    // the pills fade into the page where there are more of them, with an arrow on that side
    bool _typesWatched;
    Border? _typesLess;
    Button? _typesBack, _typesOn;
    Button TypesArrow(string icon, string name, int way)
    {
        var b = Design.Parts.IconBoxed(icon, name, Design.Size.ControlSmall);
        (b.CornerRadius, b.Background, b.VerticalAlignment, b.Visibility) = (new CornerRadius(Design.Size.ControlSmall / 2), Res("ApexCardBrush"), VerticalAlignment.Top, Visibility.Collapsed);
        ToolTipService.SetToolTip(b, name);
        b.Click += (_, _) => ModTypesScroll.ChangeView(Math.Clamp(ModTypesScroll.HorizontalOffset + way * ModTypesScroll.ViewportWidth * 0.7, 0, ModTypesScroll.ScrollableWidth), null, null, false);
        return b;
    }
    void TypesMore()
    {
        var shown = ModTypesScroll.Visibility == Visibility.Visible;
        var less = shown && ModTypesScroll.HorizontalOffset > 1;
        var more = shown && ModTypesScroll.HorizontalOffset < ModTypesScroll.ScrollableWidth - 1;
        // (the theme and the language of now: the arrows are made once)
        foreach (var (arrow, name) in new[] { (_typesBack, T("Scroll left")), (_typesOn, T("Scroll right")) })
            if (arrow is not null)
            {
                (arrow.Background, arrow.BorderBrush) = (Res("ApexCardBrush"), Res("ApexCardBorderBrush"));
                if (arrow.Content is LucideIcon icon) icon.Stroke = Res("ApexSoftTextBrush");
                ToolTipService.SetToolTip(arrow, name);
                Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(arrow, name);
            }
        if (_typesBack is not null) _typesBack.Visibility = less ? Visibility.Visible : Visibility.Collapsed;
        if (_typesOn is not null) _typesOn.Visibility = more ? Visibility.Visible : Visibility.Collapsed;
        if (_typesLess is not null)
        {
            _typesLess.Visibility = less ? Visibility.Visible : Visibility.Collapsed;
            if (less) _typesLess.Background = new LinearGradientBrush { StartPoint = new(0, 0), EndPoint = new(1, 0), GradientStops = { new GradientStop { Color = Tone("Content"), Offset = 0.4 }, new GradientStop { Color = Tone("Content", 0), Offset = 1 } } };
        }
        ModTypesMore.Visibility = more ? Visibility.Visible : Visibility.Collapsed;
        if (!more) return;
        ModTypesMore.Background = new LinearGradientBrush { StartPoint = new(0, 0), EndPoint = new(1, 0), GradientStops = { new GradientStop { Color = Tone("Content", 0), Offset = 0 }, new GradientStop { Color = Tone("Content"), Offset = 0.6 } } };
    }

    // the chips in the search box: every filter in use, each with a button that takes it away
    void FillChips()
    {
        ModChips.Children.Clear();
        void Chip(string text, string? icon, string? color, Action remove)
        {
            var s = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
            if (color is not null) s.Children.Add(new Microsoft.UI.Xaml.Shapes.Ellipse { Width = 6, Height = 6, Fill = TagDot.BrushOf(color), VerticalAlignment = VerticalAlignment.Center });
            else if (icon is not null) s.Children.Add(Lucide.Icon(icon, 12, Res("ApexSoftTextBrush")));
            s.Children.Add(new TextBlock { Text = text, FontSize = 12, VerticalAlignment = VerticalAlignment.Center });
            s.Children.Add(Lucide.Icon("x", 11, Res("ApexMutedBrush")));
            var b = new Button
            {
                Content = s, Height = 24, Padding = new Thickness(8, 0, 6, 0), CornerRadius = new CornerRadius(6), BorderThickness = new Thickness(0),
                Background = color is not null ? TagDot.BrushOf(color, 0x26) : Res("ApexAccentSoftBrush"),
            };
            Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(b, T("Remove filter {0}", text));
            b.Click += (_, _) => { remove(); FillMods(); };
            ModChips.Children.Add(b);
        }
        if (_fOnly is { } only) Chip(only.Count == 1 ? Path.GetFileNameWithoutExtension(only.First()) : T("{0} mods", only.Count), "layers", null, () => _fOnly = null);
        foreach (var f in _fFiles.ToList()) Chip(FileTypeName(f), FileTypeIcon(f), null, () => _fFiles.Remove(f));
        if (_fKinds.Count > 1 || _fKinds.Count == 1 && !_typesShown.Contains(_fKinds.First())) foreach (var k in _fKinds.ToList()) Chip(KindLabel(k), KindIcon(k), null, () => _fKinds.Remove(k));
        foreach (var s in _fStates.ToList()) Chip(StateName(s), StateIcon(s), null, () => _fStates.Remove(s));
        foreach (var t in _fTags.ToList()) Chip(t == "" ? T("Untagged") : t, "tag", t == "" ? null : ModNotes.ColorOf(t), () => _fTags.Remove(t));
        foreach (var c in _fCreators.ToList()) Chip(c == "" ? T("Unknown creator") : c, "users", null, () => _fCreators.Remove(c));
        if (_fAddedDays != 0) Chip(AddedLabel(_fAddedDays), "calendar-clock", null, () => _fAddedDays = 0);
        if (_fSizeMb > 0) Chip(T("Over {0} MB", _fSizeMb), "hard-drive", null, () => _fSizeMb = 0);
        ModChipsScroll.Visibility = ModChips.Children.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
        var n = FilterCount;
        ModFilterCount.Visibility = n > 0 ? Visibility.Visible : Visibility.Collapsed;
        ModFilterCountText.Text = n.ToString();
        ModSearch.PlaceholderText = n > 0 ? T("Search") : T("Search mods");
    }

    // added within d days (d > 0), or more than -d days ago (d < 0)
    static bool AddedWithin(ModFile m, int d) => d > 0 ? Added(m) >= DateTime.Now.AddDays(-d) : Added(m) < DateTime.Now.AddDays(d);
    static string AddedOption(int d) => d switch
    {
        1 => T("Today"), 7 => T("In the last 7 days"), 30 => T("In the last 30 days"), 90 => T("In the last 3 months"),
        182 => T("In the last 6 months"), 365 => T("In the last year"), _ => T("Over a year ago"),
    };
    static string AddedLabel(int d) => d switch
    {
        1 => T("Added today"), 7 => T("Added this week"), 30 => T("Added this month"), 90 => T("Added in the last 3 months"),
        182 => T("Added in the last 6 months"), 365 => T("Added this year"), _ => T("Added over a year ago"),
    };

    int FilterCount => (_fOnly is null ? 0 : 1) + _fFiles.Count + _fKinds.Count + _fStates.Count + _fTags.Count + _fCreators.Count + (_fAddedDays != 0 ? 1 : 0) + (_fSizeMb > 0 ? 1 : 0);

    static string FileTypeName(string f) => f == "asi" ? T("ASI plugin") : T("Package");
    static string FileTypeIcon(string f) => f == "asi" ? "plug" : "package";
    static string StateName(string s) => s switch { "on" => T("On"), "off" => T("Off"), "look" => T("Needs a look"), "new" => T("New"), "default" => T("Default replacement"), _ => T("Duplicate") };
    static string StateIcon(string s) => s switch { "on" => "power", "off" => "power-off", "look" => "triangle-alert", "new" => "sparkles", "default" => "replace", _ => "copy" };

    void OnModFiltersOpening(object sender, object e) => FillFilterPanel();

    // two columns: the groups (with how many choices each has in use), then the chosen group's choices with their counts
    void ClearFilters()
    {
        _fOnly = null;
        _fFiles.Clear();
        _fKinds.Clear();
        _fStates.Clear();
        _fTags.Clear();
        _fCreators.Clear();
        _fAddedDays = _fSizeMb = 0;
    }

    void FillFilterPanel()
    {
        var panel = ModFilterPanel;
        panel.Children.Clear();
        panel.RowDefinitions.Clear();
        panel.ColumnDefinitions.Clear();
        panel.RowDefinitions.Add(new RowDefinition());
        panel.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        panel.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(176) });
        panel.ColumnDefinitions.Add(new ColumnDefinition());
        var inPlace = _modRows.Where(r => _fOnly?.Contains(r.File.Rel) ?? InPlace(r, _modPlace)).ToList();

        var groups = new (string Label, string Icon, int InUse)[]
        {
            (T("File type"), "package", _fFiles.Count), (T("What it is"), "blocks", _fKinds.Count), (T("State"), "power", _fStates.Count),
            (T("Tags"), "tag", _fTags.Count), (T("Creator"), "users", _fCreators.Count), (T("Added"), "calendar-clock", _fAddedDays != 0 ? 1 : 0), (T("Size"), "hard-drive", _fSizeMb > 0 ? 1 : 0),
        };
        var nav = new StackPanel { Spacing = 2, Padding = new Thickness(8, 8, 8, 8), BorderBrush = Res("ApexCardBorderBrush"), BorderThickness = new Thickness(0, 0, 1, 0) };
        for (int i = 0; i < groups.Length; i++)
        {
            var (label, icon, used) = groups[i];
            var at = i;
            var g = new Grid { ColumnSpacing = 12 };
            g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            g.ColumnDefinitions.Add(new ColumnDefinition());
            g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            var mark = Lucide.Icon(icon, 16, Res(i == _filterGroup ? "ApexAccentBrush" : "ApexMutedBrush"));
            mark.VerticalAlignment = VerticalAlignment.Center;
            g.Children.Add(mark);
            var t = new TextBlock { Text = label, FontSize = 13, VerticalAlignment = VerticalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis };
            Grid.SetColumn(t, 1);
            g.Children.Add(t);
            if (used > 0)
            {
                var badge = new Border { MinWidth = 16, Height = 16, CornerRadius = new CornerRadius(8), Background = Res("ApexAccentBrush"),
                    Child = new TextBlock { Text = used.ToString(), FontSize = 11, FontWeight = FontWeights.Bold, Foreground = Res("ApexOnAccentBrush"), HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center } };
                Grid.SetColumn(badge, 2);
                g.Children.Add(badge);
            }
            var b = new Button { Content = g, HorizontalAlignment = HorizontalAlignment.Stretch, HorizontalContentAlignment = HorizontalAlignment.Stretch, Height = 34, Padding = new Thickness(10, 0, 10, 0),
                BorderThickness = new Thickness(0), Background = i == _filterGroup ? new SolidColorBrush(Pick(0x14FFFFFF, 0x0F000000)) : Res("ApexClearBrush") };
            Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(b, label);
            b.Click += (_, _) => { _filterGroup = at; FillFilterPanel(); };
            nav.Children.Add(b);
        }
        panel.Children.Add(nav);

        var list = new StackPanel { Padding = new Thickness(16, 10, 16, 10) };
        void Head(string text) => list.Children.Add(new TextBlock { Text = text, FontSize = 12, FontWeight = FontWeights.SemiBold, Foreground = Res("ApexMutedBrush"), Margin = new Thickness(0, list.Children.Count == 0 ? 4 : 14, 0, 4) });
        void Opt(string label, string? icon, string? color, int count, bool on, Action<bool> set)
        {
            var g = new Grid { ColumnSpacing = 10 };
            g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            g.ColumnDefinitions.Add(new ColumnDefinition());
            g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
            g.Children.Add(color is not null ? new Microsoft.UI.Xaml.Shapes.Ellipse { Width = 9, Height = 9, Fill = TagDot.BrushOf(color), Margin = new Thickness(3, 0, 3, 0), VerticalAlignment = VerticalAlignment.Center }
                : icon is not null ? Glyph(icon) : new Border { Width = _filterGroup >= 4 ? 0 : 15 }); // (creators, dates, sizes: no icon column at all)
            FrameworkElement Glyph(string name) { var i = Lucide.Icon(name, 16, Res(on ? "ApexAccentBrush" : "ApexMutedBrush")); i.VerticalAlignment = VerticalAlignment.Center; return i; }
            var t = new TextBlock { Text = label, FontSize = 13, VerticalAlignment = VerticalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis };
            Grid.SetColumn(t, 1);
            g.Children.Add(t);
            var n = new TextBlock { Text = count.ToString(), FontSize = 12, Foreground = Res("ApexMutedBrush"), VerticalAlignment = VerticalAlignment.Center };
            Grid.SetColumn(n, 2);
            g.Children.Add(n);
            g.VerticalAlignment = VerticalAlignment.Center;
            var box = new CheckBox { Content = g, IsChecked = on, MinWidth = 0, MinHeight = 36, HorizontalAlignment = HorizontalAlignment.Stretch, HorizontalContentAlignment = HorizontalAlignment.Stretch,
                VerticalContentAlignment = VerticalAlignment.Center, Padding = new Thickness(12, 0, 0, 0) };
            box.Resources["CheckBoxCheckBackgroundStrokeUnchecked"] = QuietBox;
            Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(box, label);
            box.Click += (_, _) => { set(box.IsChecked == true); FillMods(); FillFilterPanel(); };
            list.Children.Add(box);
        }
        static void Flip(HashSet<string> set, string v, bool on) { if (on) set.Add(v); else set.Remove(v); }
        switch (_filterGroup)
        {
            case 0:
                foreach (var f in new[] { "package", "asi" })
                    if (inPlace.Count(r => r.File.FileType == f) is var n && (n > 0 || _fFiles.Contains(f))) Opt(FileTypeName(f), FileTypeIcon(f), null, n, _fFiles.Contains(f), on => Flip(_fFiles, f, on));
                break;
            case 1:
                var kinds = inPlace.SelectMany(r => r.Kinds).Concat(_fKinds).Distinct().ToList();
                foreach (var grp in kinds.GroupBy(KindGroup).OrderBy(x => KindGroupOrder(x.Key)))
                {
                    Head(KindGroupName(grp.Key));
                    foreach (var k in grp.Distinct().OrderBy(KindLabel))
                        Opt(KindLabel(k), KindIcon(k), null, inPlace.Count(r => r.Kinds.Contains(k)), _fKinds.Contains(k), on => Flip(_fKinds, k, on));
                }
                break;
            case 2:
                foreach (var s in new[] { "on", "off", "look", "new", "dup", "default" })
                {
                    var n = inPlace.Count(r => s switch { "on" => r.File.Enabled, "off" => !r.File.Enabled, "look" => NeedsLook(r), "new" => r.IsNew, "default" => r.Defaults.IsDefault, _ => r.DuplicateOf is not null });
                    if (n > 0 || _fStates.Contains(s)) Opt(StateName(s), StateIcon(s), null, n, _fStates.Contains(s), on => Flip(_fStates, s, on));
                }
                break;
            case 3:
                foreach (var t in ModNotes.Tags) Opt(t.Name, null, t.Color, inPlace.Count(r => ModNotes.TagsOf(r.File.Rel).Contains(t.Name, StringComparer.OrdinalIgnoreCase)), _fTags.Contains(t.Name), on => Flip(_fTags, t.Name, on));
                Opt(T("Untagged"), "tag", null, inPlace.Count(r => ModNotes.TagsOf(r.File.Rel).Count == 0), _fTags.Contains(""), on => Flip(_fTags, "", on));
                if (ModNotes.Tags.Count == 0) list.Children.Add(new TextBlock { Text = T("No tags yet. Create one in a mod's details or the side pane."), FontSize = 12, Foreground = Res("ApexMutedBrush"), TextWrapping = TextWrapping.Wrap, Margin = new Thickness(8) });
                break;
            case 4:
                foreach (var c in inPlace.GroupBy(r => CreatorOf(r.File) ?? "").OrderBy(g => g.Key == "" ? 1 : 0).ThenByDescending(g => g.Count()).ThenBy(g => g.Key, StringComparer.OrdinalIgnoreCase))
                    Opt(c.Key == "" ? T("Unknown creator") : c.Key, null, null, c.Count(), _fCreators.Contains(c.Key), on => Flip(_fCreators, c.Key, on));
                break;
            case 5:
                foreach (var d in new[] { 0, 1, 7, 30, 90, 182, 365, -365 })
                    Opt(d == 0 ? T("Any time") : AddedOption(d), null, null, d == 0 ? inPlace.Count : inPlace.Count(r => AddedWithin(r.File, d)), _fAddedDays == d, on => _fAddedDays = on ? d : 0);
                break;
            default:
                foreach (var mb in new[] { 0, 10, 50, 200 })
                    Opt(mb == 0 ? T("Any size") : T("Over {0} MB", mb), null, null, mb == 0 ? inPlace.Count : inPlace.Count(r => r.File.Size >= (long)mb << 20), _fSizeMb == mb, on => _fSizeMb = on ? mb : 0);
                break;
        }
        var scroll = new ScrollViewer { Content = list, MaxHeight = 400 };
        Grid.SetColumn(scroll, 1);
        panel.Children.Add(scroll);

        var foot = new Grid { Padding = new Thickness(18, 10, 12, 10), ColumnSpacing = 16, BorderBrush = Res("ApexCardBorderBrush"), BorderThickness = new Thickness(0, 1, 0, 0) };
        foot.ColumnDefinitions.Add(new ColumnDefinition());
        foot.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        foot.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        foot.Children.Add(new TextBlock { Text = _modShown.Count == 1 ? T("1 mod matches") : T("{0} mods match", _modShown.Count), FontSize = 12, Foreground = Res("ApexMutedBrush"), VerticalAlignment = VerticalAlignment.Center });
        var clear = new HyperlinkButton { Content = T("Clear all"), FontSize = 12, Padding = new Thickness(0), IsEnabled = FilterCount > 0 };
        clear.Click += (_, _) => { ClearFilters(); FillMods(); FillFilterPanel(); };
        Grid.SetColumn(clear, 1);
        foot.Children.Add(clear);
        var ok = new Button { Content = T("Done"), MinHeight = 36, MinWidth = 88, Style = (Style)Application.Current.Resources["AccentButtonStyle"] };
        ok.Click += (_, _) => ModFilterFlyout.Hide();
        Grid.SetColumn(ok, 2);
        foot.Children.Add(ok);
        Grid.SetRow(foot, 1);
        Grid.SetColumnSpan(foot, 2);
        panel.Children.Add(foot);
    }

    // a kind's name, icon and group: ModKinds.Kind names, and the older ModKind names for files ModKinds does not read
    // the package reader names build surfaces "BuildWall", "BuildFence"...: read as "Wall", "Fence" here (without this
    // every one of them fell to "Other")
    static readonly HashSet<string> Surfaces = ["Wall", "WallPattern", "FloorPattern", "Fence", "Railing", "Stairs", "RoofStyle", "RoofPattern", "Foundation", "Pool", "TerrainPaint", "TerrainTool", "Water"];
    static string Bare(string k) => k.StartsWith("Build") && Surfaces.Contains(k[5..]) ? k[5..] : k;

    static string KindLabel(string k) => Bare(k) switch
    {
        "Script" => T("Script mod"), "CoreMod" => T("Core mod"), "Tuning" => T("Tuning"), "Skill" => T("Skills"), "Buff" => T("Moodlets"),
        "Hair" => T("Hair"), "Clothing" => T("Clothing"), "Accessories" => T("Accessories"), "Makeup" => T("Makeup"), "FacialHair" => T("Facial hair"),
        "Eyebrows" => T("Eyebrows"), "Eyes" => T("Eyes"), "SkinDetails" => T("Skin details"), "Tattoos" => T("Tattoos"), "SkinTones" => T("Skin tones"),
        "Sliders" => T("Sliders"), "Pets" => T("Pets"), "CasOther" or "Cas" => T("Create a Sim"),
        "BuyAppliances" => T("Appliances"), "BuyElectronics" => T("Electronics"), "BuyEntertainment" => T("Entertainment"), "BuyLighting" => T("Lights"),
        "BuyPlumbing" => T("Plumbing"), "BuyDecor" => T("Decor"), "BuyKids" => T("Kids"), "BuyStorage" => T("Storage"), "BuyComfort" => T("Comfort"),
        "BuySurfaces" => T("Surfaces"), "BuyVehicles" => T("Vehicles"), "BuyPets" => T("Pet objects"), "BuyShowStage" => T("Show stage"), "BuyResort" => T("Resort"),
        "BuyDebug" => T("Debug objects"), "BuyMisc" or "Objects" => T("Objects"), "BuyModular" => T("Modular objects"),
        "BuildDoor" => T("Doors"), "BuildWindow" => T("Windows"), "BuildGate" => T("Gates"), "BuildColumn" => T("Columns"), "BuildRabbitHole" => T("Rabbit holes"),
        "BuildFireplace" => T("Fireplaces"), "BuildChimney" => T("Chimneys"), "BuildArch" => T("Arches"), "BuildFlower" => T("Flowers"), "BuildShrub" => T("Shrubs"),
        "BuildTree" => T("Trees"), "BuildRug" => T("Rugs"), "BuildRock" => T("Rocks"), "BuildShell" => T("Shells"), "BuildLandmark" => T("Landmarks"),
        "BuildElevator" => T("Elevators"), "BuildSpiralStaircase" => T("Spiral stairs"), "BuildBlueprint" => T("Blueprints"), "BuildResortObjects" => T("Resort build"),
        "BuildModularArch" => T("Modular arches"), "Wall" => T("Walls"), "WallPattern" => T("Wall patterns"), "FloorPattern" => T("Floors"), "Fence" => T("Fences"),
        "Railing" => T("Railings"), "Stairs" => T("Stairs"), "RoofStyle" => T("Roofs"), "RoofPattern" => T("Roof patterns"), "Foundation" => T("Foundations"),
        "Pool" => T("Pools and fountains"), "TerrainPaint" => T("Terrain paints"), "TerrainTool" => T("Terrain tools"), "Water" => T("Water"),
        "Lighting" => T("Lighting"), "Effects" => T("Effects"), "Patterns" => T("Patterns"), "Animations" => T("Animations and poses"), "Sound" => T("Music and sound"),
        "Interface" => T("Interface"), "Textures" => T("Textures"), "Translations" => T("Translations"),
        "Asi" => T("ASI plugin"),
        _ => T("Other"),
    };

    static string KindIcon(string k) => Bare(k) switch
    {
        "Script" => "code-xml", "CoreMod" => "cpu", "Tuning" => "sliders-vertical", "Skill" => "graduation-cap", "Buff" => "heart-pulse",
        "Hair" => "scissors", "Clothing" => "shirt", "Accessories" => "gem", "Makeup" => "brush", "FacialHair" or "Eyebrows" => "scan-face", "Eyes" => "eye",
        "SkinDetails" or "SkinTones" => "droplet", "Sliders" => "person-standing", "Tattoos" => "heart-pulse", "Pets" or "BuyPets" => "paw-print", "CasOther" or "Cas" => "shirt",
        "BuyLighting" => "lightbulb", "BuyModular" => "blocks", "BuyElectronics" => "cpu", "BuyKids" => "puzzle", "BuyPlumbing" => "waves", "BuyDecor" => "palette",
        "BuildDoor" or "BuildWindow" or "BuildGate" or "BuildColumn" or "BuildArch" or "BuildModularArch" => "hammer", "BuildFireplace" or "BuildChimney" => "flame",
        "BuildFlower" or "BuildShrub" or "BuildTree" => "mountain", "Wall" or "WallPattern" => "brick-wall", "FloorPattern" => "layout-grid", "Fence" or "Railing" => "fence",
        "Stairs" or "BuildSpiralStaircase" or "BuildElevator" => "layers", "RoofStyle" or "RoofPattern" or "Foundation" => "house", "Pool" or "Water" => "waves",
        "TerrainPaint" or "TerrainTool" => "mountain", "Lighting" => "lamp", "Effects" => "wand-sparkles", "Patterns" => "palette", "Animations" => "person-standing",
        "Sound" => "music", "Interface" => "app-window", "Textures" => "image", "Translations" => "languages", "Asi" => "plug",
        _ when k.StartsWith("Buy") || k == "Objects" => "sofa", _ when k.StartsWith("Build") => "hammer",
        _ => "puzzle",
    };

    static int KindGroup(string k) => k switch
    {
        "Script" or "CoreMod" or "Tuning" or "Skill" or "Buff" => 0,
        "Hair" or "Clothing" or "Accessories" or "Makeup" or "FacialHair" or "Eyebrows" or "Eyes" or "SkinDetails" or "Tattoos" or "SkinTones" or "Sliders" or "Pets" or "CasOther" or "Cas" => 1,
        _ when k.StartsWith("Buy") || k == "Objects" => 2,
        _ when k.StartsWith("Build") || k is "Wall" or "WallPattern" or "FloorPattern" or "Fence" or "Railing" or "Stairs" or "RoofStyle" or "RoofPattern" or "Foundation" or "Pool" or "TerrainPaint" or "TerrainTool" or "Water" => 3,
        "Lighting" or "Effects" or "Patterns" or "Animations" or "Sound" or "Interface" or "Textures" or "Translations" => 4,
        _ => 6,
    };
    static int KindGroupOrder(int g) => g;
    static string KindGroupName(int g) => g switch
    {
        0 => T("Gameplay"), 1 => T("Create a Sim"), 2 => T("Buy mode"), 3 => T("Build mode"), 4 => T("Look and sound"), 5 => T("Places and people"), _ => T("Other"),
    };

    void FillSortText()
    {
        ModSortText.Text = SortNames()[Math.Clamp(_modSort, 0, 5)];
        foreach (var (head, text, mark, at) in new[] { (ModHeadName, ModHeadNameText, ModHeadNameMark, 0), (ModHeadKindButton, ModHeadKindText, ModHeadKindMark, 2), (ModHeadSizeButton, ModHeadSizeText, ModHeadSizeMark, 1) })
        {
            var on = _modSort == at;
            text.Foreground = Res(on ? "TextFillColorPrimaryBrush" : "ApexMutedBrush");
            text.FontWeight = on ? FontWeights.SemiBold : FontWeights.Normal;
            Microsoft.UI.Xaml.Automation.AutomationProperties.SetItemStatus(head, on ? T("Selected") : "");
            mark.Stroke = Res("TextFillColorPrimaryBrush");
            mark.Visibility = on ? Visibility.Visible : Visibility.Collapsed;
        }
    }
    static string[] SortNames() => [T("Name"), T("Size"), T("Type"), T("Folder"), T("Newest"), T("Needs a look first")];

    void OnModSortClick(object sender, RoutedEventArgs e)
    {
        var menu = new MenuFlyout();
        var names = SortNames();
        for (int i = 0; i < names.Length; i++)
        {
            var at = i;
            var item = new RadioMenuFlyoutItem { Text = names[i], IsChecked = i == _modSort, GroupName = "sort" };
            item.Click += (_, _) => { _modSort = at; SaveViewPrefs(); FillMods(); };
            menu.Items.Add(item);
        }
        menu.ShowAt(ModSortButton);
    }

    // ---------- the selection bar, the row menu and keys ----------

    // while the details float over the list (a medium window), the bar slides into the free part on their left and fits
    // its width there; it slides back when they close
    void PlaceSelectionBar()
    {
        if (ModSelectionBar.Parent is not FrameworkElement list) return;
        var over = _modsNarrow && ModDetailsPane.Visibility == Visibility.Visible ? ModDetailsPane.Width : 0;
        ModSelectionBar.MaxWidth = over > 0 ? Math.Max(160, list.ActualWidth - over - 24) : double.PositiveInfinity;
        ModSelectionBar.Translation = new System.Numerics.Vector3((float)(-over / 2), 0, 24);
        // (a message stands over the bar, in the same free part)
        if (ModsInfo.Parent == ModSelectionBar.Parent)
        {
            (ModsInfo.HorizontalAlignment, ModsInfo.MaxWidth) = (HorizontalAlignment.Center, over > 0 ? Math.Max(320, list.ActualWidth - over - 24) : 720);
            ModsInfo.MinWidth = Math.Min(360, ModsInfo.MaxWidth);
            ModsInfo.Margin = new Thickness(12, 0, 12, ModSelectionBar.Visibility == Visibility.Visible ? 76 : 16);
            ModsInfo.Translation = new System.Numerics.Vector3((float)(-over / 2), 0, 32);
        }
        // (what the bar's actions have: the list without its sides, the bar's own margins and its padding)
        var room = list.ActualWidth - over - 56 - 24 - 12;
        if (Math.Abs(room - _barRoom) < 1) return;
        _barRoom = room;
        if (ModSelectionBar.Visibility == Visibility.Visible) FillSelectionBar(Picked());
    }
    void OnModListSized(object sender, SizeChangedEventArgs e) => PlaceSelectionBar();
    double _barRoom;

    void FillSelectionBar(List<ModRow> picked)
    {
        var mine = picked.Where(Mine).ToList();
        ModSelectionBar.Visibility = picked.Count > 1 ? Visibility.Visible : Visibility.Collapsed;
        PlaceSelectionBar();
        if (picked.Count < 2) return;
        // (with its words where they fit in this language; else the icons alone, the words in their tips; else the number alone too)
        foreach (var (words, number) in new[] { (true, false), (false, false), (false, true) })
        {
            SelectionActions(picked, mine, words, number);
            ModSelectionActions.Measure(new Windows.Foundation.Size(double.PositiveInfinity, double.PositiveInfinity));
            if (_barRoom <= 0 || ModSelectionActions.DesiredSize.Width <= _barRoom) break;
        }
    }

    void SelectionActions(List<ModRow> picked, List<ModRow> mine, bool words, bool number)
    {
        var a = ModSelectionActions;
        a.Children.Clear();
        Button Act(string icon, string tip, Action? run, bool enabled = true, string? brush = null, string? label = null)
        {
            var mark = Lucide.Icon(icon, 16, brush is null ? null : Res(brush));
            mark.VerticalAlignment = VerticalAlignment.Center;
            var b = Dims(new Button { Content = mark, MinWidth = 36, Height = 36, Padding = new Thickness(0), IsEnabled = enabled, BorderThickness = new Thickness(0), Background = Res("ApexClearBrush") });
            if (label is not null && words)
            {
                var s = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
                s.Children.Add(mark);
                s.Children.Add(new TextBlock { Text = label, FontSize = 13, VerticalAlignment = VerticalAlignment.Center });
                (b.Content, b.Padding) = (s, new Thickness(10, 0, 12, 0));
            }
            ToolTipService.SetToolTip(b, tip);
            Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(b, tip);
            if (run is not null) b.Click += (_, _) => run();
            a.Children.Add(b);
            return b;
        }
        void Line() => a.Children.Add(new Border { Width = 1, Height = 20, Background = Res("ApexInputBorderBrush"), Margin = new Thickness(4, 0, 4, 0), VerticalAlignment = VerticalAlignment.Center });
        Act("x", T("Clear the selection"), CloseModDetails);
        var count = new TextBlock { VerticalAlignment = VerticalAlignment.Center, FontSize = 13, Margin = new Thickness(2, 0, 8, 0) };
        count.Inlines.Add(new Microsoft.UI.Xaml.Documents.Run { Text = number ? picked.Count.ToString() : T("{0} selected", picked.Count), FontWeight = FontWeights.SemiBold });
        if (words) count.Inlines.Add(new Microsoft.UI.Xaml.Documents.Run { Text = " · " + ModRow.SizeText(picked.Sum(r => r.File.Size)), Foreground = Res("ApexMutedBrush") });
        a.Children.Add(count);
        Line();
        var allOn = mine.Count > 0 && mine.All(r => r.File.Enabled);
        var turn = allOn ? T("Turn off") : T("Turn on");
        Act(allOn ? "power-off" : "power", turn, () => SetMods(mine, !allOn), mine.Count > 0, label: turn);
        var mv = Act("folder-input", T("Move to…"), null, mine.Count > 0, label: T("Move to…"));
        mv.Click += (_, _) => MoveMenu(mine).ShowAt(mv);
        var tg = Act("tag", T("Tag"), null, mine.Count > 0, label: T("Tag"));
        tg.Click += (_, _) => TagMenu(mine).ShowAt(tg);
        Act("merge", T("Merge into one package…"), () => Safe(MergeAsync(mine, null, null)), mine.Count > 1, label: T("Merge"));
        Line();
        Act("trash-2", T("Move to the Recycle Bin"), () => RemoveMods(mine), mine.Count > 0, "ApexErrorBrush");
    }

    void OnModRightTapped(object sender, RightTappedRoutedEventArgs e)
    {
        if ((e.OriginalSource as FrameworkElement)?.DataContext is not ModRow row) return;
        var view = (ListViewBase)sender;
        if (!view.SelectedItems.Contains(row)) { view.SelectedItems.Clear(); view.SelectedItems.Add(row); }
        var picked = Picked();
        var mine = picked.Where(Mine).ToList();
        var menu = new MenuFlyout();
        if (mine.Count > 0)
        {
            var on = mine.All(r => r.File.Enabled);
            menu.Items.Add(MenuItem(on ? T("Turn off") : T("Turn on"), () => SetMods(mine, !on), on ? "power-off" : "power", Windows.System.VirtualKey.Space));
        }
        if (picked.Count == 1 && mine.Count == 1) menu.Items.Add(MenuItem(T("Rename"), () => Safe(RenameModAsync(mine[0])), "pencil", Windows.System.VirtualKey.F2));
        if (mine.Count > 0)
        {
            var move = new MenuFlyoutSubItem { Text = T("Move to…"), Icon = MenuIcon("folder-input") };
            foreach (var i in MoveMenu(mine).Items.ToList()) move.Items.Add(i);
            menu.Items.Add(move);
            var tag = new MenuFlyoutSubItem { Text = T("Tag"), Icon = MenuIcon("tag") };
            foreach (var i in TagMenu(mine).Items.ToList()) tag.Items.Add(i);
            menu.Items.Add(tag);
        }
        if (mine.Count > 1) menu.Items.Add(MenuItem(T("Merge into one package…"), () => Safe(MergeAsync(mine, null, null)), "merge"));
        if (picked.Count == 1 && ModMerge.IsMerged(picked[0].File)) menu.Items.Add(MenuItem(T("Split into mods"), () => Safe(SplitAsync(picked[0])), "scissors"));
        if (picked.Count == 1) menu.Items.Add(MenuItem(T("Show in Explorer"), () => ShowFile(picked[0].File.Path), "folder-search"));
        if (picked.Count == 1 && CanOpenInS3pe(picked[0])) menu.Items.Add(MenuItem(T("Open in s3pe"), () => Safe(OpenInS3peAsync(picked[0])), "package"));
        menu.Items.Add(MenuItem(picked.Count == 1 ? T("Copy name") : T("Copy names"), () => CopyText(string.Join(Environment.NewLine, picked.Select(r => r.File.Name))), "copy"));
        if (mine.Count > 0)
        {
            menu.Items.Add(new MenuFlyoutSeparator());
            menu.Items.Add(MenuItem(T("Move to the Recycle Bin"), () => RemoveMods(mine), "trash-2", Windows.System.VirtualKey.Delete, danger: true));
        }
        menu.ShowAt(view, e.GetPosition(view));
        e.Handled = true;
    }

    static void CopyText(string text)
    {
        var p = new DataPackage();
        p.SetText(text);
        Clipboard.SetContent(p);
    }

    void OnModListKey(object sender, KeyRoutedEventArgs e)
    {
        var picked = Picked();
        if (picked.Count == 0) return;
        var mine = picked.Where(Mine).ToList();
        switch (e.Key)
        {
            case Windows.System.VirtualKey.Space when mine.Count > 0: SetMods(mine, !mine.All(r => r.File.Enabled)); break;
            case Windows.System.VirtualKey.F2 when mine.Count == 1 && picked.Count == 1: Safe(RenameModAsync(mine[0])); break;
            case Windows.System.VirtualKey.Delete when mine.Count > 0: RemoveMods(mine); break;
            case Windows.System.VirtualKey.Escape: CloseModDetails(); break;
            default: return;
        }
        e.Handled = true;
    }

    MenuFlyout MoveMenu(List<ModRow> rows)
    {
        var menu = new MenuFlyout();
        menu.Items.Add(MenuItem("Mods", () => MoveMods(rows, ""), "folder"));
        foreach (var d in _modDirs)
            menu.Items.Add(MenuItem(new string(' ', 4 * d.Count(c => c == Path.DirectorySeparatorChar)) + Path.GetFileName(d), () => MoveMods(rows, d), "folder"));
        menu.Items.Add(new MenuFlyoutSeparator());
        menu.Items.Add(MenuItem(T("New folder…"), () => Safe(MoveToNewFolderAsync(rows)), "folder-plus"));
        return menu;
    }

    async Task MoveToNewFolderAsync(List<ModRow> rows)
    {
        if (await AskName(T("New folder"), T("New folder"), T("Create")) is not { } name) return;
        try { var dir = ModLibrary.CreateFolder(Docs, NewFolderParent(), name); _modDirs.Add(dir); MoveMods(rows, dir); }
        catch (Exception e) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Error, T("Nothing was changed"), ErrorText(e)); }
    }

    // ---------- the details pane ----------

    // wide: side pane, list and details side by side; medium: the details slide over the list while mods are chosen;
    // narrow: the side pane becomes a menu and the list drops its type and size columns
    bool _modsNarrow, _modsCompact;
    void OnModsSized(object sender, SizeChangedEventArgs e)
    {
        var w = e.NewSize.Width;
        var narrow = w < 1100;
        var compact = w < 780;
        DispatcherQueue.TryEnqueue(PlaceSelectionBar);
        ModsToolsText.Visibility = compact ? Visibility.Collapsed : Visibility.Visible; // (the title keeps its line: the button goes to its icon first)
        if (narrow == _modsNarrow && compact == _modsCompact && e.PreviousSize.Width > 0) return;
        _modsNarrow = narrow;
        _modsCompact = compact;
        ModColFolders.Width = new GridLength(compact ? 0 : narrow ? 220 : 248);
        ModSide.Visibility = compact ? Visibility.Collapsed : Visibility.Visible;
        ModsPlaces.Visibility = compact ? Visibility.Visible : Visibility.Collapsed;
        Grid.SetColumn(ModDetailsPane, narrow ? 1 : 2);
        ModDetailsPane.Shadow = narrow ? new ThemeShadow() : null;
        ModDetailsPane.Translation = new System.Numerics.Vector3(0, 0, narrow ? 32 : 0);
        // (the type and size columns go on a small window; the type stays as the row's icon)
        ModRow.KindColumn = new GridLength(compact ? 0 : 132);
        ModRow.SizeColumn = new GridLength(compact ? 0 : 80);
        ModHeadKind.Width = ModRow.KindColumn;
        ModHeadSize.Width = ModRow.SizeColumn;
        ModHeadKindButton.Visibility = ModHeadSizeButton.Visibility = compact ? Visibility.Collapsed : Visibility.Visible;
        if (_modsLoaded)
        {
            // (the rows are made again so their columns take the new widths)
            _fillingMods = true;
            var (keep, picked) = (_modShown.ToList(), Picked());
            _modShown.Reset(keep);
            var list = _modsGrid ? (ListViewBase)ModGrid : ModList;
            foreach (var r in picked) list.SelectedItems.Add(r);
            _fillingMods = false;
            FillFooter();
        }
        FillModDetails();
    }

    // the tiles fill the row: as many columns of at least 168 px as fit, sharing the width, the picture square
    void OnModGridSized(object sender, SizeChangedEventArgs e) => FitModGrid();
    void FitModGrid()
    {
        if (ModGrid.ItemsPanelRoot is not ItemsWrapGrid panel) return;
        var width = ModGrid.ActualWidth - ModGrid.Padding.Left - ModGrid.Padding.Right - 2;
        if (width <= 0) return;
        var cell = Math.Floor(width / Math.Max(1, (int)(width / 168)));
        panel.ItemWidth = cell;
        panel.ItemHeight = cell + 52;
    }

    void CloseModDetails()
    {
        if (AskLeaveMerge(CloseModDetails)) return;
        ModList.SelectedItems.Clear();
        ModGrid.SelectedItems.Clear();
        FillModDetails();
        FillFooter();
    }

    // the player's choice of type, else the package's own
    static void ApplyKinds(ModRow r)
    {
        var manual = ModNotes.Get(r.File.Rel)?.Kinds;
        r.Kinds = manual is { Count: > 0 } ? manual : r.DetectedKinds;
        // (a merge holds mods of many types: its row says what it is)
        r.KindOverride = manual is { Count: > 0 } ? KindLabel(manual[0]) : r.Inside > 0 ? T("Merged") : null;
        r.KindIconOverride = manual is { Count: > 0 } ? KindIcon(manual[0]) : r.Inside > 0 ? "merge" : null;
    }

    // every type, by group, ticked as the mod is now; Done saves it, Back to detected forgets the choice
    // (inside: a mod inside a merge, whose choice is kept with the merge)
    void PickKinds(ModRow r, FrameworkElement anchor, Action<List<string>?>? inside = null)
    {
        var picked = r.Kinds.ToHashSet();
        var list = new StackPanel { Spacing = 2 };
        foreach (var group in Enum.GetNames<Kind>().Where(k => k != nameof(Kind.Other)).Concat(["Asi"])
                     .GroupBy(KindGroup).OrderBy(g => KindGroupOrder(g.Key)))
        {
            list.Children.Add(new TextBlock { Text = KindGroupName(group.Key), FontSize = 12, FontWeight = FontWeights.SemiBold, Foreground = Res("ApexMutedBrush"), Margin = new Thickness(4, list.Children.Count == 0 ? 0 : 12, 0, 4) });
            foreach (var k in group.OrderBy(KindLabel, StringComparer.CurrentCultureIgnoreCase))
            {
                var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
                row.Children.Add(Lucide.Icon(KindIcon(k), 14, Res("ApexMutedBrush")));
                row.Children.Add(new TextBlock { Text = KindLabel(k), FontSize = 13 });
                var box = new CheckBox { Content = row, IsChecked = picked.Contains(k), MinWidth = 0, Padding = new Thickness(8, 0, 0, 0) };
                Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(box, KindLabel(k));
                box.Checked += (_, _) => picked.Add(k);
                box.Unchecked += (_, _) => picked.Remove(k);
                list.Children.Add(box);
            }
        }
        var flyout = new Flyout { Placement = Microsoft.UI.Xaml.Controls.Primitives.FlyoutPlacementMode.Left };
        void Save(IEnumerable<string>? kinds)
        {
            try
            {
                // (ticking exactly what the package says is no choice: it stays automatic)
                var same = kinds is not null && kinds.ToHashSet().SetEquals(r.DetectedKinds);
                if (inside is not null) { flyout.Hide(); inside(same ? null : kinds?.ToList()); return; }
                ModNotes.SetKinds(r.File.Rel, same ? null : kinds?.OrderBy(k => r.Kinds.Contains(k) ? r.Kinds.ToList().IndexOf(k) : int.MaxValue));
                ApplyKinds(r);
                r.Refresh();
                flyout.Hide();
                FillMods();
                FillModDetails();
            }
            catch (Exception e) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Error, T("Nothing was changed"), ErrorText(e)); }
        }
        var back = new HyperlinkButton { Content = T("Use the detected type"), FontSize = 12, Padding = new Thickness(0), VerticalAlignment = VerticalAlignment.Center,
            IsEnabled = inside is not null || ModNotes.Get(r.File.Rel)?.Kinds is not null };
        back.Click += (_, _) => Save(null);
        var done = new Button { Content = T("Done"), Style = (Style)Application.Current.Resources["AccentButtonStyle"], HorizontalAlignment = HorizontalAlignment.Right };
        done.Click += (_, _) => { if (picked.Count == 0) Save(null); else Save(picked); };
        var foot = new Grid { Padding = new Thickness(12, 10, 12, 10), BorderBrush = Res("ApexCardBorderBrush"), BorderThickness = new Thickness(0, 1, 0, 0) };
        foot.Children.Add(back);
        foot.Children.Add(done);
        var body = new Grid { Width = 300 };
        body.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        body.RowDefinitions.Add(new RowDefinition());
        body.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        body.Children.Add(new TextBlock { Text = T("What is {0}?", r.Name), FontSize = 14, FontWeight = FontWeights.SemiBold, Margin = new Thickness(16, 14, 16, 8), TextTrimming = TextTrimming.CharacterEllipsis });
        var scroll = new ScrollViewer { Content = list, MaxHeight = 420, Padding = new Thickness(12, 0, 16, 8) };
        Grid.SetRow(scroll, 1);
        body.Children.Add(scroll);
        Grid.SetRow(foot, 2);
        body.Children.Add(foot);
        flyout.Content = Design.Parts.PopCard(body);
        flyout.FlyoutPresenterStyle = Design.Parts.Pop(360);
        flyout.ShowAt(anchor);
    }

    string? _detailsShown; // (the mod, tab and mod inside last shown: another one opens at the top)
    bool _paneKeys;

    void FillModDetails()
    {
        if (!_paneKeys)
        {
            _paneKeys = true;
            // Esc in the pane: from a mod inside back to its merge, else the pane closes (a box keeps Esc for itself)
            ModDetailsPane.KeyDown += (_, e) =>
            {
                if (e.Key != Windows.System.VirtualKey.Escape || e.Handled || e.OriginalSource is TextBox) return;
                e.Handled = true;
                if (_mergeInner is not null) CloseInner();
                else { CloseModDetails(); if (ModDetailsPane.Visibility == Visibility.Collapsed) (_modsGrid ? (Control)ModGrid : ModList).Focus(FocusState.Keyboard); } // (changes not saved: it asks, the pane stays)
            };
        }
        // the keyboard stays where it was: on the control of the same name once the pane is made again
        var had = Content?.XamlRoot is { } root ? FocusManager.GetFocusedElement(root) as Control : null;
        // ("": a tab, whose place the chosen tab takes)
        var focusName = had is not { FocusState: FocusState.Keyboard } || !IsInside(had, ModDetailsPane) ? null
            : had is SelectorBarItem ? "" : had.Tag is string { Length: > 6 } keep && keep.StartsWith("focus:") ? keep : Microsoft.UI.Xaml.Automation.AutomationProperties.GetName(had) is { Length: > 0 } n ? n : (had as ContentControl)?.Content as string;
        FillModDetailsNow();
        var shown = $"{(DraftRow() ?? Picked().FirstOrDefault())?.File.Rel}|{_detailsTab}|{_mergeInner}";
        if (shown != _detailsShown) { _detailsShown = shown; ModDetailsScroll.ChangeView(null, 0, null, true); }
        if (focusName is not null)
            DispatcherQueue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low, () =>
                ((focusName.Length == 0 ? null : FindNamed(ModDetailsPane, focusName)) ?? FindNamed(ModDetailsHead, null))?.Focus(FocusState.Keyboard));
    }

    static bool IsInside(DependencyObject? e, DependencyObject root)
    {
        for (; e is not null; e = VisualTreeHelper.GetParent(e)) if (ReferenceEquals(e, root)) return true;
        return false;
    }

    // the control with that name (null: the tab that is chosen)
    static Control? FindNamed(DependencyObject d, string? name)
    {
        for (var i = 0; i < VisualTreeHelper.GetChildrenCount(d); i++)
        {
            var k = VisualTreeHelper.GetChild(d, i);
            if (k is Control { IsEnabled: true, Visibility: Visibility.Visible } c && (name is null ? c is SelectorBarItem { IsSelected: true }
                : name == Microsoft.UI.Xaml.Automation.AutomationProperties.GetName(c) || c.Tag as string == name || c is ContentControl { Content: string s } && s == name)) return c;
            if (FindNamed(k, name) is { } found) return found;
        }
        return null;
    }

    void FillModDetailsNow()
    {
        var host = ModDetails;
        host.Children.Clear();
        ModDetailsHead.Children.Clear();
        ModDetailsFoot.Children.Clear();
        ModDetailsFoot.ColumnDefinitions.Clear();
        ModDetailsFoot.Visibility = Visibility.Collapsed;
        (_mergePaint, _mergeShowRow) = (null, null);
        var picked = DraftRow() is { } open ? [open] : Picked(); // (a merge with changes not saved stays open whatever the list shows)
        // (nothing chosen: no pane, the list has the whole width)
        var opens = ModDetailsPane.Visibility == Visibility.Collapsed;
        ModDetailsPane.Visibility = _findPage is not null || _orderPage is not null || picked.Count == 0 ? Visibility.Collapsed : Visibility.Visible;
        ModColDetails.Width = new GridLength(_modsNarrow || ModDetailsPane.Visibility == Visibility.Collapsed ? 0 : ModDetailsPane.Width + 16);
        // (the list gets narrower as the pane opens: the mod chosen stays in sight)
        if (opens && ModDetailsPane.Visibility == Visibility.Visible && picked.Count == 1 && picked[0] is var seen)
            DispatcherQueue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low, () => (_modsGrid ? (ListViewBase)ModGrid : ModList).ScrollIntoView(seen));
        // (over the grid the pane would hide whole columns of tiles: the grid makes room for it instead)
        var room = _modsNarrow && ModDetailsPane.Visibility == Visibility.Visible ? ModDetailsPane.Width + 16 : 0;
        if (ModGrid.Padding.Right != 24 + room) { ModGrid.Padding = new Thickness(0, 0, 24 + room, 72); FitModGrid(); }
        PlaceSelectionBar();
        if (picked.Count == 0) return;
        if (picked.Count > 1) { FillManyDetails(picked); return; }
        FillOneModDetails(picked[0]);
    }

    // an icon button that is off reads as off: its icon keeps a fixed colour, so the whole button fades
    static T Dims<T>(T b) where T : Control
    {
        void Show() => b.Opacity = b.IsEnabled ? 1 : 0.5;
        b.IsEnabledChanged += (_, _) => Show();
        Show();
        return b;
    }

    static Button IconButton(string icon, string tip, string? brush = null) => Dims(Design.Parts.Icon(icon, tip, ink: brush is null ? null : Res(brush)));

    // (brush: the icon and the text in that colour, as the red of Remove)
    static Button WideButton(string icon, string text, Action click, string? brush = null)
    {
        var s = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        s.Children.Add(Lucide.Icon(icon, 15, brush is null ? null : Res(brush)));
        var label = new TextBlock { Text = text, TextTrimming = TextTrimming.CharacterEllipsis };
        if (brush is not null) label.Foreground = Res(brush);
        s.Children.Add(label);
        var b = new Button { Content = s, HorizontalAlignment = HorizontalAlignment.Stretch, Height = Design.Size.Control };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(b, text);
        b.Click += (_, _) => click();
        return Dims(b);
    }

    static Border Warn(string title, string? text, string? action = null, Action? run = null)
    {
        var s = new StackPanel { Spacing = 4 };
        var head = new Grid { ColumnSpacing = 8 };
        head.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        head.ColumnDefinitions.Add(new ColumnDefinition());
        head.Children.Add(Lucide.Icon("triangle-alert", 15, Res("ApexWarningBrush")));
        var t = new TextBlock { Text = title, FontSize = 13, FontWeight = FontWeights.SemiBold, Foreground = Res("ApexWarningBrush"), TextWrapping = TextWrapping.Wrap };
        Grid.SetColumn(t, 1);
        head.Children.Add(t);
        s.Children.Add(head);
        if (text is not null) s.Children.Add(new TextBlock { Text = text, FontSize = 12, Foreground = Res("ApexWarningTextBrush"), TextWrapping = TextWrapping.Wrap });
        if (action is not null && run is not null) s.Children.Add(Link(action, run));
        return new Border
        {
            Child = s, Padding = new Thickness(12), CornerRadius = new CornerRadius(8), BorderThickness = new Thickness(1),
            Background = Res("ApexWarningSoftBrush"), BorderBrush = Res("ApexWarningLineBrush"),
        };
    }

    void SetPicture(ModRow r, string? file)
    {
        try
        {
            ModNotes.SetPicture(r.File.Rel, file);
            r.Image = null;
            Safe(LoadModPicturesAsync([r]).ContinueWith(_ => DispatcherQueue.TryEnqueue(FillModDetails)));
        }
        catch (Exception e) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Error, T("The picture was not saved"), ErrorText(e)); }
    }

    async Task RenameModAsync(ModRow r)
    {
        if (await AskName(T("Rename mod"), r.Name, T("Rename")) is { } name) await RenameModAsync(r, name);
    }

    async Task RenameModAsync(ModRow r, string name)
    {
        if (ModsBusy()) return;
        var (old, oldRel) = (r.Name, r.File.Rel);
        try
        {
            Replace(r, await ModWork(() => ModLibrary.Rename(r.File, name))); // (as in ModsChange)
            if (_detailsFor == oldRel) _detailsFor = r.File.Rel; // (the details stay on the tab they were on)
            // (this merge's drafted name, given by F2 instead: nothing left to save)
            if (_draft is { } d && d.Name == r.Name && ModMerge.Info(r.File)?.Dir.Equals(d.Dir, StringComparison.OrdinalIgnoreCase) == true) d.Name = null;
            ModsResult(T("Renamed to {0}", r.Name), async () =>
            {
                try
                {
                    var was = r.File.Rel;
                    Replace(r, await ModWork(() => ModLibrary.Rename(r.File, old)));
                    if (_detailsFor == was) _detailsFor = r.File.Rel;
                }
                catch (Exception e) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Error, T("Nothing was changed"), ErrorText(e)); }
                Safe(ModsAgain()); // (the list may have been read again since: its rows are new ones)
            });
        }
        catch (Exception e) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Error, T("Nothing was changed"), ErrorText(e)); }
        FillMods();
    }

    async void RemoveMods(List<ModRow> rows)
    {
        if (ModsBusy()) return;
        rows = rows.Where(Mine).ToList();
        if (rows.Count == 0) return;
        var merged = rows.Where(r => ModMerge.IsMerged(r.File)).ToList();
        var text = (rows.Count == 1 ? T("{0} is removed from the game. You can restore it from the Recycle Bin.", rows[0].Name)
            : T("{0} mods are removed from the game. You can restore them from the Recycle Bin.", rows.Count))
            + (rows.Any(HasItems) ? "\n\n" + T("Lots and Sims that use its objects or outfits lose them the next time you save without it.") : "");
        // (a merged mod's originals go back unless the player says otherwise: none is left kept where nothing shows it)
        var body = new StackPanel { Spacing = 16, Width = Design.Dialogs.Small };
        body.Children.Add(Design.Dialogs.Words(text));
        var keep = new CheckBox { IsChecked = true, Content = new TextBlock { TextWrapping = TextWrapping.Wrap, Text = T("Keep the {0} mods inside it as separate mods", merged.Sum(r => ModMerge.Info(r.File)?.Originals.Count ?? 0)) } };
        if (merged.Count > 0)
        {
            body.Children.Add(keep);
            var gone = Muted(T("The mods inside it also go to the Recycle Bin."));
            gone.Visibility = Visibility.Collapsed;
            keep.Checked += (_, _) => gone.Visibility = Visibility.Collapsed;
            keep.Unchecked += (_, _) => gone.Visibility = Visibility.Visible;
            body.Children.Add(gone);
        }
        var d = new ContentDialog { Title = rows.Count == 1 ? T("Move this mod to the Recycle Bin?") : T("Move these mods to the Recycle Bin?"), Content = body, PrimaryButtonText = T("Move to the Recycle Bin"), CloseButtonText = T("Cancel"),
            XamlRoot = Content.XamlRoot, DefaultButton = ContentDialogButton.None, PrimaryButtonStyle = DangerButton };
        if (await ShowDialog(d) != ContentDialogResult.Primary) return;
        var back = keep.IsChecked == true;
        var docs = Docs;
        await ModsWork(() =>
        {
            // (one that can't go, held by another program, does not stop the rest; its error is told after)
            Exception? first = null;
            foreach (var r in rows)
                try
                {
                    if (!merged.Contains(r)) ModLibrary.Remove(r.File);
                    else if (back) ModMerge.Split(docs, r.File);
                    else ModMerge.RemoveAll(docs, r.File);
                    App.Event("Mods", $"to the Recycle Bin: {r.File.Rel}{(merged.Contains(r) ? back ? ", its mods back as separate mods" : ", with the mods inside it" : "")}");
                }
                catch (Exception e) when (e is IOException or UnauthorizedAccessException or SetupException) { App.Log(e); first ??= e; }
            if (first is not null) System.Runtime.ExceptionServices.ExceptionDispatchInfo.Throw(first);
        }, rows.Count == 1 ? T("Mod moved to the Recycle Bin") : T("{0} mods moved to the Recycle Bin", rows.Count));
    }

    static void ShowFile(string path)
    {
        try { Process.Start(new ProcessStartInfo("explorer.exe", $"/select,\"{path}\"") { UseShellExecute = true }); }
        catch (Exception e) { App.Log(e); }
    }

    // ---------- a default replacement ----------

    // the game items it replaces: objects and CAS parts by name, each with the game's picture and the mod's (when it brings
    // one); the first few here, every one of them in See all
    UIElement ReplacesPanel(ModRow r, GameIndex gi)
    {
        var d = r.Defaults;
        var panel = new StackPanel { Spacing = 8 };
        var all = d.Objects.Concat(d.CasParts).ToList();
        // (a mod of textures only has no items to show: one line says what it changes)
        if (all.Count == 0) { panel.Children.Add(EmptyPlace("replace", ReplacesSummary(d))); return panel; }
        var head = new Grid();
        head.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(40) });
        head.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(22) });
        head.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(40) });
        head.ColumnDefinitions.Add(new ColumnDefinition());
        TextBlock H(string text, int col) { var x = new TextBlock { Text = text, FontSize = 11, Foreground = Res("ApexMutedBrush"), HorizontalAlignment = col == 3 ? HorizontalAlignment.Left : HorizontalAlignment.Center }; Grid.SetColumn(x, col); return x; }
        head.Children.Add(H(T("Game"), 0));
        head.Children.Add(H(T("Mod"), 2));
        panel.Children.Add(head);
        const int shown = 8;
        foreach (var it in all.Take(shown)) panel.Children.Add(ReplacedRow(it, gi, r.File.Path, d.Objects.Contains(it)));
        if (all.Count > shown)
        {
            var more = new Button { Content = T("See all {0}", all.Count), MinHeight = 36, HorizontalAlignment = HorizontalAlignment.Stretch, Margin = new Thickness(0, 8, 0, 0) };
            more.Click += (_, _) => Safe(SeeAllReplacedAsync(r, gi, all));
            panel.Children.Add(more);
        }
        return panel;
    }

    // one replaced item: the game's picture, an arrow, the mod's picture (or "same" when it brings none), its name
    Grid ReplacedRow(ReplacedItem it, GameIndex gi, string package, bool isObject)
    {
        var g = new Grid { ColumnSpacing = 0 };
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(40) });
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(22) });
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(40) });
        g.ColumnDefinitions.Add(new ColumnDefinition());
        var (game, mod) = (ThumbBox(isObject), ThumbBox(isObject));
        g.Children.Add(game);
        var arrow = Lucide.Icon("chevron-right", 14, Res("ApexMutedBrush"));
        arrow.HorizontalAlignment = HorizontalAlignment.Center;
        arrow.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(arrow, 1);
        g.Children.Add(arrow);
        Grid.SetColumn(mod, 2);
        g.Children.Add(mod);
        var name = new TextBlock { Text = it.Name ?? T("A game item"), FontSize = 12, Foreground = Res("ApexSoftTextBrush"), TextWrapping = TextWrapping.Wrap, MaxLines = 2, VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(10, 0, 0, 0) };
        ToolTipService.SetToolTip(name, $"{it.Name}  {it.Type:X8}:{it.Group:X8}:{it.Instance:X16}");
        Grid.SetColumn(name, 3);
        g.Children.Add(name);
        LoadReplacedThumbs(it, gi, package, game, mod);
        return g;
    }

    static Border ThumbBox(bool isObject, double size = 40)
    {
        var ph = Lucide.Icon(isObject ? "sofa" : "shirt", size * 0.4, Res("ApexMutedBrush"));
        ph.HorizontalAlignment = HorizontalAlignment.Center;
        ph.VerticalAlignment = VerticalAlignment.Center;
        return new Border { Width = size, Height = size, CornerRadius = new CornerRadius(6), Background = Res("ApexPillBrush"), Child = ph };
    }

    void LoadReplacedThumbs(ReplacedItem it, GameIndex gi, string package, Border game, Border mod)
    {
        _ = Task.Run(() => (DefaultReplacements.OriginalThumbnail(gi, it), DefaultReplacements.ModThumbnail(package, it))).ContinueWith(async t =>
        {
            try
            {
                if (!t.IsCompletedSuccessfully) return;
                var (g, m) = t.Result;
                if (g is not null && await SaveCard.ImageOf(g) is { } gimg) game.Child = new Image { Source = gimg, Stretch = Stretch.UniformToFill };
                if (m is not null && await SaveCard.ImageOf(m) is { } mimg) mod.Child = new Image { Source = mimg, Stretch = Stretch.UniformToFill };
                else
                {
                    // (no picture of its own: the game keeps showing its own for it)
                    mod.Child = new TextBlock { Text = T("same"), FontSize = 11, Foreground = Res("ApexMutedBrush"), HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center };
                    ToolTipService.SetToolTip(mod, T("This mod has no picture for it, so the game shows its own."));
                }
            }
            catch (Exception e) { App.Log(e); }
        }, TaskScheduler.FromCurrentSynchronizationContext());
    }

    // every item it replaces, searchable, as tiles: the game's picture and the mod's side by side; pictures load as the
    // tiles come into view
    async Task SeeAllReplacedAsync(ModRow r, GameIndex gi, List<ReplacedItem> all)
    {
        var grid = new GridView { SelectionMode = ListViewSelectionMode.None, Height = 520, Padding = new Thickness(0, 4, 0, 0) };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(grid, T("What it replaces"));
        var loaded = new HashSet<ReplacedItem>();
        StackPanel Tile(ReplacedItem it)
        {
            var isObject = r.Defaults.Objects.Contains(it);
            var pics = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 4, HorizontalAlignment = HorizontalAlignment.Center };
            var (game, mod) = (ThumbBox(isObject, 72), ThumbBox(isObject, 72));
            pics.Children.Add(game);
            pics.Children.Add(mod);
            var tile = new StackPanel { Width = 156, Spacing = 6, Padding = new Thickness(4, 6, 4, 6), Tag = (it, game, mod) };
            tile.Children.Add(pics);
            tile.Children.Add(new TextBlock { Text = it.Name ?? T("A game item"), FontSize = 11, TextWrapping = TextWrapping.Wrap, MaxLines = 2, TextTrimming = TextTrimming.CharacterEllipsis, HorizontalAlignment = HorizontalAlignment.Center, TextAlignment = TextAlignment.Center });
            ToolTipService.SetToolTip(tile, $"{it.Name}  {it.Type:X8}:{it.Group:X8}:{it.Instance:X16}");
            return tile;
        }
        var tiles = all.Select(Tile).ToList();
        grid.ContainerContentChanging += (_, args) =>
        {
            if (args.InRecycleQueue || args.Item is not StackPanel { Tag: (ReplacedItem it, Border game, Border mod) } || !loaded.Add(it)) return;
            LoadReplacedThumbs(it, gi, r.File.Path, game, mod);
        };
        grid.ItemsSource = tiles;
        var search = new TextBox { PlaceholderText = T("Search by name") };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(search, T("Search by name"));
        var count = new TextBlock { FontSize = 12, Foreground = Res("ApexMutedBrush"), VerticalAlignment = VerticalAlignment.Center };
        void Filter()
        {
            var q = search.Text.Trim();
            var shown = q.Length == 0 ? tiles : tiles.Where(x => x.Tag is (ReplacedItem it, Border, Border) && (it.Name ?? "").Contains(q, StringComparison.OrdinalIgnoreCase)).ToList();
            grid.ItemsSource = shown;
            count.Text = shown.Count == tiles.Count ? T("{0} items · game picture, then the mod's", tiles.Count) : T("{0} of {1}", shown.Count, tiles.Count);
        }
        search.TextChanged += (_, _) => Filter();
        Filter();
        var top = new Grid { ColumnSpacing = 12 };
        top.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(260) });
        top.ColumnDefinitions.Add(new ColumnDefinition());
        top.Children.Add(search);
        Grid.SetColumn(count, 1);
        top.Children.Add(count);
        var body = new StackPanel { Spacing = 12, Width = Design.Dialogs.Large };
        body.Children.Add(top);
        body.Children.Add(grid);
        var d = new ContentDialog { Tag = "replace", Title = T("What {0} replaces", r.Name), Content = body, CloseButtonText = T("Close"), XamlRoot = Content.XamlRoot };
        await ShowDialog(d);
    }

    // ---------- what a package holds ----------

    // "12 objects", "1 hairstyle"
    static string PartsText(string kind, int n) => (kind, n == 1) switch
    {
        ("Object", true) => T("1 object"), ("Object", _) => T("{0} objects", n),
        ("Hair", true) => T("1 hairstyle"), ("Hair", _) => T("{0} hairstyles", n),
        ("Outfit", true) => T("1 outfit"), ("Outfit", _) => T("{0} outfits", n),
        ("Top", true) => T("1 top"), ("Top", _) => T("{0} tops", n),
        ("Bottom", true) => T("1 bottom"), ("Bottom", _) => T("{0} bottoms", n),
        ("Shoes", true) => T("1 pair of shoes"), ("Shoes", _) => T("{0} pairs of shoes", n),
        ("Accessory", true) => T("1 accessory"), ("Accessory", _) => T("{0} accessories", n),
        ("Facial hair", true) => T("1 facial hair style"), ("Facial hair", _) => T("{0} facial hair styles", n),
        ("Makeup", true) => T("1 makeup item"), ("Makeup", _) => T("{0} makeup items", n),
        ("Eyebrows", true) => T("1 set of eyebrows"), ("Eyebrows", _) => T("{0} sets of eyebrows", n),
        ("Eye colour", true) => T("1 eye colour"), ("Eye colour", _) => T("{0} eye colours", n),
        ("Skin detail", true) => T("1 skin detail"), ("Skin detail", _) => T("{0} skin details", n),
        ("Tattoo", true) => T("1 tattoo"), ("Tattoo", _) => T("{0} tattoos", n),
        (_, true) => T("1 Create a Sim part"), _ => T("{0} Create a Sim parts", n),
    };

    // ---------- tags ----------

    UIElement TagsRow(List<ModRow> rows)
    {
        var wrap = new WrapPanel { Spacing = 8 };
        var all = ModNotes.Tags.Where(t => rows.All(r => ModNotes.TagsOf(r.File.Rel).Contains(t.Name, StringComparer.OrdinalIgnoreCase))).ToList();
        foreach (var t in all)
        {
            var chip = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
            chip.Children.Add(new Microsoft.UI.Xaml.Shapes.Ellipse { Width = 7, Height = 7, Fill = TagDot.BrushOf(t.Color), VerticalAlignment = VerticalAlignment.Center });
            chip.Children.Add(new TextBlock { Text = t.Name, FontSize = 12, Foreground = TagDot.BrushOf(t.Color), VerticalAlignment = VerticalAlignment.Center });
            var x = Design.Parts.Icon("x", T("Remove tag {0}", t.Name), 24, TagDot.BrushOf(t.Color));
            (x.MinWidth, x.MinHeight) = (0, 0);
            var name = t.Name;
            x.Click += (_, _) => TagMods(rows, name, false);
            chip.Children.Add(x);
            wrap.Children.Add(new Border { Child = chip, Height = 32, Padding = new Thickness(12, 0, 6, 0), CornerRadius = new CornerRadius(8), Background = TagDot.BrushOf(t.Color, 0x26) });
        }
        var content = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        content.Children.Add(Lucide.Icon("plus", 14));
        content.Children.Add(new TextBlock { Text = T("Add tag"), FontSize = 13 });
        var add = new Button { Content = content, Height = 32, Padding = new Thickness(12, 0, 14, 0), CornerRadius = new CornerRadius(8), VerticalAlignment = VerticalAlignment.Center };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(add, T("Add tag"));
        add.Click += (_, _) => TagMenu(rows).ShowAt(add);
        wrap.Children.Add(add);
        return wrap;
    }

    MenuFlyout TagMenu(List<ModRow> rows)
    {
        var menu = new MenuFlyout();
        foreach (var t in ModNotes.Tags)
        {
            var name = t.Name;
            var on = rows.All(r => ModNotes.TagsOf(r.File.Rel).Contains(name, StringComparer.OrdinalIgnoreCase));
            var item = new ToggleMenuFlyoutItem { Text = name, IsChecked = on, Icon = MenuIcon("tag", TagDot.BrushOf(t.Color)) };
            item.Click += (_, _) => TagMods(rows, name, item.IsChecked);
            menu.Items.Add(item);
        }
        if (ModNotes.Tags.Count > 0) menu.Items.Add(new MenuFlyoutSeparator());
        menu.Items.Add(MenuItem(T("New tag…"), () => Safe(NewTagAsync(rows)), "plus"));
        return menu;
    }

    void TagMods(List<ModRow> rows, string tag, bool on)
    {
        // (Undo takes the tag off only the mods that did not have it)
        var added = rows.Where(r => !ModNotes.TagsOf(r.File.Rel).Contains(tag, StringComparer.OrdinalIgnoreCase)).ToList();
        try
        {
            ModNotes.SetTag(rows.Select(r => r.File.Rel), tag, on);
            foreach (var r in rows) r.Refresh();
            if (rows.Count > 1 && on) ModsResult(T("{0} mods tagged {1}", rows.Count, tag), () => TagMods(added, tag, false));
        }
        catch (Exception e) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Error, T("Nothing was changed"), ErrorText(e)); }
        _dragRows = null;
        _folderSig = "";
        FillMods();
    }

    // a tag's name and colour from the player; null when cancelled
    async Task<(string Name, string Color)?> AskTag(string title, string name, string color, string yes)
    {
        var box = new TextBox { Header = T("Name"), Text = name, PlaceholderText = T("Tag name"), MaxLength = 40 };
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(box, T("Tag name"));
        var colors = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8 };
        var chosen = color;
        var rings = new List<Border>();
        foreach (var c in ModNotes.Colors)
        {
            var ring = new Border { Width = 32, Height = 32, CornerRadius = new CornerRadius(16), BorderThickness = new Thickness(2), Padding = new Thickness(3), Tag = c };
            var dot = new Button { Width = 22, Height = 22, CornerRadius = new CornerRadius(11), Padding = new Thickness(0), MinWidth = 0, MinHeight = 0, Background = TagDot.BrushOf(c), BorderThickness = new Thickness(0) };
            Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(dot, T("Colour {0}", Array.IndexOf(ModNotes.Colors, c) + 1));
            var cc = c;
            dot.Click += (_, _) => { chosen = cc; Mark(); };
            ring.Child = dot;
            rings.Add(ring);
            colors.Children.Add(ring);
        }
        // (the ring shows the chosen one; the screen reader hears it)
        void Mark()
        {
            foreach (var x in rings)
            {
                x.BorderBrush = (string)x.Tag == chosen ? Res("ApexSoftTextBrush") : null;
                Microsoft.UI.Xaml.Automation.AutomationProperties.SetItemStatus(x.Child, (string)x.Tag == chosen ? T("Selected") : "");
            }
        }
        Mark();
        var body = new StackPanel { Spacing = 16, Width = Design.Dialogs.Small };
        body.Children.Add(box);
        body.Children.Add(new StackPanel { Spacing = 8, Children = { Design.Parts.Label(T("Colour")), colors } });
        var d = new ContentDialog { Tag = "tag", Title = title, Content = body, PrimaryButtonText = yes, CloseButtonText = T("Cancel"), DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot };
        void Check() => d.IsPrimaryButtonEnabled = box.Text.Trim().Length > 0;
        box.TextChanged += (_, _) => Check();
        Check();
        return await ShowDialog(d) == ContentDialogResult.Primary && box.Text.Trim().Length > 0 ? (box.Text, chosen) : null;
    }

    async Task NewTagAsync(List<ModRow>? rows)
    {
        var next = ModNotes.Colors[ModNotes.Tags.Count % ModNotes.Colors.Length];
        if (await AskTag(T("New tag"), "", next, T("Create")) is not { } t) return;
        try
        {
            ModNotes.CreateTag(t.Name, t.Color);
            if (rows is not null) TagMods(rows, t.Name.Trim(), true);
        }
        catch (Exception e) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Error, T("Nothing was changed"), ErrorText(e)); }
        _folderSig = "";
        FillMods();
    }

    async Task EditTagAsync(string name)
    {
        if (await AskTag(T("Edit tag"), name, ModNotes.ColorOf(name), T("Save")) is not { } t) return;
        try
        {
            ModNotes.EditTag(name, t.Name, t.Color);
            if (_modPlace.Equals("#" + name, StringComparison.OrdinalIgnoreCase)) _modPlace = "#" + t.Name.Trim();
            if (_fTags.Remove(name)) _fTags.Add(t.Name.Trim());
        }
        catch (Exception e) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Error, T("Nothing was changed"), ErrorText(e)); }
        foreach (var r in _modRows) r.Refresh();
        _folderSig = "";
        FillMods();
    }

    async Task DeleteTagAsync(string name)
    {
        if (!await Confirm(T("Delete this tag?"), T("{0} is removed from every mod. The mods themselves aren't changed.", name), T("Delete"), danger: true)) return;
        try { ModNotes.DeleteTag(name); _fTags.Remove(name); } catch (Exception e) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Error, T("Nothing was changed"), ErrorText(e)); }
        foreach (var r in _modRows) r.Refresh();
        _folderSig = "";
        FillMods();
    }

    // ---------- remembered between visits ----------

    void LoadViewPrefs()
    {
        var p = ModViewPrefs.Load();
        if (_fOnly is null) _modPlace = p.Place ?? AllMods; // (opened by Show in Mods: its place)
        _modsGrid = p.Grid;
        _modSort = p.Sort;
        _collapsed.Clear();
        foreach (var c in p.Collapsed) _collapsed.Add(c);
        ModSortButton.Click -= OnModSortClick;
        ModSortButton.Click += OnModSortClick;
    }

    void SaveViewPrefs() => ModViewPrefs.Save(new ModViewPrefs.Prefs(_modPlace, _modsGrid, _modSort, [.. _collapsed]));
}

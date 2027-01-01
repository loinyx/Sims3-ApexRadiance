using System.Diagnostics;
using System.Globalization;
using ApexSetup.Design;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using static ApexSetup.Strings;

namespace ApexSetup;

// Worlds: every world a new game can start in, with its own picture. Play starts one there straight away, without the main
// menu, and goes through PlayAsync as a save does. Reads only: no world or save is changed here.
public sealed partial class MainWindow
{
    static readonly (string Id, string Name)[] WorldPlaces =
        [("all", "All"), ("favourites", "Favourites"), ("game", "The Sims 3"), ("packs", "From your expansions"), ("store", "From the store"), ("custom", "Custom worlds")];
    static readonly (string Id, string Name)[] WorldSorts = [("name", "Name"), ("added", "Added"), ("played", "Last played")];

    List<WorldItem>? _worlds; // null: not read yet
    string _worldsOf = "", _worldsSig = "", _worldsHead = "";
    int _worldsRun;
    bool _worldsFilling, _worldsAnew;
    TextBox? _worldSearch;
    TextBlock? _worldsSub;
    ComboBox? _worldPlaces;

    // what was known shows at once; the folders are read off the window's thread and only a change is drawn
    void BuildWorlds()
    {
        if (_game is not { } g)
        {
            (_worldsHead, _worldsOf, _worlds) = ("", "", null);
            WorldsHost.Children.Clear();
            WorldsHost.Children.Add(Heading(T("Worlds")));
            WorldsHost.Children.Add(Muted(T("Choose the game first.")));
            WorldCards.ItemsSource = null;
            WorldsEmpty.Visibility = Visibility.Collapsed;
            return;
        }
        var docs = Docs;
        if (_worldsOf != g.Bin + "|" + docs) (_worldsOf, _worlds, _worldsSig) = (g.Bin + "|" + docs, null, "");
        WorldsHead();
        _ = Read(++_worldsRun);

        async Task Read(int run)
        {
            try
            {
                var (list, saves) = await Task.Run(() => (Worlds.List(g, docs), Worlds.SavesIn(docs)));
                if (run != _worldsRun) return;
                int SavesOf(World w) => saves.GetValueOrDefault(Worlds.SaveKey(Path.GetFileNameWithoutExtension(w.File)));
                var sig = string.Join('\n', list.Select(w => $"{w.Path}|{w.Added.Ticks}|{SavesOf(w)}"));
                if (_worlds is not null && sig == _worldsSig) return;
                _worldsSig = sig;
                _worlds = list.Select(w => new WorldItem(w, this) { Favourite = _settings.WorldFavourites.Contains(w.File, StringComparer.OrdinalIgnoreCase), Saves = SavesOf(w) }).ToList();
            }
            catch (Exception e)
            {
                App.Log(e);
                if (run != _worldsRun || _worlds is not null) return;
                _worlds = [];
            }
            FillWorldPlaces();
            ShowWorlds();
        }
    }

    // the heading, the search field and the two lists: made once, and again in another language or theme
    void WorldsHead()
    {
        var head = $"{Lang}|{_light}|{_settings.Theme}";
        if (head == _worldsHead) return;
        _worldsHead = head;
        var query = _worldSearch?.Text ?? "";
        WorldsHost.Children.Clear();
        _worldsSub = Muted("");
        WorldsHost.Children.Add(Col(Heading(T("Worlds")), _worldsSub));

        _worldSearch = new TextBox { PlaceholderText = T("Search worlds"), Text = query };
        AutomationProperties.SetAutomationId(_worldSearch, "WorldSearch");
        _worldSearch.TextChanged += (_, _) => ShowWorlds();
        _worldSearch.KeyDown += (s, e) => { if (e.Key == Windows.System.VirtualKey.Escape) { ((TextBox)s).Text = ""; e.Handled = true; } };
        // (Windows gives it the focus when what had it scrolls away: the page stays where the player scrolled to)
        _worldSearch.BringIntoViewRequested += (s, e) => { if (((TextBox)s).FocusState != FocusState.Keyboard) e.Handled = true; };
        _worldPlaces = new ComboBox { Width = 200 };
        AutomationProperties.SetAutomationId(_worldPlaces, "WorldPlaces");
        AutomationProperties.SetName(_worldPlaces, T("Worlds"));
        _worldPlaces.SelectionChanged += (_, _) =>
        {
            if (_worldsFilling || _worldPlaces.SelectedIndex < 0) return;
            _settings.WorldPlace = WorldPlaces[_worldPlaces.SelectedIndex].Id;
            _settings.Save();
            ShowWorlds();
        };
        var sort = new ComboBox { Width = 168, ItemsSource = WorldSorts.Select(s => T(s.Name)).ToList(), SelectedIndex = Math.Max(0, Array.FindIndex(WorldSorts, s => s.Id == _settings.WorldSort)) };
        AutomationProperties.SetAutomationId(sort, "WorldSort");
        AutomationProperties.SetName(sort, T("Sort by"));
        sort.SelectionChanged += (_, _) =>
        {
            if (sort.SelectedIndex < 0) return;
            _settings.WorldSort = WorldSorts[sort.SelectedIndex].Id;
            _settings.Save();
            ShowWorlds();
        };
        var row = new Grid { ColumnSpacing = 8 };
        foreach (var w in new[] { new GridLength(1, GridUnitType.Star), GridLength.Auto, GridLength.Auto }) row.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
        Grid.SetColumn(_worldPlaces, 1);
        Grid.SetColumn(sort, 2);
        foreach (var e in new FrameworkElement[] { Parts.SearchField(_worldSearch, T("Search worlds")), _worldPlaces, sort }) row.Children.Add(e);
        WorldsHost.Children.Add(row);

        // (the cards take their colours when they are made: another template makes them anew)
        WorldCards.ItemsSource = null;
        _worldsAnew = !_worldsAnew;
        WorldCards.ItemTemplate = ScreenWorlds.Resources[_worldsAnew ? "WorldTemplateAnew" : "WorldTemplate"];
        FillWorldPlaces();
        ShowWorlds();
    }

    static bool InPlace(WorldItem i, string place) => place switch
    {
        "favourites" => i.Favourite, "game" => i.World.Kind == WorldKind.BaseGame, "packs" => i.World.Kind == WorldKind.Expansion,
        "store" => i.World.Kind == WorldKind.Store, "custom" => i.World.Kind == WorldKind.Custom, _ => true,
    };

    void FillWorldPlaces()
    {
        if (_worldPlaces is null) return;
        _worldsFilling = true;
        _worldPlaces.ItemsSource = WorldPlaces.Select(p => _worlds is { } all ? $"{T(p.Name)} ({all.Count(i => InPlace(i, p.Id))})" : T(p.Name)).ToList();
        _worldPlaces.SelectedIndex = Math.Max(0, Array.FindIndex(WorldPlaces, p => p.Id == _settings.WorldPlace));
        _worldsFilling = false;
    }

    // where a world is from, as its card says it
    public static string WorldFrom(World w) => w.Kind switch
    {
        WorldKind.BaseGame => T("The Sims 3"), WorldKind.Expansion => Expansions.All.First(p => p.Short == w.Pack).Name, WorldKind.Store => T("From the store"), _ => T("Custom worlds"),
    };

    void ShowWorlds()
    {
        if (_worldsSub is null) return;
        WorldsEmpty.Children.Clear();
        var how = T("Play starts a new game there, without the main menu.");
        if (_worlds is not { } all)
        {
            _worldsSub.Text = how;
            WorldCards.ItemsSource = null;
            WorldsEmpty.Children.Add(new ProgressRing { Width = 32, Height = 32, IsActive = true, HorizontalAlignment = HorizontalAlignment.Center, Margin = new Thickness(0, 64, 0, 0) });
            WorldsEmpty.Visibility = Visibility.Visible;
            return;
        }
        // (every word typed is looked for; accents and capitals do not matter)
        var query = _worldSearch?.Text.Trim() ?? "";
        var words = query.Split(' ', StringSplitOptions.RemoveEmptyEntries);
        bool Has(string text, string word) => CultureInfo.InvariantCulture.CompareInfo.IndexOf(text, word, CompareOptions.IgnoreCase | CompareOptions.IgnoreNonSpace) >= 0;
        var found = all.Where(i => InPlace(i, _settings.WorldPlace) && words.All(q => Has(i.World.Name, q) || Has(i.World.File, q) || Has(WorldFrom(i.World), q)))
            .OrderBy(i => i.World.Name, StringComparer.CurrentCultureIgnoreCase);
        var list = (_settings.WorldSort switch
        {
            "added" => found.OrderByDescending(i => i.World.Added),
            "played" => found.OrderByDescending(i => _settings.WorldsPlayed.GetValueOrDefault(i.World.File)),
            _ => found,
        }).ToList();
        _worldsSub.Text = T("{0} worlds you can start a new game in", all.Count) + ". " + how;
        WorldCards.ItemsSource = list;
        WorldsEmpty.Visibility = list.Count == 0 ? Visibility.Visible : Visibility.Collapsed;
        if (list.Count == 0)
            WorldsEmpty.Children.Add(query.Length > 0 ? EmptyPlace("search", T("Nothing found for “{0}”.", query))
                : _settings.WorldPlace == "favourites" ? EmptyPlace("star", T("No favourites yet. Point at a world and choose its star."))
                : EmptyPlace("globe", T(_settings.WorldPlace == "custom"
                    ? "Custom worlds go in Documents\\Electronic Arts\\The Sims 3\\InstalledWorlds. Removing one never touches saves made in it." : "No worlds here.")));
    }

    // every card as high as its picture and its words: the picture keeps its shape as the cards widen
    void OnWorldCardsSized(object sender, SizeChangedEventArgs e)
    {
        var width = e.NewSize.Width;
        if (width <= 0) return;
        var cols = Math.Max(1, (int)((width + WorldLayout.MinColumnSpacing) / (WorldLayout.MinItemWidth + WorldLayout.MinColumnSpacing)));
        var high = Math.Round((width - WorldLayout.MinColumnSpacing * (cols - 1)) / cols * WorldCard.Aspect + WorldCard.Words);
        if (Math.Abs(WorldLayout.MinItemHeight - high) >= 1) WorldLayout.MinItemHeight = high;
    }

    public void WorldFavourite(WorldItem i, bool on)
    {
        i.Favourite = on;
        _settings.WorldFavourites.RemoveAll(f => f.Equals(i.World.File, StringComparison.OrdinalIgnoreCase));
        if (on) _settings.WorldFavourites.Add(i.World.File);
        _settings.Save();
        FillWorldPlaces();
        if (_settings.WorldPlace == "favourites") ShowWorlds();
    }

    public MenuFlyout WorldMenu(WorldItem i, Action changed)
    {
        var menu = new MenuFlyout();
        void Add(string text, string icon, Action run)
        {
            var item = new MenuFlyoutItem { Text = T(text), Icon = Lucide.Element(icon) };
            item.Click += (_, _) => run();
            menu.Items.Add(item);
        }
        Add("Play", "play", () => PlayWorld(i.World));
        menu.Items.Add(new MenuFlyoutSeparator());
        Add(i.Favourite ? "Remove from favourites" : "Add to favourites", "star", () => { WorldFavourite(i, !i.Favourite); changed(); });
        Add("Open folder", "folder", () =>
        {
            try { Process.Start(new ProcessStartInfo("explorer.exe", $"/select,\"{i.World.Path}\"") { UseShellExecute = false })?.Dispose(); }
            catch (System.ComponentModel.Win32Exception e) { App.Log(e); }
        });
        return menu;
    }

    public async void PlayWorld(World w)
    {
        if (!File.Exists(w.Path)) { await Message(T("The game did not start"), T("{0} is no longer in its folder.", w.File)); BuildWorlds(); return; }
        await PlayAsync(Launch.ForWorld(w.File));
    }

    // (for the order Last played; drawn when the page is next opened)
    void WorldStarted(string file) { _settings.WorldsPlayed[file] = DateTime.Now; _settings.Save(); }
}

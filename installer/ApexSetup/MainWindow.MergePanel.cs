using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Media;
using Windows.System;
using static ApexSetup.Strings;

namespace ApexSetup;

// A merge's details: its mods in their order, each with what the player wants of it (moved, updated, replaced, taken out),
// mods added and a new name. All of it waits in a draft (MergeDraft) until Save makes it in one go, or Discard forgets it.
// A merge with changes not saved stays open whatever the list shows, and leaving it asks. A mod inside opens on its own.
public sealed partial class MainWindow
{
    MergeDraft? _draft;                 // of the merge that is open
    string _mergeQuery = "";            // the search in the open merge's list of mods (kept while the panel repaints)
    int _mergeSearchFrom = 8;           // a merge with at least this many mods gets the search
    MergeEditPlan? _draftPlan;          // what the draft would do, when it is known
    int _draftRun;
    string? _mergeInner;                // the mod inside whose details are open (its Rel)
    string? _mergeOpen;                 // the mod whose options show in the list (its Rel)
    Action? _mergePaint;                // the list that shows, painted again
    Action<string>? _mergeShowRow;      // the list that shows, at a mod (its Rel), with the keyboard on it
    bool _leavingMerge, _pickedWaits;
    List<MergeUpdate> _mergeUpdates = [];
    string? _twiceLogged;               // the mods that load twice last written to the log
    (string Key, ModRow Row)? _inner;   // the open mod inside, as a row
    readonly Dictionary<string, string> _innerReplaces = new(StringComparer.OrdinalIgnoreCase); // what a kept mod replaces in the game, by its path; "" when nothing

    // ---------- newer versions ----------

    // which mods of the list are newer versions of mods inside merges; read behind the list, after the game's own keys
    async Task LoadMergeUpdatesAsync(Task after, List<ModRow> rows)
    {
        await after;
        if (!ReferenceEquals(rows, _modRows)) return; // (the list was read again meanwhile)
        var (docs, mods, game) = (Docs, _mods.ToList(), _gameIndex);
        List<MergeUpdate> found;
        try { found = await Task.Run(() => ModMerge.Updates(docs, mods, game)); }
        catch (Exception e) when (e is not OutOfMemoryException) { App.Log(e); return; }
        if (!ReferenceEquals(rows, _modRows)) return;
        _mergeUpdates = found.Where(u => !u.Same).ToList();
        OfferTwice(found.Where(u => u.Same).ToList());
        (_mergeNews, _mergeNewsOf) = (_mergeUpdates.Where(u => !ModViewPrefs.MergeLater.Contains(ModViewPrefs.LaterKey(u.Newer), StringComparer.OrdinalIgnoreCase)).ToList(), docs);
        ShowMergeUpdates();
        foreach (var r in rows)
        {
            var n = _mergeUpdates.Count(u => u.Merged.Rel.Equals(r.File.Rel, StringComparison.OrdinalIgnoreCase));
            if (n == r.NewVersions) continue;
            r.NewVersions = n;
            r.Refresh();
        }
        _mergePaint?.Invoke();
    }

    // loose mods the game loads beside the same mod (or a newer one) inside a merge: said once in the log for Send logs, and
    // on the Mods screen with the way out
    void OfferTwice(List<MergeUpdate> twice)
    {
        var said = string.Join("\r\n", twice.Select(u => $"loads twice: {u.Newer.Rel} beside {u.Original.Rel} inside the merge {u.Merged.Rel}"));
        if (said.Length > 0 && said != _twiceLogged) App.Log(said);
        _twiceLogged = said;
        if (twice.Count == 0 || ModsInfo.IsOpen || ModHunt.Current() is not null) return;
        static string Plain(string file) => Path.GetFileNameWithoutExtension(file);
        var merges = string.Join(", ", twice.Select(u => Plain(u.Merged.Name)).Distinct(StringComparer.OrdinalIgnoreCase));
        SetInfo(ModsInfo, InfoBarSeverity.Warning, twice.Count == 1 ? T("{0} loads twice", Plain(twice[0].Newer.Name)) : T("{0} mods load twice", twice.Count),
            T("A copy is also inside {0}.", merges), T("Turn off"), async () =>
            {
                try { var off = await ModWork(() => ModProfiles.Apply([], twice.Select(u => u.Newer).ToList(), Docs)); ModsResult(T("{0} mods turned off", off.Count), null); }
                catch (Exception e) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Error, T("Nothing was changed"), ErrorText(e)); }
                await ModsAgain();
            });
    }

    // the mod of the list that is a newer version of this one, as it is now (on, and not going in elsewhere)
    ModFile? NewerOf(MergeDraft d, MergeDraft.Item i) => i.Changed ? null
        : _mergeUpdates.FirstOrDefault(u => u.Merge.Dir.Equals(d.Dir, StringComparison.OrdinalIgnoreCase) && u.Original.Rel.Equals(i.Rel, StringComparison.OrdinalIgnoreCase)) is { } u
            && !d.Items.Any(x => Same(x.With ?? x.Added, u.Newer)) ? _mods.FirstOrDefault(m => m.Enabled && Same(m, u.Newer)) : null;

    static bool Same(ModFile? a, ModFile b) => a is not null && a.Rel.Equals(b.Rel, StringComparison.OrdinalIgnoreCase);

    // ---------- the draft ----------

    // the open merge's draft: the one being made, or a new one when the merge is another (or was changed since)
    void DraftFor(ModRow r, MergeRecord merge)
    {
        if (_draft is { } d && d.Dir.Equals(merge.Dir, StringComparison.OrdinalIgnoreCase) && d.Sha256 == merge.Sha256) { d.Rel = r.File.Rel; return; }
        ModMerge.Fresh();
        (_draft, _draftPlan, _mergeOpen, _mergeQuery) = (new MergeDraft(merge), null, null, "");
        _draftRun++;
    }

    // the merge with changes not saved, in the list as it is now (its file may have been moved or renamed since)
    ModRow? DraftRow() => _draft is not { Changed: true } d ? null
        : _modRows.FirstOrDefault(r => r.File.Rel.Equals(d.Rel, StringComparison.OrdinalIgnoreCase) && ModMerge.Info(r.File) is { } i && i.Dir.Equals(d.Dir, StringComparison.OrdinalIgnoreCase))
            ?? _modRows.FirstOrDefault(r => Mine(r) && ModMerge.Info(r.File) is { } i && i.Dir.Equals(d.Dir, StringComparison.OrdinalIgnoreCase));

    // something in the draft changed: the list, the foot, and (a moment later, off the window's thread) what it would do
    void Staged()
    {
        _mergePaint?.Invoke();
        // (a mod inside that is open has a foot of its own)
        if (_mergeInner is null && _modRows.FirstOrDefault(x => x.File.Rel.Equals(_draft?.Rel, StringComparison.OrdinalIgnoreCase)) is { } r && ModMerge.Info(r.File) is { } merge)
        {
            ModDetailsFoot.Children.Clear();
            ModDetailsFoot.ColumnDefinitions.Clear();
            DetailsFoot(r, merge, Mine(r));
            if (FindTab(ModDetailsHead, "inside") is { } tab) tab.Text = MergeTabText(merge);
        }
        var run = ++_draftRun;
        if (_draft is not { Changed: true, OnlyName: false }) { _draftPlan = null; _mergePaint?.Invoke(); return; }
        After(400, () => { if (run == _draftRun) Safe(PlanDraftAsync(run)); });
    }

    // a row that is its whole width: the hover fills it between its lines (the default item lights a smaller rounded shape
    // inside it); the system's focus ring follows its corners
    static readonly Lazy<Style> WholeRowItem = new(() => (Style)Microsoft.UI.Xaml.Markup.XamlReader.Load(
        "<Style xmlns=\"http://schemas.microsoft.com/winfx/2006/xaml/presentation\" TargetType=\"ListViewItem\">" +
        "<Setter Property=\"HorizontalContentAlignment\" Value=\"Stretch\"/><Setter Property=\"Padding\" Value=\"0\"/><Setter Property=\"MinHeight\" Value=\"0\"/>" +
        "<Setter Property=\"UseSystemFocusVisuals\" Value=\"True\"/><Setter Property=\"IsTabStop\" Value=\"True\"/>" +
        "<Setter Property=\"Template\"><Setter.Value><ControlTemplate TargetType=\"ListViewItem\">" +
        "<ContentPresenter Background=\"{TemplateBinding Background}\" CornerRadius=\"{TemplateBinding CornerRadius}\" HorizontalContentAlignment=\"Stretch\" VerticalContentAlignment=\"Stretch\"/>" +
        "</ControlTemplate></Setter.Value></Setter></Style>"));

    static SelectorBarItem? FindTab(DependencyObject d, string key)
    {
        for (var i = 0; i < VisualTreeHelper.GetChildrenCount(d); i++)
        {
            var k = VisualTreeHelper.GetChild(d, i);
            if (k is SelectorBarItem { Tag: string t } s && t == key) return s;
            if (FindTab(k, key) is { } found) return found;
        }
        return null;
    }

    async Task PlanDraftAsync(int run)
    {
        if (_busy || _draft is not { } d || DraftRow() is not { } r) return;
        var plan = d.Plan(Docs, r.File);
        MergeEditPlan? p = null;
        try { p = await Task.Run(plan); }
        catch (Exception e) when (e is not OutOfMemoryException) { App.Log(e); } // (Save plans again, and says it)
        if (run != _draftRun) return;
        _draftPlan = p;
        _mergePaint?.Invoke();
    }

    void RenameMerge(ModRow r, string name)
    {
        if (_draft is not { } d) return;
        d.Name = name == r.Name ? null : name;
        FillModDetails();
        Staged();
    }

    void Discard()
    {
        (_draft, _draftPlan, _mergeOpen) = (null, null, null);
        _draftRun++;
        FillModDetails();
    }

    // why a planned change can't be made, in the player's words
    static List<string> Reasons(MergeEditPlan p) => p.Refusals.Concat(p.Plan?.Refusals ?? []).Select(r => T(r.Key, TArgs(r.Args)))
        .Concat(p.Plan?.Skipped.Select(s => T("{0} can't go in. {1}", Path.GetFileNameWithoutExtension(s.Mod.Name), T(s.Reason.Key, TArgs(s.Reason.Args)))) ?? []).ToList();

    // ---------- leaving with changes not saved ----------

    // true: there are changes not saved, so it asks first. go: once they are saved or discarded; stay: the player stays
    bool AskLeaveMerge(Action go, Action? stay = null)
    {
        if (_leavingMerge) return true;
        if (DraftRow() is not { } r) return false;
        _leavingMerge = true;
        DispatcherQueue.TryEnqueue(() => Safe(LeaveMergeAsync(r, go, stay)));
        return true;
    }

    async Task LeaveMergeAsync(ModRow r, Action go, Action? stay)
    {
        var leave = false;
        try
        {
            var d = new ContentDialog { Tag = "merge", Title = T("Save the changes to {0}?", r.Name), Content = T("If you discard them, they are lost."), PrimaryButtonText = T("Save"), SecondaryButtonText = T("Discard"), CloseButtonText = T("Cancel"),
                DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot };
            var answer = await ShowDialog(d);
            leave = answer == ContentDialogResult.Secondary || answer == ContentDialogResult.Primary && await SaveMergeAsync();
            if (answer == ContentDialogResult.Secondary) Discard();
            if (!leave) stay?.Invoke();
        }
        finally { _leavingMerge = false; }
        if (leave) go();
        else FillModDetails();
    }

    // another mod picked while a merge has changes not saved: asked once the selection has settled (code clears it and adds to
    // it in steps). A selection that only went, as going to another folder does, leaves the merge open.
    bool AskPickedElsewhere()
    {
        if (_leavingMerge) return true;
        if (DraftRow() is null) return false;
        if (_pickedWaits) return true;
        _pickedWaits = true;
        DispatcherQueue.TryEnqueue(() =>
        {
            _pickedWaits = false;
            var want = Picked().Select(x => x.File.Rel).ToList();
            if (DraftRow() is { } r && want.Any(x => !x.Equals(r.File.Rel, StringComparison.OrdinalIgnoreCase))) { AskLeaveMerge(() => SelectMods(want), () => SelectMods([r.File.Rel])); return; }
            FillModDetails();
            FillFooter();
        });
        return true;
    }

    void SelectMods(IReadOnlyCollection<string> rels)
    {
        var list = _modsGrid ? (ListViewBase)ModGrid : ModList;
        list.SelectedItems.Clear();
        foreach (var r in _modShown.Where(r => rels.Contains(r.File.Rel, StringComparer.OrdinalIgnoreCase)).ToList()) list.SelectedItems.Add(r);
        FillModDetails();
        FillFooter();
    }

    // ---------- the list of its mods ----------

    UIElement MergeTab(ModRow r, MergeRecord merge, bool mine)
    {
        var d = _draft!;
        var s = new StackPanel { Spacing = 12 };
        var news = new StackPanel { Spacing = 8 };
        s.Children.Add(news);
        if (mine) s.Children.Add(new TextBlock { Text = T("If two mods change the same thing, the game uses the one higher up. Drag to change the order."), FontSize = 12, Foreground = Res("ApexMutedBrush"), TextWrapping = TextWrapping.Wrap });

        var list = new ListView
        {
            ItemTemplate = EmptyCell(), SelectionMode = ListViewSelectionMode.None, IsItemClickEnabled = true, Padding = new Thickness(0),
            CanReorderItems = mine, CanDragItems = mine, AllowDrop = mine,
            Background = Res("ApexRaisedBrush"), BorderBrush = Res("ApexCardBorderBrush"), BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(Design.Radius.Card),
            ItemContainerStyle = WholeRowItem.Value,
        };
        AutomationProperties.SetName(list, T("Mods in this merge"));
        Action? refilter = null; // the search over a long merge (below): the shown rows follow every change of the draft
        if (mine) AutomationProperties.SetHelpText(list, T("Alt with the up or down arrow moves a mod."));
        list.ItemClick += (_, e) => { if (e.ClickedItem is MergeDraft.Item { Added: null } i) OpenInner(i.Rel); };
        // (the list takes a drop of its own rows only: the side pane's folders must not take them as mods)
        list.DragItemsStarting += (_, _) => (_dragRows, _dragFolder) = (null, null);
        list.DragItemsCompleted += (_, _) => { DragEnded?.Invoke(); Staged(); };
        list.PreviewKeyDown += (_, e) =>
        {
            if (!mine || e.Key is not (VirtualKey.Up or VirtualKey.Down)) return;
            if (!Microsoft.UI.Input.InputKeyboardSource.GetKeyStateForCurrentThread(VirtualKey.Menu).HasFlag(Windows.UI.Core.CoreVirtualKeyStates.Down)) return;
            if (FocusManager.GetFocusedElement(Content.XamlRoot) is not ListViewItem c || list.ItemFromContainer(c) is not MergeDraft.Item i) return;
            e.Handled = true;
            Move(i, e.Key == VirtualKey.Up ? -1 : 1, "");
        };
        list.ContainerContentChanging += (_, a) =>
        {
            if (a.InRecycleQueue || a.Item is not MergeDraft.Item i || a.ItemContainer.ContentTemplateRoot is not Grid g) return;
            if (a.ItemContainer.Tag is null) // (a container is used again for other rows: its pointer is followed once)
            {
                var c = a.ItemContainer;
                c.Tag = "row";
                c.Background = Res("ApexClearBrush");
                c.PointerEntered += (_, _) => c.Background = Res("ApexFillOverBrush");
                c.PointerExited += (_, _) => c.Background = Res("ApexClearBrush");
                c.PointerCanceled += (_, _) => c.Background = Res("ApexClearBrush");
                c.PointerCaptureLost += (_, _) => c.Background = Res("ApexClearBrush");
                c.PointerPressed += (_, _) => c.Background = Res("ApexFillDownBrush");
                c.PointerReleased += (_, _) => c.Background = Res("ApexFillOverBrush");
                HandCursor.On(c);
            }
            Paint(a.ItemContainer, g, i);
            a.Handled = true;
        };

        // what a row's buttons do
        void Move(MergeDraft.Item i, int by, string focus)
        {
            if (_mergeQuery.Length > 0) return; // (a filtered list shows only some rows: the order moves with the search cleared)
            var at = d.Items.IndexOf(i);
            if (at < 0 || at + by < 0 || at + by >= d.Items.Count) return;
            d.Items.Move(at, at + by);
            Staged();
            // (the row was made again: the key that moved it works again)
            DispatcherQueue.TryEnqueue(() =>
            {
                list.ScrollIntoView(i);
                list.UpdateLayout();
                if (list.ContainerFromItem(i) is ListViewItem c) FocusRow(c, focus, FocusState.Keyboard);
            });
        }
        void Open(MergeDraft.Item i)
        {
            _mergeOpen = _mergeOpen == i.Rel ? null : i.Rel;
            PaintAll();
            // (the options of a row low in the list open below its edge: the list follows them)
            if (_mergeOpen is not null)
                DispatcherQueue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low, () =>
                {
                    if (list.ContainerFromItem(i) is ListViewItem c) c.StartBringIntoView(new BringIntoViewOptions { AnimationDesired = true });
                });
        }

        // a row: the grip, the mod and what it replaces or what will become of it, its one action, its options
        void Paint(Microsoft.UI.Xaml.Controls.Primitives.SelectorItem c, Grid g, MergeDraft.Item i)
        {
            var had = FocusManager.GetFocusedElement(Content.XamlRoot) as Control;
            var focus = had is not null && Within(had, g) ? had.Tag as string ?? "" : null;
            var state = had?.FocusState ?? FocusState.Programmatic;
            g.Children.Clear();
            g.ColumnDefinitions.Clear();
            g.RowDefinitions.Clear();
            // (no line under the last row: the card's own edge is there)
            var src = list.ItemsSource as System.Collections.IList;
            var last = src is { Count: > 0 } && ReferenceEquals(src[src.Count - 1], i);
            var first = src is { Count: > 0 } && ReferenceEquals(src[0], i);
            // (the hover and the press fill the whole row between its lines, rounded only where the card is: its first and
            // last row, one pixel inside the card's own border)
            const double inner = Design.Radius.Card - 1;
            (c.Margin, c.CornerRadius) = (new Thickness(0), new CornerRadius(first ? inner : 0, first ? inner : 0, last ? inner : 0, last ? inner : 0));
            (g.MinHeight, g.Padding, g.BorderBrush, g.BorderThickness) = (54, new Thickness(mine ? Design.Space.X3 : Design.Space.X4, Design.Space.X1, Design.Space.X2, Design.Space.X1), Res("ApexHairlineBrush"), new Thickness(0, 0, 0, last ? 0 : 1));
            foreach (var w in new[] { GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto, GridLength.Auto }) g.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
            g.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            g.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            void Put(FrameworkElement e, int col) { Grid.SetColumn(e, col); e.VerticalAlignment = VerticalAlignment.Center; g.Children.Add(e); }

            if (mine && _mergeQuery.Length == 0) // (no grip while the search filters: the order moves with it cleared)
            {
                var grip = Lucide.Icon("grip-vertical", 14, Res("ApexMutedBrush"));
                grip.Margin = new Thickness(0, 0, 8, 0);
                Put(grip, 0);
            }
            var newer = NewerOf(d, i);
            var text = new StackPanel { Spacing = 2, Opacity = i.Out is null ? 1 : 0.55, Margin = new Thickness(0, Design.Space.X1, Design.Space.X2, Design.Space.X1) };
            text.Children.Add(new TextBlock { Text = i.Name, FontSize = 13, FontWeight = FontWeights.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis });
            var what = new TextBlock { FontSize = 12, TextWrapping = TextWrapping.Wrap, MaxLines = 3, TextTrimming = TextTrimming.CharacterEllipsis };
            text.Children.Add(what);
            Put(text, 1);
            void Say(string line, Brush brush)
            {
                (what.Text, what.Foreground) = (line, brush);
                ToolTipService.SetToolTip(text, i.Name + "\n" + line);
                AutomationProperties.SetName(c, i.Name + ", " + line);
            }
            var share = _draftPlan?.Plan?.Shares.GetValueOrDefault(i.NewRel);
            string With(string line) => string.Join(" · ", new[] { line, share is null ? null : ShareText(share) }.Where(x => !string.IsNullOrEmpty(x))); // (no share to tell: no dot left hanging)
            if (i.Changed) Say(With(ChangeText(i)), Res(i.Out is null ? "ApexSuccessBrush" : "ApexSoftTextBrush"));
            else if (newer is not null) Say(With(T("New version: {0}", Path.GetFileNameWithoutExtension(newer.Name))), Res("ApexWarningBrush"));
            else
            {
                Say(With(ModRow.SizeText(i.Size)), Res("ApexMutedBrush"));
                WhatItReplaces(merge, i.Rel, summary =>
                {
                    if (!g.Children.Contains(text)) return; // (the row was painted again)
                    Say(With(summary + " · " + ModRow.SizeText(i.Size)), Res("ApexMutedBrush"));
                });
            }

            if (mine && (i.Changed || newer is not null))
            {
                var label = i.Out is not null ? T("Keep") : i.Changed ? T("Undo") : T("Update");
                var act = new HyperlinkButton { Content = label, Tag = "act", Padding = new Thickness(Design.Space.X2, Design.Space.X1, Design.Space.X2, Design.Space.X1), FontSize = Design.TextSize.Small, FontWeight = FontWeights.SemiBold };
                AutomationProperties.SetName(act, label + ", " + i.Name);
                act.Click += (_, _) =>
                {
                    if (i.Added is not null) d.Items.Remove(i);
                    else if (i.Changed) (i.Out, i.With, i.Newer) = (null, null, false);
                    else (i.With, i.Newer) = (newer, true);
                    Staged();
                };
                Put(act, 2);
            }
            var open = _mergeOpen == i.Rel && i.Out is null;
            if (mine && i.Out is null)
            {
                var more = IconButton(open ? "chevron-up" : "chevron-down", T("Options for {0}", i.Name));
                more.Tag = "more";
                more.Click += (_, _) => Open(i);
                Put(more, 3);
            }
            if (mine && open)
            {
                var options = new Grid { ColumnSpacing = Design.Space.X2, RowSpacing = Design.Space.X2, Margin = new Thickness(0, Design.Space.X1, Design.Space.X2, Design.Space.X2) };
                options.ColumnDefinitions.Add(new ColumnDefinition());
                options.ColumnDefinitions.Add(new ColumnDefinition());
                var at = d.Items.IndexOf(i);
                Button Option(string tag, string label, Action click, bool enabled = true)
                {
                    var b = Dims(new Button { Content = new TextBlock { Text = label, FontSize = Design.TextSize.Caption, TextTrimming = TextTrimming.CharacterEllipsis }, Tag = tag, HorizontalAlignment = HorizontalAlignment.Stretch, Height = Design.Size.ControlSmall, Padding = new Thickness(Design.Space.X2, 0, Design.Space.X2, 0), IsEnabled = enabled });
                    AutomationProperties.SetName(b, label + ", " + i.Name);
                    ToolTipService.SetToolTip(b, label);
                    b.Click += (_, _) => click();
                    if (options.Children.Count % 2 == 0) options.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
                    Grid.SetRow(b, options.Children.Count / 2);
                    Grid.SetColumn(b, options.Children.Count % 2);
                    options.Children.Add(b);
                    return b;
                }
                Option("up", T("Move up"), () => Move(i, -1, "up"), at > 0 && _mergeQuery.Length == 0);
                Option("down", T("Move down"), () => Move(i, 1, "down"), at < d.Items.Count - 1 && _mergeQuery.Length == 0);
                if (i.Added is null)
                {
                    Option("file", T("Replace file"), () => Safe(ReplaceInsideAsync(r, i.Rel)));
                    Button? take = null;
                    take = Option("out", T("Take out"), () =>
                    {
                        // (the row is made again while the menu has the keyboard)
                        var menu = TakeOutMenu(r, i.Rel);
                        menu.Closed += (_, _) => DispatcherQueue.TryEnqueue(() => FocusRow(c, "out", FocusState.Programmatic));
                        menu.ShowAt(take!);
                    });
                }
                Grid.SetRow(options, 1);
                Grid.SetColumn(options, 1);
                Grid.SetColumnSpan(options, 3);
                g.Children.Add(options);
            }
            if (focus is not null) DispatcherQueue.TryEnqueue(() => FocusRow(c, focus, state));
        }

        void PaintAll()
        {
            refilter?.Invoke(); // (an undo or an added mod changes the draft: the filtered rows follow it)
            news.Children.Clear();
            var found = mine ? d.Items.Where(i => NewerOf(d, i) is not null).ToList() : [];
            if (found.Count > 0)
            {
                var all = Link(T("Update all"), () =>
                {
                    foreach (var i in found)
                        if (NewerOf(d, i) is { } n) (i.With, i.Newer) = (n, true);
                    Staged();
                });
                news.Children.Add(Banner("sparkles", found.Count == 1 ? T("1 mod has a new version") : T("{0} mods have a new version", found.Count), all));
            }
            if (d.Changed && _draftPlan is { CanRun: false } no)
                foreach (var why in Reasons(no)) news.Children.Add(Warn(why, null));
            if (d.Left < 2) news.Children.Add(Warn(T("Saving removes the merge"), T("A merge needs at least 2 mods. The ones that stay are separate mods again.")));
            news.Visibility = news.Children.Count > 0 ? Visibility.Visible : Visibility.Collapsed;
            foreach (var i in d.Items)
                if (list.ContainerFromItem(i) is ListViewItem { ContentTemplateRoot: Grid g } c) Paint(c, g, i);
        }

        // A long merge has a search over its mods (name or file); while it filters, the order cannot be dragged
        if (d.Items.Count >= _mergeSearchFrom)
        {
            var search = new TextBox { PlaceholderText = T("Search mods"), Text = _mergeQuery };
            void Filter()
            {
                _mergeQuery = search.Text.Trim();
                var q = _mergeQuery;
                list.CanReorderItems = list.CanDragItems = list.AllowDrop = mine && q.Length == 0;
                if (q.Length == 0) { if (!ReferenceEquals(list.ItemsSource, d.Items)) list.ItemsSource = d.Items; return; }
                var found = d.Items.Where(i => i.Name.Contains(q, StringComparison.CurrentCultureIgnoreCase) || i.Rel.Contains(q, StringComparison.CurrentCultureIgnoreCase)).ToList();
                // (the same rows: the list is left as it is, so the row with the keyboard and the scroll stay)
                if (list.ItemsSource is not List<MergeDraft.Item> had || !had.SequenceEqual(found)) list.ItemsSource = found;
            }
            search.TextChanged += (_, _) => PaintAll();
            refilter = Filter;
            s.Children.Insert(s.Children.IndexOf(news) + 1, Design.Parts.SearchField(search, T("Search mods")));
            Filter();
        }
        else
        {
            _mergeQuery = "";
            list.ItemsSource = d.Items;
        }
        PaintAll();
        s.Children.Add(list);
        FitInPane(list);
        _mergePaint = PaintAll;
        _mergeShowRow = rel =>
        {
            if (d.Items.FirstOrDefault(i => i.Rel.Equals(rel, StringComparison.OrdinalIgnoreCase)) is not { } i) return;
            list.ScrollIntoView(i);
            list.UpdateLayout();
            if (list.ContainerFromItem(i) is ListViewItem c) c.Focus(FocusState.Programmatic);
        };
        return s;
    }

    static bool Within(DependencyObject? e, DependencyObject root)
    {
        for (; e is not null; e = VisualTreeHelper.GetParent(e)) if (ReferenceEquals(e, root)) return true;
        return false;
    }

    // the row's button of that name, else its options, else the row
    static void FocusRow(Control row, string tag, FocusState state)
    {
        static IEnumerable<Control> Buttons(DependencyObject e)
        {
            for (var n = 0; n < VisualTreeHelper.GetChildrenCount(e); n++)
            {
                var k = VisualTreeHelper.GetChild(e, n);
                if (k is Microsoft.UI.Xaml.Controls.Primitives.ButtonBase button) yield return button;
                else foreach (var b in Buttons(k)) yield return b;
            }
        }
        var all = Buttons(row).Where(b => b.IsEnabled).ToList();
        ((tag.Length == 0 ? null : all.FirstOrDefault(b => (b.Tag as string) == tag) ?? all.FirstOrDefault(b => b.Tag as string is "more" or "act")) ?? row).Focus(state == FocusState.Unfocused ? FocusState.Programmatic : state);
    }

    static Border Banner(string icon, string text, HyperlinkButton action)
    {
        var g = new Grid { ColumnSpacing = Design.Space.X3 };
        foreach (var w in new[] { GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto }) g.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
        var i = Lucide.Icon(icon, 15, Res("ApexAccentBrush"));
        i.VerticalAlignment = VerticalAlignment.Center;
        g.Children.Add(i);
        var t = new TextBlock { Text = text, FontSize = 13, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center };
        AutomationProperties.SetLiveSetting(t, Microsoft.UI.Xaml.Automation.Peers.AutomationLiveSetting.Polite);
        Grid.SetColumn(t, 1);
        g.Children.Add(t);
        action.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(action, 2);
        g.Children.Add(action);
        return new Border { Child = g, Padding = new Thickness(16, 12, 16, 12), CornerRadius = new CornerRadius(Design.Radius.Card), Background = Res("ApexAccentSoftBrush"), BorderBrush = Res("ApexAccentLineBrush"), BorderThickness = new Thickness(1) };
    }

    // what becomes of a mod when the change is saved
    static string ChangeText(MergeDraft.Item i) => i switch
    {
        { Added: not null } => T("Goes in when you save"),
        { Out: TakeOutTo.On } => T("Comes out when you save, turned on"),
        { Out: TakeOutTo.Off } => T("Comes out when you save, turned off"),
        { Out: TakeOutTo.Bin } => T("Goes to the Recycle Bin when you save"),
        { Newer: true, With: { } w } => T("Updates when you save: {0}", Path.GetFileNameWithoutExtension(w.Name)),
        { With: { } w } => T("Is replaced when you save: {0}", Path.GetFileNameWithoutExtension(w.Name)),
        _ => "",
    };

    static string ShareText(MergeShare s) => string.Join(" · ", new[]
    {
        s.Kept == 0 ? null : s.Kept == 1 ? T("Has priority in 1 item") : T("Has priority in {0} items", s.Kept),
        s.Replaced == 0 ? null : s.Replaced == 1 ? T("1 item replaced, the rest goes in") : T("{0} items replaced, the rest goes in", s.Replaced),
    }.OfType<string>());

    // what a mod of the merge replaces in the game, read from the copy kept at the merge
    void WhatItReplaces(MergeRecord merge, string rel, Action<string> say)
    {
        if (_gameIndex is not { } gi) return;
        var kept = merge.Originals.FirstOrDefault(o => o.Rel.Equals(rel, StringComparison.OrdinalIgnoreCase)) is { } o ? ModMerge.KeptPath(merge, o) : "";
        if (_innerReplaces.TryGetValue(kept, out var known)) { if (known.Length > 0) say(known); return; }
        if (!File.Exists(kept)) return;
        _ = Task.Run(() => DefaultReplacements.Analyze(gi, kept)).ContinueWith(t =>
        {
            if (!t.IsCompletedSuccessfully) return;
            _innerReplaces[kept] = known = t.Result.Replaced > 0 ? ReplacesSummary(t.Result) : "";
            if (known.Length > 0) say(known);
        }, TaskScheduler.FromCurrentSynchronizationContext());
    }

    // ---------- what the player does to a mod ----------

    MergeDraft.Item? DraftItem(string rel) => _draft?.Items.FirstOrDefault(i => i.Added is null && i.Rel.Equals(rel, StringComparison.OrdinalIgnoreCase));

    // the change is seen in the list: from the mod's own details, back to it
    void ToMergeList()
    {
        if (_mergeInner is not null)
        {
            (_mergeInner, _detailsTab) = (null, "inside");
            FillModDetails();
        }
        Staged();
    }

    void TakeOut(string rel, TakeOutTo to)
    {
        if (DraftItem(rel) is not { } i) return;
        (i.Out, i.With, i.Newer) = (to, null, false);
        ToMergeList();
    }

    MenuFlyout TakeOutMenu(ModRow r, string rel)
    {
        var menu = new MenuFlyout();
        menu.Items.Add(MenuItem(r.File.Enabled ? T("Stays on, as a separate mod") : T("Turned on, as a separate mod"), () => TakeOut(rel, TakeOutTo.On), "power"));
        menu.Items.Add(MenuItem(T("Turned off: the game's own items come back"), () => TakeOut(rel, TakeOutTo.Off), "power-off"));
        menu.Items.Add(new MenuFlyoutSeparator());
        menu.Items.Add(MenuItem(T("Goes to the Recycle Bin"), () => TakeOut(rel, TakeOutTo.Bin), "trash-2", danger: true));
        return menu;
    }

    async Task ReplaceInsideAsync(ModRow r, string rel)
    {
        var draft = _draft;
        var picker = new Microsoft.Windows.Storage.Pickers.FileOpenPicker(AppWindow.Id);
        picker.FileTypeFilter.Add(".package");
        if (await picker.PickSingleFileAsync() is not { } file) return;
        if (!ReferenceEquals(draft, _draft) || DraftItem(rel) is not { } i) return; // (the merge changed meanwhile)
        try { (i.With, i.Newer, i.Out) = (_mods.FirstOrDefault(m => m.Path.Equals(file.Path, StringComparison.OrdinalIgnoreCase)) ?? ModMerge.Outside(file.Path), false, null); }
        catch (Exception e) when (e is IOException or UnauthorizedAccessException) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Error, T("Nothing was changed"), ErrorText(e)); return; }
        ToMergeList();
    }

    // other mods that can go in: packages of the player's that are on. The list starts with the merge's own folder (the
    // mods it was made from sit there), with All mods one click away; search by name or folder; Select all or Ctrl+A
    // takes every mod shown
    async Task AddToMergeAsync(ModRow r)
    {
        if (_draft is not { } draft) return;
        var all = _modRows.Where(x => Mine(x) && x.File.Enabled && !ReferenceEquals(x, r) && !draft.Items.Any(i => Same(i.With ?? i.Added, x.File)))
            .OrderBy(x => x.Name, StringComparer.CurrentCultureIgnoreCase).ToList();
        var folder = r.File.Folder;
        bool Here(ModRow x) => x.File.Folder.Equals(folder, StringComparison.OrdinalIgnoreCase);
        var scoped = all.Any(Here) && all.Any(x => !Here(x)); // (the switch only when it changes what is listed)
        var onlyHere = all.Any(Here);
        var chosen = new HashSet<ModRow>();
        var search = new TextBox { PlaceholderText = T("Search mods") };
        var list = new ListView { ItemTemplate = EmptyCell(), SelectionMode = ListViewSelectionMode.Multiple, Height = 320, Padding = new Thickness(0, Design.Space.X1, 0, Design.Space.X1) };
        AutomationProperties.SetName(list, T("Add mods to this merge"));
        list.ContainerContentChanging += (_, a) =>
        {
            if (a.InRecycleQueue || a.Item is not ModRow x || a.ItemContainer.ContentTemplateRoot is not Grid g) return;
            a.ItemContainer.HorizontalContentAlignment = HorizontalAlignment.Stretch;
            g.Children.Clear();
            g.ColumnSpacing = Design.Space.X3;
            if (g.ColumnDefinitions.Count == 0) foreach (var w in new[] { GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto }) g.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
            var tile = Design.IconTile.Of(x.KindIcon, Design.Size.ControlSmall);
            tile.VerticalAlignment = VerticalAlignment.Center;
            g.Children.Add(tile);
            var words = new StackPanel { Spacing = 2, Padding = new Thickness(0, Design.Space.X2, 0, Design.Space.X2), VerticalAlignment = VerticalAlignment.Center };
            words.Children.Add(new TextBlock { Text = x.Name, FontSize = Design.TextSize.Body, TextTrimming = TextTrimming.CharacterEllipsis });
            // (in the folder's own list every row would repeat the folder: what the mod is instead)
            words.Children.Add(new TextBlock { Text = onlyHere ? x.Kind : ModRow.Place(x.File), FontSize = Design.TextSize.Caption, Foreground = Res("ApexMutedBrush"), TextTrimming = TextTrimming.CharacterEllipsis });
            Grid.SetColumn(words, 1);
            g.Children.Add(words);
            var size = new TextBlock { Text = x.Size, FontSize = Design.TextSize.Caption, Foreground = Res("ApexMutedBrush"), VerticalAlignment = VerticalAlignment.Center };
            Grid.SetColumn(size, 2);
            g.Children.Add(size);
            AutomationProperties.SetName(a.ItemContainer, $"{x.Name}, {ModRow.Place(x.File)}, {x.Size}");
            HandCursor.On(a.ItemContainer);
            a.Handled = true;
        };
        // the list in a card, as every list of the launcher; Select all and the count above it
        var listCard = Design.Parts.Card(list);
        var selectAll = new CheckBox { Content = T("Select all"), MinWidth = 0, VerticalAlignment = VerticalAlignment.Center };
        var count = new TextBlock { FontSize = Design.TextSize.Small, Foreground = Res("ApexMutedBrush"), VerticalAlignment = VerticalAlignment.Center };
        var bar = new Grid { Margin = new Thickness(Design.Space.X4, 0, Design.Space.X3, 0) }; // (its box over the rows' boxes, the count over their sizes)
        bar.ColumnDefinitions.Add(new ColumnDefinition());
        bar.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        bar.Children.Add(selectAll);
        Grid.SetColumn(count, 1);
        bar.Children.Add(count);
        var none = EmptyPlace("search", T("No mod can be added to this merge."));
        var body = new StackPanel { Spacing = Design.Space.X3, Width = Design.Dialogs.Medium };
        body.Children.Add(Design.Parts.SearchField(search, T("Search mods")));
        body.Children.Add(bar);
        body.Children.Add(listCard);
        body.Children.Add(none);
        var dlg = new ContentDialog { Tag = "plus", Title = T("Add mods to this merge"), Content = body, PrimaryButtonText = T("Add"), CloseButtonText = T("Cancel"), DefaultButton = ContentDialogButton.Primary, IsPrimaryButtonEnabled = false, XamlRoot = Content.XamlRoot };
        if (scoped)
            body.Children.Insert(1, new Design.Segmented([("folder", ModRow.Place(r.File)), ("layers", T("All mods"))], 0, n => { onlyHere = n == 0; Fill(); }, fill: true));
        List<ModRow> shown = [];
        var filling = false;
        void Counted()
        {
            count.Text = chosen.Count == 0 ? "" : chosen.Count == 1 ? T("1 selected") : T("{0} selected", chosen.Count);
            dlg.IsPrimaryButtonEnabled = chosen.Count > 0;
            filling = true;
            selectAll.IsChecked = shown.Count > 0 && shown.All(chosen.Contains) ? true : shown.Any(chosen.Contains) ? null : false;
            filling = false;
        }
        list.SelectionChanged += (_, e) =>
        {
            if (filling) return;
            foreach (var x in e.AddedItems.OfType<ModRow>()) chosen.Add(x);
            foreach (var x in e.RemovedItems.OfType<ModRow>().Where(shown.Contains)) chosen.Remove(x); // (one a search took away stays chosen)
            Counted();
        };
        void Fill()
        {
            var q = search.Text.Trim();
            shown = all.Where(x => (!onlyHere || Here(x)) && (q.Length == 0 || (x.Name + " " + ModRow.Place(x.File)).Contains(q, StringComparison.CurrentCultureIgnoreCase))).ToList();
            filling = true;
            list.ItemsSource = shown;
            foreach (var x in shown.Where(chosen.Contains)) list.SelectedItems.Add(x);
            filling = false;
            (listCard.Visibility, none.Visibility) = shown.Count == 0 ? (Visibility.Collapsed, Visibility.Visible) : (Visibility.Visible, Visibility.Collapsed);
            bar.Visibility = listCard.Visibility;
            Counted();
        }
        void All(bool on)
        {
            if (on) { foreach (var x in shown) chosen.Add(x); list.SelectAll(); }
            else { foreach (var x in shown) chosen.Remove(x); list.SelectedItems.Clear(); }
            Counted();
        }
        // (from some ticked, a click ticks all: the box's own third state would clear them)
        selectAll.Click += (_, _) => All(!(shown.Count > 0 && shown.All(chosen.Contains)));
        // Ctrl+A takes every mod shown, also from the search field (where it would only select the words)
        var ctrlA = new KeyboardAccelerator { Key = Windows.System.VirtualKey.A, Modifiers = Windows.System.VirtualKeyModifiers.Control };
        ctrlA.Invoked += (_, e) => { All(true); e.Handled = true; };
        body.KeyboardAccelerators.Add(ctrlA);
        body.KeyboardAcceleratorPlacementMode = KeyboardAcceleratorPlacementMode.Hidden;
        search.PreviewKeyDown += (_, e) =>
        {
            if (e.Key != Windows.System.VirtualKey.A || !Microsoft.UI.Input.InputKeyboardSource.GetKeyStateForCurrentThread(Windows.System.VirtualKey.Control).HasFlag(Windows.UI.Core.CoreVirtualKeyStates.Down)) return;
            All(true);
            e.Handled = true;
        };
        search.TextChanged += (_, _) => Fill();
        Fill();
        if (await ShowDialog(dlg) != ContentDialogResult.Primary || !ReferenceEquals(draft, _draft)) return;
        foreach (var x in all.Where(chosen.Contains)) draft.Items.Add(new MergeDraft.Item { Rel = x.File.Rel, Size = x.File.Size, Added = x.File });
        // (the mods added show in the merge's list, wherever the button was pressed)
        if (_mergeInner is not null || _detailsTab != "inside") { (_mergeInner, _detailsTab) = (null, "inside"); FillModDetails(); }
        Staged();
    }

    // ---------- save ----------

    void DraftFoot(ModRow r)
    {
        var f = ModDetailsFoot;
        f.Visibility = Visibility.Visible;
        f.ColumnDefinitions.Add(new ColumnDefinition());
        var s = new StackPanel { Spacing = Design.Space.X3 };
        var t = new TextBlock { Text = T("Changes not saved"), FontSize = 13, FontWeight = FontWeights.SemiBold, TextWrapping = TextWrapping.Wrap };
        AutomationProperties.SetLiveSetting(t, Microsoft.UI.Xaml.Automation.Peers.AutomationLiveSetting.Polite);
        s.Children.Add(t);
        var g = new Grid { ColumnSpacing = Design.Space.X2 };
        g.ColumnDefinitions.Add(new ColumnDefinition());
        g.ColumnDefinitions.Add(new ColumnDefinition());
        g.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var no = new Button { Content = T("Discard"), HorizontalAlignment = HorizontalAlignment.Stretch, Height = Design.Size.ControlLarge };
        no.Click += (_, _) => Discard();
        g.Children.Add(no);
        var yes = MainButton(T("Save"), () => Safe(SaveMergeAsync()));
        Grid.SetColumn(yes, 1);
        g.Children.Add(yes);
        // (more mods can still go in before the save)
        var add = Dims(Design.Parts.IconBoxed("plus", T("Add mods")));
        add.Click += (_, _) => Safe(AddToMergeAsync(r));
        Grid.SetColumn(add, 2);
        g.Children.Add(add);
        s.Children.Add(g);
        f.Children.Add(s);
    }

    // The draft made, all of it or nothing: planned again, shown while it runs (it can be stopped until files move), and what
    // happened. True: saved.
    async Task<bool> SaveMergeAsync()
    {
        if (_busy || _draft is not { } d || DraftRow() is not { } r) return false;
        if (d.OnlyName)
        {
            var was = r.File.Rel;
            await RenameModAsync(r, d.Name!);
            if (r.File.Rel == was) return false; // (it said why)
            _detailsFor = r.File.Rel;
            Discard();
            return true;
        }
        var plan = d.Plan(Docs, r.File);
        _draftRun++;
        var bar = new ProgressBar { Maximum = 1 };
        AutomationProperties.SetName(bar, T("Saving {0}", r.Name));
        var step = new TextBlock { Text = T("Check the files"), FontSize = 13, TextWrapping = TextWrapping.Wrap };
        AutomationProperties.SetLiveSetting(step, Microsoft.UI.Xaml.Automation.Peers.AutomationLiveSetting.Polite);
        var count = new TextBlock { FontSize = 12, Foreground = Res("ApexMutedBrush") };
        var body = new StackPanel { Spacing = 12, Width = Design.Dialogs.Small };
        foreach (var x in new FrameworkElement[] { bar, step, count }) body.Children.Add(x);
        var cts = new CancellationTokenSource();
        var running = true;
        var dlg = new ContentDialog { Tag = "merge", Title = T("Saving {0}", r.Name), Content = body, CloseButtonText = T("Cancel"), XamlRoot = Content.XamlRoot };
        dlg.CloseButtonClick += (_, e) => { if (running) { e.Cancel = true; cts.Cancel(); dlg.CloseButtonText = T("Stopping…"); } };
        var steps = new[] { (MergeStep.Check, T("Check the files")), (MergeStep.Write, T("Write the merged package")), (MergeStep.Verify, T("Check every resource against the originals")), (MergeStep.Move, T("Put the files in place")), (MergeStep.Finish, T("Put the files in place")) };
        var progress = new Progress<MergeProgress>(p =>
        {
            if (!running) return;
            var at = Math.Max(0, Array.FindIndex(steps, x => x.Item1 == p.Step));
            step.Text = steps[at].Item2;
            count.Text = p.Total <= 0 || p.Step >= MergeStep.Move ? "" : $"{ModRow.SizeText(p.Done)} / {ModRow.SizeText(p.Total)}";
            bar.Value = (at + (p.Total > 0 ? (double)p.Done / p.Total : 0)) / steps.Length;
        });
        var shown = ShowDialog(dlg);
        MergeEditPlan? planned = null;
        ModMerge.TakeOutResult? res = null;
        Exception? error = null;
        try
        {
            res = await ModWork(() =>
            {
                planned = plan();
                cts.Token.ThrowIfCancellationRequested();
                return planned.CanRun ? ModMerge.Run(planned, progress, cts.Token) : null;
            });
        }
        catch (OperationCanceledException e) { error = e; }
        catch (Exception e) { App.Log(e); error = e; }
        running = false;

        if (res is null)
        {
            var stopped = error is OperationCanceledException;
            // (a SetupException says itself what is out of place, when something is)
            var why = stopped ? T("Nothing was changed.") : error is SetupException ? ErrorText(error) : error is not null ? ErrorText(error) + " " + T("Your mods are back as they were.")
                : string.Join("\n", Reasons(planned!)) + "\n" + T("Nothing was changed.");
            var title = stopped ? T("Not saved") : T("The merge was not saved");
            dlg.Title = title;
            dlg.Content = new Grid { Width = Design.Dialogs.Small, Children = { Design.Dialogs.Words(why) } };
            dlg.CloseButtonText = T("Close");
            SetInfo(ModsInfo, stopped ? InfoBarSeverity.Informational : InfoBarSeverity.Error, title, why); // (the dialog may be gone: another one takes its place)
            await shown;
            _draftPlan = planned;
            if (error is not null && !stopped) await ModsAgain();
            _mergePaint?.Invoke();
            return false;
        }

        dlg.Hide();
        await shown;
        // (a file the Recycle Bin could not take is in the list instead, turned off: said, so it is no surprise)
        var asked = d.Items.Where(i => i.Added is null && i.Out != TakeOutTo.Bin && (i.Out is not null || res.Remerged is null)).Select(i => i.Rel).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var left = res.Back.Where(m => !asked.Contains(m.Rel)).Select(m => Path.GetFileNameWithoutExtension(m.Name)).ToList();
        var detail = left.Count == 0 ? "" : T("Windows could not move these to the Recycle Bin, so they are in your mods, turned off: {0}", string.Join(", ", left));
        (_draft, _draftPlan, _mergeOpen, _mergeInner) = (null, null, null, null);
        ModsResult(res.Remerged is { } m ? T("{0} saved and checked. It has {1} mods.", Path.GetFileNameWithoutExtension(m.Merged.Name), m.Mods) : T("Every mod is separate again"), null, detail, left.Count == 0 ? InfoBarSeverity.Success : InfoBarSeverity.Warning);
        await ModsAgain();
        if (res.Remerged is { } made)
        {
            (_detailsFor, _detailsTab) = (made.Merged.Rel, "inside");
            SelectMods([made.Merged.Rel]);
        }
        return true;
    }

    // ---------- a mod inside ----------

    void OpenInner(string rel)
    {
        (_mergeInner, _detailsTab) = (rel, "overview");
        FillModDetails();
        // (the row that was clicked is gone: the keyboard goes to the way back, so Esc and Enter return to the list)
        DispatcherQueue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low, () => FirstButton(ModDetailsHead)?.Focus(FocusState.Programmatic));
    }

    static Button? FirstButton(DependencyObject d)
    {
        for (var i = 0; i < VisualTreeHelper.GetChildrenCount(d); i++)
        {
            var k = VisualTreeHelper.GetChild(d, i);
            if (k is Button b) return b;
            if (FirstButton(k) is { } found) return found;
        }
        return null;
    }

    void CloseInner()
    {
        var was = _mergeInner;
        (_mergeInner, _detailsTab) = (null, "inside");
        FillModDetails();
        // (back in the list at the mod that was open, not at its top)
        if (was is not null) DispatcherQueue.TryEnqueue(Microsoft.UI.Dispatching.DispatcherQueuePriority.Low, () => _mergeShowRow?.Invoke(was));
    }

    // the kept copy as a row, its kinds, picture and what it replaces read behind it
    ModRow InnerRow(MergeRecord merge, MergeOriginal o)
    {
        var key = merge.Dir + "|" + o.Rel + "|" + o.Sha256 + "|" + (_gameIndex is null); // (read again once the game's own keys are)
        if (_inner is not { } known || known.Key != key)
        {
            var row = new ModRow(ModMerge.Inside(merge, o), []);
            row.DetectedKinds = row.Kinds;
            _inner = (key, row);
            Safe(Read(row));
        }
        var inner = _inner!.Value.Row;
        inner.Kinds = o.Note?.Kinds is { Count: > 0 } k ? k : inner.DetectedKinds;
        return inner;

        async Task Read(ModRow row)
        {
            var (path, gi, own) = (row.File.Path, _gameIndex, o.Note?.Picture is { } p ? Path.Combine(ModNotes.PictureDir, Path.GetFileName(p)) : null);
            try
            {
                var (kinds, replaces, picture) = await Task.Run(() => (ModKinds.Read(path).Kinds.Select(x => x.ToString()).ToList(), gi is null ? Replacements.None : DefaultReplacements.Analyze(gi, path),
                    own is not null && File.Exists(own) ? File.ReadAllBytes(own) : Mods.Thumbnail(row.File)));
                if (kinds.Count > 0) row.DetectedKinds = kinds;
                row.Defaults = replaces;
                row.Image = await SaveCard.ImageOf(picture);
            }
            catch (Exception e) when (e is IOException or UnauthorizedAccessException or InvalidDataException) { App.Log(e); return; }
            // (not under the player's hands: what they type or open is theirs)
            bool Shown() => _inner?.Row == row && _mergeInner is not null && _mergeInner.Equals(o.Rel, StringComparison.OrdinalIgnoreCase);
            if (!Shown()) return;
            if (FocusManager.GetFocusedElement(Content.XamlRoot) is not TextBox box) { FillModDetails(); return; }
            // (once the player leaves the box, what was read shows)
            // (left for a button being pressed: once its click is done, or the pane made again would take the click away)
            void Left(object s, RoutedEventArgs e)
            {
                box.LostFocus -= Left;
                if (FocusManager.GetFocusedElement(Content.XamlRoot) is Microsoft.UI.Xaml.Controls.Primitives.ButtonBase { IsPressed: true } b)
                {
                    void Done(object _, object __) { b.Click -= Done; b.PointerCaptureLost -= Done; if (Shown()) DispatcherQueue.TryEnqueue(FillModDetails); }
                    b.Click += Done;
                    b.PointerCaptureLost += Done;
                    return;
                }
                if (Shown()) DispatcherQueue.TryEnqueue(FillModDetails);
            }
            box.LostFocus += Left;
        }
    }

    void FillInnerDetails(ModRow r, MergeRecord merge, MergeOriginal o, bool mine)
    {
        var back = Design.Parts.Back(_draft?.Name ?? r.Name, T("Back to {0}", r.Name), CloseInner);
        ModRow row;
        try { row = InnerRow(merge, o); }
        catch (Exception e) when (e is SetupException or IOException or UnauthorizedAccessException or InvalidDataException)
        {
            App.Log(e);
            ModDetailsHead.Children.Add(new Border { Child = back, Padding = new Thickness(20, 14, 12, 10) });
            ModDetails.Children.Add(Warn(T("An original of this merge is missing or changed: {0}", Path.GetFileName(o.Rel)), null));
            return;
        }

        var tabs = new List<(string Key, string Label)> { ("overview", T("Overview")), ("content", T("Content")) };
        if (r.File.Enabled) tabs.Add(("conflicts", T("Conflicts")));
        if (row.Defaults.IsDefault && _gameIndex is not null) tabs.Add(("replaces", T("Replaces")));
        if (mine) tabs.Add(("notes", T("Notes")));
        if (!tabs.Any(t => t.Key == _detailsTab)) _detailsTab = "overview";

        var badges = new List<Border>();
        if (row.Defaults.IsDefault) badges.Add(StripBadge(T("Default replacement"), "replace", "#9CC7EE"));
        ModDetailsHead.Children.Add(HeadPanel(back, PictureTile(row, KindIcon(row.Kinds[0]), o.Note?.Picture is not null), null, NameText(row.Name, row.File.Name), T("Inside the merge {0}", r.Name), badges));
        DetailsTabs(tabs, null);

        // the player's own words about it, kept with the merge
        void Write(Action<ModNote> change) => ModMerge.EditNote(Docs, r.File, o.Rel, change);
        void Change(Action<ModNote> change)
        {
            try { Write(change); }
            catch (Exception e) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Error, T("Nothing was changed"), ErrorText(e)); }
            FillModDetails();
        }
        switch (_detailsTab)
        {
            case "content": ModDetails.Children.Add(ContentTab(row.File.Path)); break;
            case "conflicts": ModDetails.Children.Add(ConflictsTab(r.File, row.File.Path)); break;
            case "replaces": ModDetails.Children.Add(ReplacesTab(row)); break;
            case "notes":
                var notes = o.Note?.Notes ?? "";
                ModDetails.Children.Add(NotesBox(notes, 200, text => { if (text.Trim() != notes) { Write(n => n.Notes = text); notes = text.Trim(); } }));
                break;
            default: InnerOverview(r, row, merge, o, mine, Write, Change); break;
        }
        if (mine) InnerFoot(r, o);
    }

    void InnerOverview(ModRow r, ModRow row, MergeRecord merge, MergeOriginal o, bool mine, Action<Action<ModNote>> write, Action<Action<ModNote>> change)
    {
        var host = ModDetails;
        var d = _draft!;
        var item = DraftItem(o.Rel);
        if (mine && item is { Changed: true })
            host.Children.Add(Banner("info", ChangeText(item), Link(item.Out is not null ? T("Keep") : T("Undo"), () => { (item.Out, item.With, item.Newer) = (null, null, false); FillModDetails(); Staged(); })));
        else if (mine && item is not null && NewerOf(d, item) is { } newer)
            host.Children.Add(Banner("sparkles", T("New version: {0}", Path.GetFileNameWithoutExtension(newer.Name)), Link(T("Update"), () => { (item.With, item.Newer) = (newer, true); ToMergeList(); })));

        var (who, guessed) = o.Note?.Creator is { } set ? (set, false) : (ModCreators.Guess(_mods.Append(row.File)).GetValueOrDefault(row.File.Path), true);
        var written = guessed ? "" : who ?? "";
        host.Children.Add(Facts((T("Size"), FactText(row.Size)), (T("Added"), FactText(Day(Added(row.File)))),
            (T("Creator"), CreatorBox(who, guessed, mine, name => { if (name.Trim() != written) { write(n => n.Creator = name); written = name.Trim(); } }))));
        if (row.Defaults.Replaced > 0) host.Children.Add(Note("replace", "ApexAccentBrush", ReplacesSummary(row.Defaults)));

        var what = Section(T("What it is"), mine ? T("Change") : null, out var pick);
        if (pick is not null) pick.Click += (_, _) => PickKinds(row, pick, kinds => change(n => n.Kinds = kinds));
        what.Children.Add(KindChips(row, o.Note?.Kinds is { Count: > 0 }));
        host.Children.Add(what);

        if (mine)
        {
            var tags = Section(T("Tags"), null, out _);
            tags.Children.Add(InnerTags(o, change));
            host.Children.Add(tags);
        }

        var where = Section(T("Where"), null, out _);
        where.Children.Add(new TextBlock { Text = string.Join(" › ", new[] { ModMerge.FolderName }.Concat(Path.GetRelativePath(Path.GetDirectoryName(merge.Dir)!, row.File.Path).Split(Path.DirectorySeparatorChar))), FontSize = 13, TextWrapping = TextWrapping.Wrap, Foreground = Res("ApexSoftTextBrush") });
        where.Children.Add(Muted(T("If you take it out of the merge, it goes back to {0}.", ModRow.Place(row.File))));
        host.Children.Add(where);
        host.Children.Add(Actions(ActionRow("folder-search", T("Show in Explorer"), null, () => ShowFile(row.File.Path))));
    }

    UIElement InnerTags(MergeOriginal o, Action<Action<ModNote>> change)
    {
        var wrap = new WrapPanel { Spacing = 8 };
        var have = o.Note?.Tags ?? [];
        void Tag(string name, bool on) => change(n =>
        {
            n.Tags = (n.Tags ?? []).Where(t => !t.Equals(name, StringComparison.OrdinalIgnoreCase)).ToList();
            if (on) n.Tags.Add(name);
        });
        foreach (var name in have)
        {
            var color = ModNotes.ColorOf(name);
            var chip = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
            chip.Children.Add(new TextBlock { Text = name, FontSize = 12, Foreground = TagDot.BrushOf(color), VerticalAlignment = VerticalAlignment.Center });
            var x = Design.Parts.Icon("x", T("Remove tag {0}", name), 24, TagDot.BrushOf(color));
            (x.MinWidth, x.MinHeight) = (0, 0);
            x.Click += (_, _) => Tag(name, false);
            chip.Children.Add(x);
            wrap.Children.Add(new Border { Child = chip, Height = Design.Size.ControlSmall, Padding = new Thickness(Design.Space.X3, 0, Design.Space.X1, 0), CornerRadius = new CornerRadius(Design.Radius.Control), Background = TagDot.BrushOf(color, 0x26) });
        }
        var label = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 6 };
        label.Children.Add(Lucide.Icon("tag", 12));
        label.Children.Add(new TextBlock { Text = T("Add tag"), FontSize = 12 });
        var add = new Button { Content = label, Height = Design.Size.ControlSmall, Padding = new Thickness(Design.Space.X3, 0, Design.Space.X4, 0), CornerRadius = new CornerRadius(Design.Radius.Control) };
        AutomationProperties.SetName(add, T("Add tag"));
        add.Click += (_, _) =>
        {
            var menu = new MenuFlyout();
            foreach (var t in ModNotes.Tags)
            {
                var one = new ToggleMenuFlyoutItem { Text = t.Name, IsChecked = have.Contains(t.Name, StringComparer.OrdinalIgnoreCase), Icon = MenuIcon("tag", TagDot.BrushOf(t.Color)) };
                one.Click += (_, _) => Tag(t.Name, one.IsChecked);
                menu.Items.Add(one);
            }
            if (ModNotes.Tags.Count > 0) menu.Items.Add(new MenuFlyoutSeparator());
            menu.Items.Add(MenuItem(T("New tag…"), () => Safe(NewInnerTagAsync(Tag)), "plus"));
            menu.ShowAt(add);
        };
        wrap.Children.Add(add);
        return wrap;
    }

    async Task NewInnerTagAsync(Action<string, bool> tag)
    {
        if (await AskTag(T("New tag"), "", ModNotes.Colors[ModNotes.Tags.Count % ModNotes.Colors.Length], T("Create")) is not { } t) return;
        try { ModNotes.CreateTag(t.Name, t.Color); }
        catch (Exception e) { App.Log(e); SetInfo(ModsInfo, InfoBarSeverity.Error, T("Nothing was changed"), ErrorText(e)); return; }
        _folderSig = "";
        tag(t.Name.Trim(), true);
        FillMods();
    }

    void InnerFoot(ModRow r, MergeOriginal o)
    {
        var f = ModDetailsFoot;
        f.Visibility = Visibility.Visible;
        foreach (var w in new[] { new GridLength(1, GridUnitType.Star), new GridLength(1, GridUnitType.Star), GridLength.Auto }) f.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
        // (a long word in another language ends in an ellipsis, whole in the tooltip)
        Button Wide(string text)
        {
            var b = new Button { Content = new TextBlock { Text = text, TextTrimming = TextTrimming.CharacterEllipsis }, HorizontalAlignment = HorizontalAlignment.Stretch, Height = Design.Size.ControlLarge, Padding = new Thickness(Design.Space.X2, 0, Design.Space.X2, 0) };
            AutomationProperties.SetName(b, text);
            ToolTipService.SetToolTip(b, text);
            return b;
        }
        var swap = Wide(T("Replace file"));
        swap.Click += (_, _) => Safe(ReplaceInsideAsync(r, o.Rel));
        f.Children.Add(swap);
        var take = Wide(T("Take out"));
        take.Click += (_, _) => TakeOutMenu(r, o.Rel).ShowAt(take);
        Grid.SetColumn(take, 1);
        f.Children.Add(take);
        var bin = Dims(Design.Parts.IconBoxed("trash-2", T("Take it out and move it to the Recycle Bin"), ink: Res("ApexErrorBrush")));
        bin.Click += (_, _) => TakeOut(o.Rel, TakeOutTo.Bin);
        Grid.SetColumn(bin, 2);
        f.Children.Add(bin);
    }
}

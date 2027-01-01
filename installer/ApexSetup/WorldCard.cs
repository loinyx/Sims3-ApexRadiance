using System.Numerics;
using ApexSetup.Design;
using Microsoft.UI.Text;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Controls.Primitives;
using Microsoft.UI.Xaml.Media;

using static ApexSetup.Strings;

namespace ApexSetup;

// one world on the page; the picture is read when a card first shows it and kept from then on
public sealed partial class WorldItem(World world, MainWindow page)
{
    public readonly World World = world;
    public readonly MainWindow Page = page;
    public bool Favourite;
    public int Saves;
    Task<ImageSource?>? _picture;
    public Task<ImageSource?> Picture => _picture ??= LoadPicture();

    static readonly SemaphoreSlim Few = new(4); // (a quick scroll through the list does not open fifty files at once)
    async Task<ImageSource?> LoadPicture()
    {
        await Few.WaitAsync();
        try { return await SaveCard.ImageOf(await Task.Run(() => Worlds.Picture(World))); }
        catch (Exception) { return null; } // (not a picture Windows reads: the card draws its own)
        finally { Few.Release(); }
    }
}

// A world's card: its picture, name, where it is from and a round Play in the corner, as the saves have it. The page
// reuses a handful of cards for all worlds while it scrolls, so a card takes each world through its DataContext.
public sealed partial class WorldCard : Grid
{
    public const double Aspect = 0.56, Words = 82;
    const double PlaySize = MainWindow.PlaySize;
    static Brush B(string name) => App.Brush("Apex" + name + "Brush");

    readonly Image _image = new() { Stretch = Stretch.UniformToFill, HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center };
    readonly Grid _none = new();
    readonly LucideIcon _noneIcon = new() { Size = 34, StrokeWidth = 1.5, HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center };
    readonly TextBlock _name = new() { FontSize = TextSize.Body, FontWeight = FontWeights.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis };
    readonly TextBlock _from = new() { FontSize = TextSize.Small, LineHeight = 18, Foreground = B("Muted"), TextTrimming = TextTrimming.CharacterEllipsis };
    readonly TextBlock _saves = new() { FontSize = TextSize.Small, LineHeight = 18, Foreground = B("Muted"), TextTrimming = TextTrimming.CharacterEllipsis };
    readonly Button _star, _more, _play = new() { Padding = new Thickness(0), BorderThickness = new Thickness(0), CornerRadius = new CornerRadius(PlaySize / 2), Height = PlaySize };
    readonly LucideIcon _starIcon = new() { Kind = "star", Size = Design.Size.IconSmall, StrokeWidth = 1.75 };
    readonly Action<bool> _over;
    WorldItem? _item;

    public WorldCard()
    {
        var card = new Border { Style = (Style)Application.Current.Resources["ApexCard"], Padding = new Thickness(0), CornerRadius = new CornerRadius(Radius.Card) };
        Children.Add(card);
        var all = new Grid();
        all.RowDefinitions.Add(new RowDefinition());
        all.RowDefinitions.Add(new RowDefinition { Height = new GridLength(Words) });
        card.Child = all;

        var picture = new Grid { Background = B("Pill"), CornerRadius = new CornerRadius(Radius.Card - 1, Radius.Card - 1, 0, 0) };
        _none.Background = new LinearGradientBrush { StartPoint = new(0, 0), EndPoint = new(1, 1), GradientStops = { new() { Color = Soft(0x38), Offset = 0 }, new() { Color = Soft(0x0C), Offset = 1 } } };
        _noneIcon.Stroke = B("IconMuted");
        _noneIcon.Kind = "globe";
        _none.Children.Add(_noneIcon);
        picture.Children.Add(_none);
        picture.Children.Add(_image);
        _star = Parts.OverPicture(Parts.Icon("star", "Add to favourites"), VerticalAlignment.Top);
        _star.Content = _starIcon;
        _star.OpacityTransition = new ScalarTransition { Duration = TimeSpan.FromMilliseconds(Motion.Fast) };
        picture.Children.Add(_star);
        _more = Parts.OverPicture(Parts.Icon("ellipsis", "More options"), VerticalAlignment.Top);
        _more.Margin = new Thickness(0, Space.X2, Space.X2 + Design.Size.ControlSmall + Space.X1, 0);
        _more.OpacityTransition = new ScalarTransition { Duration = TimeSpan.FromMilliseconds(Motion.Fast) };
        _more.Click += (_, _) => { if (_item is { } i) i.Page.WorldMenu(i, Mark).ShowAt(_more, new FlyoutShowOptions { Placement = FlyoutPlacementMode.BottomEdgeAlignedRight }); };
        _more.GotFocus += (_, _) => Mark();
        _more.LostFocus += (_, _) => Mark();
        picture.Children.Add(_more);
        all.Children.Add(picture);

        // (the words end before the round Play in the corner)
        var words = new StackPanel { Spacing = 1, Padding = new Thickness(Space.X4, Space.X3, PlaySize + 24, 0), Children = { _name, _from, _saves } };
        SetRow(words, 1);
        all.Children.Add(words);
        SetRow(_play, 1);
        var (corner, over) = MainWindow.PlayCorner(_play);
        _over = over;
        all.Children.Add(corner);

        _play.Click += (_, _) => { if (_item is { } i) i.Page.PlayWorld(i.World); };
        _star.Click += (_, _) => { if (_item is { } i) { i.Page.WorldFavourite(i, !i.Favourite); Mark(); } };
        ContextRequested += (_, e) =>
        {
            if (_item is not { } i) return;
            e.Handled = true;
            var menu = i.Page.WorldMenu(i, Mark);
            if (e.TryGetPosition(this, out var at)) menu.ShowAt(this, new FlyoutShowOptions { Position = at }); else menu.ShowAt(this);
        };
        SizeChanged += (_, e) => CenterPoint = new Vector3((float)e.NewSize.Width / 2, (float)e.NewSize.Height / 2, 0);
        TranslationTransition = new Vector3Transition { Duration = TimeSpan.FromMilliseconds(Motion.Base) };
        PointerEntered += (_, _) => Over(true);
        PointerExited += (_, _) => Over(false);
        PointerCanceled += (_, _) => Over(false);
        _star.GotFocus += (_, _) => Mark();
        _star.LostFocus += (_, _) => Mark();
        DataContextChanged += (_, e) => Take(e.NewValue as WorldItem);
    }

    static Windows.UI.Color Soft(byte a) => DesignSystem.Now["Accent"] is var c ? Windows.UI.Color.FromArgb(a, c.R, c.G, c.B) : default;

    bool _isOver;
    void Over(bool on)
    {
        _isOver = on;
        Translation = on ? new Vector3(0, -4, 0) : Vector3.Zero;
        _over(on);
        Mark();
    }

    async void Take(WorldItem? item)
    {
        if (ReferenceEquals(item, _item)) return;
        _item = item;
        if (_isOver) Over(false);
        _image.Source = null;
        if (item is null) return;
        var w = item.World;
        _name.Text = w.Name;
        _from.Text = MainWindow.WorldFrom(w);
        _saves.Text = item.Saves switch { 0 => "", 1 => T("1 save"), var n => T("{0} saves", n) };
        _saves.Visibility = item.Saves == 0 ? Visibility.Collapsed : Visibility.Visible;
        AutomationProperties.SetName(this, w.Name);
        AutomationProperties.SetName(_play, T("Play {0}", w.Name));
        ToolTipService.SetToolTip(_play, T("Play {0}", w.Name));
        ToolTipService.SetToolTip(_name, w.Name);
        Mark();
        var picture = await item.Picture;
        if (ReferenceEquals(item, _item)) _image.Source = picture; // (the card may show another world by now)
    }

    // the star: always there on a favourite, on others under the pointer or with the keyboard on it
    void Mark()
    {
        var on = _item?.Favourite == true;
        _starIcon.Stroke = on ? B("Accent") : App.Brush("TextFillColorPrimaryBrush");
        _starIcon.Solid = on;
        _star.Opacity = on || _isOver || _star.FocusState == FocusState.Keyboard ? 1 : 0;
        _more.Opacity = _isOver || _more.FocusState == FocusState.Keyboard ? 1 : 0;
        Parts.Named(_star, on ? "Remove from favourites" : "Add to favourites");
    }
}

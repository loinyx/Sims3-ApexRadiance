using Microsoft.UI;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.UI.Xaml.Media.Animation;
using Microsoft.UI.Xaml.Shapes;
using Path = Microsoft.UI.Xaml.Shapes.Path;
using Windows.UI;

namespace ApexSetup;

// A drawing of Apex Radiance's in-game menu on its Report a problem page, floating over an evening lot, with the pointer
// going to Start: How reports work shows where to click without a screenshot, so it follows the launcher's language and
// theme. The menu's own greys (violet_theme.h: window #050505, sidebar #040404, card #111111, border #1F1F1F, selected
// #1D1D1D, muted #959595) are the game's, the same in both launcher themes; its accent is the launcher's, as in the game.
static class GameMenuPicture
{
    static SolidColorBrush Grey(byte v, byte a = 255) => new(Color.FromArgb(a, v, v, v));

    public static FrameworkElement Make(Func<string, string> t)
    {
        var (window, side, card, line, chosen, muted, text) = (Grey(5, 245), Grey(4), Grey(17), Grey(31), Grey(29), Grey(149), Grey(255));

        // the evening lot behind the menu: a dusk sky and two pools of lamp light
        var scene = new Grid { Height = 300, CornerRadius = new CornerRadius(Design.Radius.Card) };
        var sky = new Rectangle();
        scene.Children.Add(sky);
        sky.Fill = new LinearGradientBrush
        {
            StartPoint = new(0, 0), EndPoint = new(0.4, 1),
            GradientStops = { new() { Color = Color.FromArgb(255, 22, 30, 58), Offset = 0 }, new() { Color = Color.FromArgb(255, 58, 38, 66), Offset = 0.6 }, new() { Color = Color.FromArgb(255, 120, 66, 52), Offset = 1 } },
        };
        foreach (var (x, y, r, c) in new[] { (0.14, 0.82, 0.38, Color.FromArgb(150, 255, 190, 110)), (0.92, 0.2, 0.3, Color.FromArgb(90, 255, 214, 150)) })
            scene.Children.Add(new Rectangle { Fill = new RadialGradientBrush { Center = new(x, y), GradientOrigin = new(x, y), RadiusX = r, RadiusY = r * 1.6,
                GradientStops = { new() { Color = c, Offset = 0 }, new() { Color = Color.FromArgb(0, c.R, c.G, c.B), Offset = 1 } } } });

        // the menu's window, turned a little towards the reader
        var menu = new Grid { Width = 540, Height = 330, HorizontalAlignment = HorizontalAlignment.Right, VerticalAlignment = VerticalAlignment.Top,
            Margin = new Thickness(0, 28, 28, 0), Projection = new PlaneProjection { RotationY = -9, RotationX = 5 } };
        menu.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(196) });
        menu.ColumnDefinitions.Add(new ColumnDefinition());
        var frame = new Border { Background = window, BorderBrush = line, BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(Design.Radius.Panel) };
        Grid.SetColumnSpan(frame, 2);
        menu.Children.Add(frame);

        // the sidebar's last section, Report a problem chosen
        var bar = new StackPanel { Spacing = 2, Padding = new Thickness(10, 44, 10, 10) };
        var sideBack = new Border { Background = side, CornerRadius = new CornerRadius(Design.Radius.Panel, 0, 0, Design.Radius.Panel), Child = bar };
        menu.Children.Add(sideBack);
        foreach (var (icon, name, on) in new[] { ("gauge", t("Performance"), false), ("layers", t("Lot Streaming"), false), ("camera", t("Capture"), false), ("bug", t("Report a problem"), true), ("settings", t("Settings"), false) })
        {
            var item = new Grid { Height = 32, CornerRadius = new CornerRadius(Design.Radius.Control), Background = on ? chosen : null, Padding = new Thickness(10, 0, 8, 0) };
            var row = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 10, VerticalAlignment = VerticalAlignment.Center };
            row.Children.Add(Lucide.Icon(icon, 14, on ? Design.DesignSystem.MainBrush : muted));
            row.Children.Add(new TextBlock { Text = name, FontSize = Design.TextSize.Caption, Foreground = on ? text : muted, TextTrimming = TextTrimming.CharacterEllipsis });
            item.Children.Add(row);
            if (on) item.Children.Add(new Border { Width = 3, Height = 14, CornerRadius = new CornerRadius(1.5), Background = Design.DesignSystem.MainBrush, HorizontalAlignment = HorizontalAlignment.Left, Margin = new Thickness(-10, 0, 0, 0) });
            bar.Children.Add(item);
        }

        // the page: its title and the Save a capture card
        var page = new StackPanel { Spacing = 12, Padding = new Thickness(18, 20, 18, 0) };
        Grid.SetColumn(page, 1);
        menu.Children.Add(page);
        page.Children.Add(new TextBlock { Text = t("Report a problem"), FontSize = Design.TextSize.Lead, FontWeight = Microsoft.UI.Text.FontWeights.SemiBold, Foreground = text });
        var rows = new StackPanel();
        var head = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 8, Padding = new Thickness(14, 12, 14, 10) };
        head.Children.Add(Lucide.Icon("camera", 14, muted));
        head.Children.Add(new TextBlock { Text = t("Save a capture"), FontSize = Design.TextSize.Small, FontWeight = Microsoft.UI.Text.FontWeights.SemiBold, Foreground = text });
        rows.Children.Add(head);
        Border? start = null;
        Grid? startRow = null;
        foreach (var (name, button, main) in new[] { (t("Save a report"), t("Save"), false), (t("Record a few seconds"), t("Start"), true), (t("Capture the light at a spot"), "", false), (t("Lighting snapshot"), t("Save"), false) })
        {
            var r = new Grid { Height = 42, Padding = new Thickness(14, 0, 12, 0), BorderBrush = line, BorderThickness = new Thickness(0, 1, 0, 0) };
            r.Children.Add(new TextBlock { Text = name, FontSize = Design.TextSize.Caption, Foreground = text, VerticalAlignment = VerticalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis, Margin = new Thickness(0, 0, 76, 0) });
            if (button.Length > 0)
            {
                var b = new Border { Height = 26, MinWidth = 64, Padding = new Thickness(12, 0, 12, 0), CornerRadius = new CornerRadius(Design.Radius.Control), HorizontalAlignment = HorizontalAlignment.Right, VerticalAlignment = VerticalAlignment.Center,
                    Background = main ? Design.DesignSystem.MainBrush : chosen, BorderBrush = main ? null : line, BorderThickness = new Thickness(main ? 0 : 1),
                    Child = new TextBlock { Text = button, FontSize = Design.TextSize.Caption, Foreground = main ? (Brush)App.Brush("ApexOnAccentBrush") : text, HorizontalAlignment = HorizontalAlignment.Center, VerticalAlignment = VerticalAlignment.Center } };
                r.Children.Add(b);
                if (main) (start, startRow) = (b, r);
            }
            rows.Children.Add(r);
        }
        page.Children.Add(new Border { Background = card, BorderBrush = line, BorderThickness = new Thickness(1), CornerRadius = new CornerRadius(Design.Radius.Card), Child = rows });
        // (a soft shadow on the lot under the window, as a window over the game casts)
        var shadow = new ThemeShadow();
        shadow.Receivers.Add(sky);
        (menu.Shadow, menu.Translation) = (shadow, new System.Numerics.Vector3(0, 0, 48));
        scene.Children.Add(menu);
        // (the menu runs past the right edge: cut at the picture's own bounds)
        scene.SizeChanged += (_, e) => scene.Clip = new RectangleGeometry { Rect = new(0, 0, e.NewSize.Width, e.NewSize.Height) };

        // Start: a soft ring that breathes around it, and the pointer that comes to click it
        if (start is not null)
        {
            var host = startRow!;
            var ring = new Border { Height = 26, CornerRadius = new CornerRadius(Design.Radius.Control), BorderThickness = new Thickness(2), BorderBrush = Design.DesignSystem.MainBrush,
                HorizontalAlignment = HorizontalAlignment.Right, VerticalAlignment = VerticalAlignment.Center, IsHitTestVisible = false,
                RenderTransformOrigin = new(0.5, 0.5), RenderTransform = new ScaleTransform(), Opacity = 0.5 };
            start.SizeChanged += (_, _) => ring.Width = start.ActualWidth;
            host.Children.Add(ring);
            var pointer = new Path { Data = (Geometry)Microsoft.UI.Xaml.Markup.XamlBindingHelper.ConvertValue(typeof(Geometry), "M0,0 L0,17 L4.5,13 L7.5,20 L10.5,18.8 L7.6,12 L13,12 Z"),
                Fill = text, Stroke = Grey(0), StrokeThickness = 1, HorizontalAlignment = HorizontalAlignment.Right, VerticalAlignment = VerticalAlignment.Top,
                Margin = new Thickness(0, 30, 0, 0), IsHitTestVisible = false, RenderTransform = new TranslateTransform() }; // (its tip under the label, on the button's lower right)
            host.Children.Add(pointer);
            start.RenderTransformOrigin = new(0.5, 0.5);
            start.RenderTransform = new ScaleTransform();
            if (new Windows.UI.ViewManagement.UISettings().AnimationsEnabled) Animate(ring, pointer, start, scene);
        }
        return scene;
    }

    // one loop of 3.6 s: the pointer glides in, Start is pressed, the ring opens out and fades; still while Windows' animations are off
    static void Animate(Border ring, Path pointer, Border start, FrameworkElement owner)
    {
        var s = new Storyboard { RepeatBehavior = RepeatBehavior.Forever };
        var ease = new CubicEase { EasingMode = EasingMode.EaseOut };
        void Keys(DependencyObject target, string property, params (double At, double Value)[] keys)
        {
            var a = new DoubleAnimationUsingKeyFrames();
            foreach (var (at, v) in keys) a.KeyFrames.Add(new EasingDoubleKeyFrame { KeyTime = TimeSpan.FromSeconds(at), Value = v, EasingFunction = ease });
            Storyboard.SetTarget(a, target);
            Storyboard.SetTargetProperty(a, property);
            s.Children.Add(a);
        }
        var move = (TranslateTransform)pointer.RenderTransform;
        Keys(move, "X", (0, -150), (1.1, -150), (1.9, 0), (3.6, 0));
        Keys(move, "Y", (0, 70), (1.1, 70), (1.9, 0), (3.6, 0));
        Keys(pointer, "Opacity", (0, 0), (1.1, 1), (3.2, 1), (3.6, 0));
        var press = (ScaleTransform)start.RenderTransform;
        Keys(press, "ScaleX", (0, 1), (2.0, 1), (2.1, 0.94), (2.3, 1), (3.6, 1));
        Keys(press, "ScaleY", (0, 1), (2.0, 1), (2.1, 0.94), (2.3, 1), (3.6, 1));
        var grow = (ScaleTransform)ring.RenderTransform;
        Keys(grow, "ScaleX", (0, 1), (2.2, 1), (3.2, 1.35), (3.6, 1.35));
        Keys(grow, "ScaleY", (0, 1), (2.2, 1), (3.2, 1.6), (3.6, 1.6));
        Keys(ring, "Opacity", (0, 0), (2.2, 0.9), (3.2, 0), (3.6, 0));
        owner.Loaded += (_, _) => s.Begin();
        owner.Unloaded += (_, _) => s.Stop();
    }
}

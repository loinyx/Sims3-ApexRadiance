using Microsoft.UI;
using Microsoft.UI.Text;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Markup;
using Microsoft.UI.Xaml.Media;
using Windows.Graphics;
using static ApexSetup.Strings;

namespace ApexSetup;

// The report server's sign-in (Discord or GitHub, then its human check) in a small window of Apex Launcher, so no browser opens.
// The page is the provider's own: the strip above it names the site and says whether the connection is secure, and the launcher
// never reads what is typed there. The window closes by itself once the server says the sign-in is done (Close); a player who
// closes it first ends the wait (UserClosed). Needs the WebView2 runtime; without it Show returns false and the browser is used.
public sealed partial class SignInWindow : Window
{
    readonly string _provider, _relayHost;
    readonly TextBlock _title = new() { FontSize = Design.TextSize.Lead, FontWeight = FontWeights.SemiBold, TextTrimming = TextTrimming.CharacterEllipsis };
    readonly TextBlock _step = new() { FontSize = Design.TextSize.Caption };
    readonly Border _bar1 = Bar(), _bar2 = Bar();
    readonly Border _lead = new();
    readonly TextBlock _host = new() { FontWeight = FontWeights.SemiBold, VerticalAlignment = VerticalAlignment.Center };
    readonly TextBlock _path = new() { VerticalAlignment = VerticalAlignment.Center, TextTrimming = TextTrimming.CharacterEllipsis };
    readonly Border _secure = new() { CornerRadius = new CornerRadius(Design.Radius.Tag), Padding = new Thickness(Design.Space.X2, 2, Design.Space.X2, 2), VerticalAlignment = VerticalAlignment.Center };
    readonly FrameworkElement _lock;
    readonly WebView2 _web = new() { DefaultBackgroundColor = Colors.Transparent };
    bool _closingByCode;

    public bool UserClosed { get; private set; }

    public SignInWindow(string provider, string relayBase)
    {
        _provider = provider;
        _relayHost = Uri.TryCreate(relayBase, UriKind.Absolute, out var r) ? r.Host : "";
        Title = T("Sign in · Apex Launcher");
        ExtendsContentIntoTitleBar = true;
        _lock = Lucide.Icon("lock", Design.Size.IconSmall, App.Brush("ApexSuccessBrush"), 2);

        var root = new Grid { Background = App.Brush("ApexCardBrush"), RequestedTheme = App.Light ? ElementTheme.Light : ElementTheme.Dark };
        foreach (var h in new[] { new GridLength(32), GridLength.Auto, GridLength.Auto, new GridLength(1, GridUnitType.Star) }) root.RowDefinitions.Add(new RowDefinition { Height = h });

        // the title bar: the launcher's mark and the window's name; the system draws its close button
        var drag = new Grid { Padding = new Thickness(Design.Space.X4, 0, 140, 0), BorderThickness = new Thickness(0, 0, 0, 1), BorderBrush = App.Brush("ApexHairlineBrush") };
        var titleRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X3, VerticalAlignment = VerticalAlignment.Center };
        titleRow.Children.Add(new Border { Width = Design.Size.IconSmall, Height = Design.Size.IconSmall, CornerRadius = new CornerRadius(Design.Radius.Tag), Background = Design.DesignSystem.MainBrush });
        titleRow.Children.Add(new TextBlock { Text = Title, FontSize = Design.TextSize.Caption, VerticalAlignment = VerticalAlignment.Center });
        drag.Children.Add(titleRow);
        root.Children.Add(drag);
        SetTitleBar(drag);

        // the step: the provider's mark (or the shield for the check), what it is, and two bars
        var head = new Grid { Padding = new Thickness(Design.Space.CardPad, Design.Space.X4, Design.Space.CardPad, Design.Space.X3), ColumnSpacing = Design.Space.X3 };
        foreach (var w in new[] { GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto }) head.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
        head.Children.Add(_lead);
        var words = new StackPanel { VerticalAlignment = VerticalAlignment.Center, Spacing = Design.Space.TitleToSub / 2 };
        _step.Foreground = App.Brush("ApexMutedBrush");
        words.Children.Add(_title);
        words.Children.Add(_step);
        Grid.SetColumn(words, 1);
        head.Children.Add(words);
        var bars = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X1, VerticalAlignment = VerticalAlignment.Center, Children = { _bar1, _bar2 } };
        Grid.SetColumn(bars, 2);
        head.Children.Add(bars);
        Grid.SetRow(head, 1);
        root.Children.Add(head);

        // where the page is: the site in bold, its path, and Secure for an https page
        var addr = new Grid { Height = Design.Size.ControlSmall, Padding = new Thickness(Design.Space.X3, 0, Design.Space.X2, 0), ColumnSpacing = Design.Space.X2 };
        var addrBack = new Border { Margin = new Thickness(Design.Space.CardPad, 0, Design.Space.CardPad, 0), CornerRadius = new CornerRadius(Design.Radius.Control), Background = App.Brush("ApexPillBrush"), Child = addr };
        foreach (var w in new[] { GridLength.Auto, GridLength.Auto, new GridLength(1, GridUnitType.Star), GridLength.Auto }) addr.ColumnDefinitions.Add(new ColumnDefinition { Width = w });
        _lock.VerticalAlignment = VerticalAlignment.Center;
        addr.Children.Add(_lock);
        (_host.FontSize, _path.FontSize) = (Design.TextSize.Small, Design.TextSize.Small);
        _path.Foreground = App.Brush("ApexMutedBrush");
        Grid.SetColumn(_host, 1);
        Grid.SetColumn(_path, 2);
        Grid.SetColumn(_secure, 3);
        addr.Children.Add(_host);
        addr.Children.Add(_path);
        _secure.Background = App.Brush("ApexSuccessSoftBrush");
        _secure.Child = new TextBlock { Text = T("Secure"), FontSize = Design.TextSize.Micro, FontWeight = FontWeights.SemiBold, Foreground = App.Brush("ApexSuccessBrush") };
        addr.Children.Add(_secure);
        Grid.SetRow(addrBack, 2);
        root.Children.Add(addrBack);

        // the page, from edge to edge between two hairlines, and under it the one line on the password (a web page draws over any
        // rounded corner: in a rounded frame it showed square corners and a frame that looked cut at the bottom)
        var page = new Grid { Margin = new Thickness(0, Design.Space.X4, 0, 0) };
        page.RowDefinitions.Add(new RowDefinition());
        page.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
        page.Children.Add(new Border { BorderThickness = new Thickness(0, 1, 0, 1), BorderBrush = App.Brush("ApexHairlineBrush"), Child = _web });
        var note = new StackPanel { Orientation = Orientation.Horizontal, Spacing = Design.Space.X2, HorizontalAlignment = HorizontalAlignment.Center, Padding = new Thickness(0, Design.Space.X3, 0, Design.Space.X3) };
        note.Children.Add(Lucide.Icon("info", Design.Size.IconSmall, App.Brush("ApexMutedBrush")));
        note.Children.Add(new TextBlock { Text = T("Apex Launcher never sees your password"), FontSize = Design.TextSize.Caption, Foreground = App.Brush("ApexMutedBrush") });
        Grid.SetRow(note, 1);
        page.Children.Add(note);
        Grid.SetRow(page, 3);
        root.Children.Add(page);
        Content = root;

        if (AppWindow.TitleBar is { } bar)
        {
            var fg = App.Light ? Colors.Black : Colors.White;
            (bar.ButtonForegroundColor, bar.ButtonHoverForegroundColor, bar.ButtonPressedForegroundColor) = (fg, fg, fg);
            (bar.ButtonBackgroundColor, bar.ButtonInactiveBackgroundColor) = (Colors.Transparent, Colors.Transparent);
        }
        if (AppWindow.Presenter is OverlappedPresenter p) (p.IsMinimizable, p.IsMaximizable) = (false, false);
        _web.NavigationStarting += (_, e) => { if (Uri.TryCreate(e.Uri, UriKind.Absolute, out var u)) Where(u); };
        Closed += (_, _) => { if (!_closingByCode) UserClosed = true; };
        Where(null);
    }

    static Border Bar() => new() { Width = Design.Space.X5, Height = Design.Space.X1, CornerRadius = new CornerRadius(Design.Space.X1 / 2) };

    // the step follows the page: the report server's own page (its human check) comes first, then the provider's sign-in
    void Where(Uri? u)
    {
        var host = u?.Host ?? "";
        var check = host.Length == 0 || host.Equals(_relayHost, StringComparison.OrdinalIgnoreCase);
        var name = _provider == "github" ? "GitHub" : "Discord";
        _title.Text = check ? T("One quick check") : T("Sign in with {0}", name);
        _step.Text = check ? T("Step 1 of 2") : T("Step 2 of 2");
        _lead.Child = check ? Design.IconTile.Of("shield-check", 32) : Brand.Tile(_provider, 32);
        _bar1.Background = Design.DesignSystem.MainBrush;
        _bar2.Background = check ? App.Brush("ApexPillBrush") : Design.DesignSystem.MainBrush;
        _host.Text = host;
        _path.Text = u is null ? "" : u.AbsolutePath.TrimEnd('/');
        var secure = u?.Scheme == Uri.UriSchemeHttps;
        _secure.Visibility = _lock.Visibility = secure ? Visibility.Visible : Visibility.Collapsed;
        Fit(check);
    }

    // the check is one small widget: a short window around it; the provider's page gets the full height. The middle stays put.
    double _scale = 1;
    bool? _short;
    void Fit(bool check)
    {
        if (_short == check) return;
        _short = check;
        var (pos, size) = (AppWindow.Position, AppWindow.Size);
        var h = (int)((check ? ShortHeight : TallHeight) * _scale);
        AppWindow.MoveAndResize(new RectInt32(pos.X, pos.Y + (size.Height - h) / 2, size.Width, h));
    }
    const int Wide = 520, TallHeight = 640, ShortHeight = 400;

    // opens the window over the launcher and loads the page; false when WebView2 cannot start
    public async Task<bool> Show(Window owner, Uri page)
    {
        var scale = _scale = owner.Content.XamlRoot?.RasterizationScale ?? 1.0;
        _short = page.Host.Equals(_relayHost, StringComparison.OrdinalIgnoreCase); // (opens at the first step's size: no jump)
        var size = new SizeInt32((int)(Wide * scale), (int)((_short == true ? ShortHeight : TallHeight) * scale));
        var o = owner.AppWindow;
        AppWindow.MoveAndResize(new RectInt32(o.Position.X + (o.Size.Width - size.Width) / 2, o.Position.Y + (o.Size.Height - size.Height) / 2, size.Width, size.Height));
        Activate();
        try
        {
            await _web.EnsureCoreWebView2Async();
            _web.CoreWebView2.Profile.PreferredColorScheme = App.Light ? Microsoft.Web.WebView2.Core.CoreWebView2PreferredColorScheme.Light : Microsoft.Web.WebView2.Core.CoreWebView2PreferredColorScheme.Dark;
            await _web.CoreWebView2.AddScriptToExecuteOnDocumentCreatedAsync(RelayPages(_relayHost));
        }
        catch (Exception e) { App.Log(e); CloseByCode(); return false; } // (runtime missing or broken)
        // (a link that opens a new window, such as a privacy page, goes to the browser instead of a window with no address)
        _web.CoreWebView2.NewWindowRequested += (_, e) =>
        {
            e.Handled = true;
            if (Uri.TryCreate(e.Uri, UriKind.Absolute, out var u) && u.Scheme == Uri.UriSchemeHttps)
                System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(u.AbsoluteUri) { UseShellExecute = true })?.Dispose();
        };
        Where(page);
        _web.Source = page;
        return true;
    }

    // The report server's own pages, in the launcher's colours (both need the WebView2 window's own script):
    //  - its sign-in page (the /login form: its notice, the Cloudflare check and "I agree, continue") shows only the check
    //    and goes on by itself once the check has passed: the player already read and agreed to that notice in the
    //    launcher's dialog;
    //  - its check before sending (/v1/captcha) shows only the check, on the dialog's own background: the dialog says what
    //    it is, and the page posts its token to the launcher as before.
    // The check itself stays; nothing else on those pages or any other site is touched. An unknown page shape stays as it is.
    public static string RelayPages(string relayHost)
    {
        string Hex(string key) => App.Brush(key) is SolidColorBrush b ? $"#{b.Color.R:X2}{b.Color.G:X2}{b.Color.B:X2}" : "#808080";
        static string Js(string v) => "\"" + System.Text.Encodings.Web.JavaScriptEncoder.Default.Encode(v) + "\""; // (a JavaScript string literal)
        var text = Js(T("Checking that you're human"));
        return """
            (() => {
              if (location.hostname !== HOST) return;
              if (location.pathname === '/v1/captcha') {
                document.addEventListener('DOMContentLoaded', () => {
                  if (!document.querySelector('.cf-turnstile')) return;
                  const css = document.createElement('style');
                  css.textContent = `html,body{margin:0;height:100%;background:BG}
                    body{max-width:none!important;margin:0!important;padding:0!important;display:grid;place-items:center}
                    body>h2,#s,#t{display:none!important}`;
                  document.head.appendChild(css);
                });
                return;
              }
              if (location.pathname !== '/login') return;
              document.addEventListener('DOMContentLoaded', () => {
                const form = document.querySelector('form[action="/login"]');
                if (!form || !form.querySelector('.cf-turnstile')) return;
                const css = document.createElement('style');
                css.textContent = `html,body{margin:0;height:100%;background:BG;color:MUTED;font:13px 'Segoe UI Variable','Segoe UI',sans-serif}
                  body{max-width:none!important;margin:0!important;padding:0!important;display:grid;place-items:center}
                  body>h2,body>p,form>p{display:none!important}
                  form{display:grid;justify-items:center;gap:18px}
                  .apex-wait{display:flex;gap:10px;align-items:center}
                  .apex-spin{width:14px;height:14px;border-radius:50%;border:2px solid PILL;border-top-color:ACCENT;animation:apexspin 1s linear infinite}
                  @keyframes apexspin{to{transform:rotate(360deg)}}
                  @media (prefers-reduced-motion:reduce){.apex-spin{animation:none}}`;
                document.head.appendChild(css);
                const wait = document.createElement('div');
                wait.className = 'apex-wait';
                wait.innerHTML = '<span class="apex-spin"></span><span></span>';
                wait.lastChild.textContent = TEXT;
                form.appendChild(wait);
                let sent = false;
                const tick = setInterval(() => {
                  const r = form.querySelector('input[name="cf-turnstile-response"]');
                  if (!sent && r && r.value) { sent = true; clearInterval(tick); form.submit(); }
                }, 300);
              });
            })();
            """
            .Replace("BG", Hex("ApexCardBrush")).Replace("MUTED", Hex("ApexMutedBrush")).Replace("PILL", Hex("ApexPillBrush")).Replace("ACCENT", Hex("ApexAccentBrush"))
            .Replace("HOST", Js(relayHost)).Replace("TEXT", text); // (the translated text last: it is never searched again)
    }

    public void CloseByCode()
    {
        _closingByCode = true;
        try { _web.Close(); } catch (Exception) { }
        try { Close(); } catch (Exception) { }
    }
}

// The marks of the two sign-in providers on their own colour, the size of an icon tile
public static class Brand
{
    const string Discord = "M20.317 4.37a19.791 19.791 0 0 0-4.885-1.515.074.074 0 0 0-.079.037c-.21.375-.444.864-.608 1.25a18.27 18.27 0 0 0-5.487 0 12.64 12.64 0 0 0-.617-1.25.077.077 0 0 0-.079-.037A19.736 19.736 0 0 0 3.677 4.37a.07.07 0 0 0-.032.027C.533 9.046-.32 13.58.099 18.057a.082.082 0 0 0 .031.057 19.9 19.9 0 0 0 5.993 3.03.078.078 0 0 0 .084-.028 14.09 14.09 0 0 0 1.226-1.994.076.076 0 0 0-.041-.106 13.107 13.107 0 0 1-1.872-.892.077.077 0 0 1-.008-.128 10.2 10.2 0 0 0 .372-.292.074.074 0 0 1 .077-.01c3.928 1.793 8.18 1.793 12.062 0a.074.074 0 0 1 .078.01c.12.098.246.198.373.292a.077.077 0 0 1-.006.127 12.299 12.299 0 0 1-1.873.892.077.077 0 0 0-.041.107c.36.698.772 1.362 1.225 1.993a.076.076 0 0 0 .084.028 19.839 19.839 0 0 0 6.002-3.03.077.077 0 0 0 .032-.054c.5-5.177-.838-9.674-3.549-13.66a.061.061 0 0 0-.031-.03zM8.02 15.33c-1.183 0-2.157-1.085-2.157-2.419 0-1.333.956-2.419 2.157-2.419 1.21 0 2.176 1.096 2.157 2.42 0 1.333-.956 2.418-2.157 2.418zm7.975 0c-1.183 0-2.157-1.085-2.157-2.419 0-1.333.955-2.419 2.157-2.419 1.21 0 2.176 1.096 2.157 2.42 0 1.333-.946 2.418-2.157 2.418z";
    const string GitHub = "M8 0C3.58 0 0 3.58 0 8c0 3.54 2.29 6.53 5.47 7.59.4.07.55-.17.55-.38 0-.19-.01-.82-.01-1.49-2.01.37-2.53-.49-2.69-.94-.09-.23-.48-.94-.82-1.13-.28-.15-.68-.52-.01-.53.63-.01 1.08.58 1.23.82.72 1.21 1.87.87 2.33.66.07-.52.28-.87.51-1.07-1.78-.2-3.64-.89-3.64-3.95 0-.87.31-1.59.82-2.15-.08-.2-.36-1.02.08-2.12 0 0 .67-.21 2.2.82.64-.18 1.32-.27 2-.27.68 0 1.36.09 2 .27 1.53-1.04 2.2-.82 2.2-.82.44 1.1.16 1.92.08 2.12.51.56.82 1.27.82 2.15 0 3.07-1.87 3.75-3.65 3.95.29.25.54.73.54 1.48 0 1.07-.01 1.93-.01 2.2 0 .21.15.46.55.38A8.013 8.013 0 0 0 16 8c0-4.42-3.58-8-8-8z";

    public static Border Tile(string provider, double size = Design.Size.Tile)
    {
        var gh = provider == "github";
        var box = gh ? 16 : 24;
        var mark = new Microsoft.UI.Xaml.Shapes.Path
        {
            Data = (Geometry)XamlBindingHelper.ConvertValue(typeof(Geometry), (gh ? "F1 " : "") + (gh ? GitHub : Discord)),
            Fill = new SolidColorBrush(gh ? (App.Light ? Colors.White : Windows.UI.Color.FromArgb(255, 0x17, 0x17, 0x17)) : Colors.White),
            Width = box, Height = box,
        };
        var canvas = new Canvas { Width = box, Height = box, Children = { mark } };
        var back = gh ? (App.Light ? Windows.UI.Color.FromArgb(255, 0x1A, 0x1A, 0x1A) : Windows.UI.Color.FromArgb(255, 0xF2, 0xF2, 0xF2)) : Windows.UI.Color.FromArgb(255, 0x58, 0x65, 0xF2);
        return new Border
        {
            Width = size, Height = size, CornerRadius = new CornerRadius(size / 4), Background = new SolidColorBrush(back), VerticalAlignment = VerticalAlignment.Center,
            Child = new Viewbox { Width = size * 0.55, Height = size * 0.55, Child = canvas },
        };
    }
}

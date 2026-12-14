using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using static ApexSetup.Strings;

namespace ApexSetup;

// The beta channel's two dialogs: the invitation, asked once, and what each installed beta brought.
public sealed partial class MainWindow
{
    async Task BetaInviteAsync()
    {
        if (_settings.BetaAsked || _settings.ApexBeta || _dialog is not null || _busy || UpgradeRun.Visibility == Visibility.Visible) return;
        var body = new StackPanel { Spacing = 16, Width = Design.Dialogs.Small };
        body.Children.Add(new Image { Source = new Microsoft.UI.Xaml.Media.Imaging.BitmapImage(new Uri("ms-appx:///Assets/apex_logo.png")), Width = 64, Height = 64, HorizontalAlignment = HorizontalAlignment.Center });
        body.Children.Add(new TextBlock { Text = T("You get new Apex Radiance features before everyone else. They may have bugs."), TextWrapping = TextWrapping.Wrap, TextAlignment = TextAlignment.Center });
        var d = new ContentDialog
        {
            Tag = "flask-conical", Title = T("Try the beta versions?"), Content = body,
            PrimaryButtonText = T("Get the betas"), CloseButtonText = T("Stay on stable"), DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot,
        };
        // (answered only by a button: Esc, or another dialog taking its place, asks again next time)
        var stable = false;
        d.CloseButtonClick += (_, _) => stable = true;
        var answer = await ShowDialog(d);
        if (answer != ContentDialogResult.Primary && !stable) return;
        _settings.BetaAsked = true;
        _settings.ApexBeta = answer == ContentDialogResult.Primary;
        _settings.Save();
        if (_settings.ApexBeta) await LoadReleasesAsync();
    }

    // Shown once for each beta installed, and closed only by one of its buttons (not by Esc).
    async Task BetaNewsAsync()
    {
        try
        {
            if (_game is not { } g || _dialog is not null || UpgradeRun.Visibility == Visibility.Visible || Scan.Run(g).ApexVersion is not { } v || !Releases.IsBeta(v) || v == _settings.BetaNewsSeen) return;
            // (without its notes nothing is shown or marked seen: the next start asks again)
            var r = _latest.GetValueOrDefault(Releases.Apex) is { } known && known.Version == v ? known
                : (await Releases.RecentAsync(Releases.Apex, experimental: true)).FirstOrDefault(x => x.Version == v);
            if (r?.Body is not { Length: > 0 } notes) return;
            var lines = new StackPanel { Spacing = 8 };
            foreach (var l in NotesLines(notes, v)) lines.Children.Add(l);
            var d = new ContentDialog
            {
                Tag = "flask-conical", Title = "Apex Radiance " + v,
                Content = new ScrollViewer { Content = new StackPanel { Width = Design.Dialogs.Medium, Children = { lines } }, MaxHeight = 360 },
                PrimaryButtonText = T("Got it"), SecondaryButtonText = T("Report a problem"), DefaultButton = ContentDialogButton.Primary, XamlRoot = Content.XamlRoot,
            };
            d.Closing += (_, e) => { if (e.Result == ContentDialogResult.None && !_replacingDialog) e.Cancel = true; };
            var answer = await ShowDialog(d);
            if (answer == ContentDialogResult.None) return; // (replaced by another dialog: shown again next time)
            _settings.BetaNewsSeen = v;
            _settings.Save();
            if (answer == ContentDialogResult.Secondary) await SendLogsDialog();
        }
        catch (Exception e) { App.Log(e); } // (a notice that cannot be shown must not fail an install or the start)
    }
}

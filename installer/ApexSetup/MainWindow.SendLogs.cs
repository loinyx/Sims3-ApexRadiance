using System.Diagnostics;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using static ApexSetup.Strings;

namespace ApexSetup;

// Health > Send logs: all logs of the game, Sims 3 Modernization, Apex Radiance and Sims3SettingsSetter in one zip (SendLogs), the
// list shown as information, then a prefilled GitHub issue in the browser and the zip selected in Explorer.
public sealed partial class MainWindow
{
    async Task SendLogsDialog()
    {
        if (_game is not { } g) return;
        var (docs, bin) = (Docs, g.Bin);
        var items = await Task.Run(() => SendLogs.Collect(bin, docs, App.LogPath));
        var (kept, dropped) = SendLogs.Fit(items);
        var body = new StackPanel { Spacing = 10, MinWidth = 420 };
        body.Children.Add(Muted(T("These logs are zipped without a user name or PC name. Saves and mods are never included.")));
        var list = new StackPanel { Spacing = 2 };
        foreach (var i in kept) list.Children.Add(Muted($"{i.Name}  ({Math.Max(1, i.Size / 1024)} KB)"));
        if (kept.Count == 0) list.Children.Add(Muted(T("No logs found.")));
        body.Children.Add(new ScrollViewer { MaxHeight = 220, Content = list });
        if (dropped.Count > 0) body.Children.Add(Muted(T("{0} older files are left out to stay under 24 MB.", dropped.Count)));
        body.Children.Add(Muted(T("Where do you want to report it?")));
        var apex = new RadioButton { Content = "Apex Radiance", GroupName = "sendlogs", IsChecked = true };
        var mod = new RadioButton { Content = "Sims 3 Modernization", GroupName = "sendlogs" };
        body.Children.Add(apex);
        body.Children.Add(mod);
        body.Children.Add(Muted(T("Your browser opens a new GitHub issue. Sign in there and drag the zip into it.")));
        var d = new ContentDialog { Tag = "send", Title = T("Send logs"), Content = body, PrimaryButtonText = T("Send logs"), CloseButtonText = T("Cancel"), DefaultButton = ContentDialogButton.Primary };
        if (await ShowDialog(d) != ContentDialogResult.Primary) return;
        try
        {
            var repo = mod.IsChecked == true ? Releases.Modernization : Releases.Apex;
            var gpu = await Task.Run(() => Gpu.Vulkan().Card);
            var info = $"Apex Radiance: {_state?.ApexVersion ?? "not installed"}\nApex Launcher: {App.Version}\nSims 3 Modernization: {(Known(Components.Modernization) is { Length: > 0 } m ? m : "not installed")}\nWindows: {Environment.OSVersion.Version}\nGPU: {gpu ?? "unknown"}";
            var zip = await Task.Run(() => SendLogs.Zip(Path.Combine(docs, "ApexReports"), kept, dropped, info));
            var text = SendLogs.Scrub($"{info}\n\n## What happened?\n\n\n\nDrag the {Path.GetFileName(zip)} file from the Explorer window that just opened into this box.\n");
            Process.Start(new ProcessStartInfo("explorer.exe", $"/select,\"{zip}\"") { UseShellExecute = true });
            Process.Start(new ProcessStartInfo(SendLogs.IssueUrl(repo, "Problem report", text, "bug")) { UseShellExecute = true })?.Dispose();
        }
        catch (Exception e) { App.Log(e); }
    }
}

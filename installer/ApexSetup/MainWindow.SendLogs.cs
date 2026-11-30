using System.Diagnostics;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using static ApexSetup.Strings;

namespace ApexSetup;

// Health > Send logs: all logs of the game, Sims 3 Modernization, Apex Radiance and Sims3SettingsSetter in one zip (SendLogs), the
// list shown as information, then the zip is uploaded to the relay (RelayClient) after a Discord or GitHub login. When that fails
// the zip stays in ApexReports and the prefilled GitHub issue page opens as before (SendLogsFallback).
public sealed partial class MainWindow
{
    internal Task<ContentDialogResult> ShowDialogFor(ContentDialog d) => ShowDialog(d);
    static readonly HttpClient RelayHttp = new() { Timeout = TimeSpan.FromMinutes(5) };
    RelayClient Relay => new(RelayHttp, _settings.RelayUrl.Length > 0 ? _settings.RelayUrl : RelayClient.DefaultBaseUrl);

    static void OpenShell(string what, string? args) => Process.Start(new ProcessStartInfo(what, args ?? "") { UseShellExecute = true })?.Dispose();

    async Task Notice(string title, string text, string? link = null)
    {
        var body = new StackPanel { Spacing = 8, MinWidth = 380 };
        body.Children.Add(new TextBlock { Text = text, TextWrapping = TextWrapping.Wrap, IsTextSelectionEnabled = true });
        if (link is { Length: > 0 } && Uri.TryCreate(link, UriKind.Absolute, out var u) && u.Scheme == "https") body.Children.Add(new HyperlinkButton { Content = link, NavigateUri = u });
        await ShowDialog(new ContentDialog { Tag = "send", Title = title, Content = body, CloseButtonText = T("Close") });
    }

    async Task SendLogsDialog()
    {
        if (_game is not { } g) return;
        var (docs, bin) = (Docs, g.Bin);
        var items = await Task.Run(() => SendLogs.Collect(bin, docs, App.LogPath));
        var (kept, dropped) = SendLogs.Fit(items);
        var session = RelaySessionStore.Load();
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
        var discord = new RadioButton { Content = "Discord", GroupName = "sendlogs-login", IsChecked = true };
        var github = new RadioButton { Content = "GitHub", GroupName = "sendlogs-login" };
        var signOut = new HyperlinkButton { Content = T("Sign out") };
        var login = new StackPanel { Spacing = 4 };
        void Account()
        {
            login.Children.Clear();
            if (session is null) { login.Children.Add(Muted(T("Sign in to send. Choose how:"))); login.Children.Add(discord); login.Children.Add(github); }
            else { login.Children.Add(Muted(T("Signed in as {0} ({1})", session.User.Name, session.User.Provider == "github" ? "GitHub" : "Discord"))); login.Children.Add(signOut); }
        }
        signOut.Click += async (_, _) =>
        {
            if (session is { } s) { await Relay.SignOut(s.Token); RelaySessionStore.Clear(); session = null; Account(); } // (a failed DELETE still forgets the token here)
        };
        Account();
        body.Children.Add(login);
        body.Children.Add(Muted(T("Your logs go to the Apex Radiance / Sims 3 Modernization developers and are kept for 30 days.")));
        var d = new ContentDialog { Tag = "send", Title = T("Send logs"), Content = body, PrimaryButtonText = T("Send logs"), CloseButtonText = T("Cancel"), DefaultButton = ContentDialogButton.Primary };
        if (await ShowDialog(d) != ContentDialogResult.Primary) return;

        var repo = mod.IsChecked == true ? Releases.Modernization : Releases.Apex;
        var target = mod.IsChecked == true ? "modernization" : "apex";
        string? zip = null, info = null;
        try
        {
            var gpu = await Task.Run(() => Gpu.Vulkan().Card);
            info = $"Apex Radiance: {_state?.ApexVersion ?? "not installed"}\nApex Launcher: {App.Version}\nSims 3 Modernization: {(Known(Components.Modernization) is { Length: > 0 } m ? m : "not installed")}\nWindows: {Environment.OSVersion.Version}\nGPU: {gpu ?? "unknown"}";
            zip = await Task.Run(() => SendLogs.Zip(Path.Combine(docs, "ApexReports"), kept, dropped, info));
            var why = await Upload(session, github.IsChecked == true ? "github" : "discord", target, SendLogs.Scrub(info), zip);
            if (why is null) return;
            await Failed(repo, zip, info, why);
        }
        catch (Exception e)
        {
            App.Log(e);
            if (zip is not null && info is not null) await Failed(repo, zip, info, T("Something went wrong. The report was saved on this PC."));
        }
    }

    // null = sent and shown; else the message for the failure
    async Task<string?> Upload(RelaySession? session, string provider, string target, string info, string zip)
    {
        var relay = Relay;
        string Msg<TR>(RelayResult<TR> r) => T(RelayText.For(r.Error), r.RetryAfterS);
        if (session is null)
        {
            var start = await relay.Start(provider);
            if (!start.Ok) return Msg(start);
            OpenShell(start.Value!.LoginUrl, null);
            using var cts = new CancellationTokenSource(TimeSpan.FromMinutes(5));
            var wait = new ContentDialog { Tag = "send", Title = T("Sign in"), Content = Muted(T("Finish signing in in your browser. This window continues by itself.")), CloseButtonText = T("Cancel") };
            var shown = ShowDialog(wait);
            _ = shown.ContinueWith(_ => cts.Cancel());
            var r = await relay.WaitLogin(start.Value, cts.Token);
            wait.Hide();
            if (!r.Ok) return Msg(r);
            session = r.Value!;
            RelaySessionStore.Save(session);
        }
        var sent = await Captcha.Send(relay, new WebViewCaptcha(this, relay.BaseUrl), session.Token, target, "Problem report", info + "\n", zip);
        if (sent.Error == RelayError.LoginExpired) RelaySessionStore.Clear();
        if (!sent.Ok) return Msg(sent);
        var done = sent.Value!;
        await Notice(done.Duplicate ? T("Already reported") : T("Report sent"), done.Duplicate ? T("This report was already sent. Report {0} is the existing one.", done.ReportId) : T("Report {0} was sent. Thank you.", done.ReportId), done.IssueUrl);
        return null;
    }

    async Task Failed(string repo, string zip, string info, string why)
    {
        var body = new StackPanel { Spacing = 8, MinWidth = 380 };
        body.Children.Add(new TextBlock { Text = why, TextWrapping = TextWrapping.Wrap });
        body.Children.Add(Muted(T("Your report was saved as {0}. You can send it on GitHub instead: your browser opens a new issue, drag the zip into it.", zip)));
        var d = new ContentDialog { Tag = "send", Title = T("Could not send"), Content = body, PrimaryButtonText = T("Open GitHub issue"), CloseButtonText = T("Close") };
        if (await ShowDialog(d) == ContentDialogResult.Primary) SendLogsFallback.Run(repo, zip, info, OpenShell);
    }
}

// The human check in a small dialog with WebView2 (the Windows 11 runtime); no runtime = Unavailable, and Send logs falls back to the GitHub issue.
sealed class WebViewCaptcha(MainWindow owner, string relayBase) : ICaptcha
{
    public async Task<CaptchaOutcome> Solve(string pageUrl, bool retry, CancellationToken ct)
    {
        var wv = new Microsoft.UI.Xaml.Controls.WebView2 { Width = 420, Height = 360 };
        try { await wv.EnsureCoreWebView2Async(); }
        catch (Exception e) { App.Log(e); return new(null, true); } // (runtime missing or broken)
        var tcs = new TaskCompletionSource<string?>();
        wv.WebMessageReceived += (_, e) =>
        {
            if (!Captcha.SameOrigin(relayBase, e.Source)) return;
            string? msg; try { msg = e.TryGetWebMessageAsString(); } catch (Exception) { msg = e.WebMessageAsJson; }
            if (Captcha.TokenFrom(msg) is { } t) tcs.TrySetResult(t);
        };
        wv.Source = new Uri(pageUrl);
        var body = new StackPanel { Spacing = 8 };
        if (retry) body.Children.Add(new TextBlock { Text = T(RelayText.For(RelayError.CaptchaFailed)), TextWrapping = TextWrapping.Wrap });
        body.Children.Add(wv);
        var d = new ContentDialog { Tag = "send", Title = T("Quick check"), Content = body, CloseButtonText = T("Cancel") };
        var shown = owner.ShowDialogFor(d);
        _ = shown.ContinueWith(_ => tcs.TrySetResult(null));
        using var _r = ct.Register(() => tcs.TrySetResult(null));
        var token = await tcs.Task;
        d.Hide();
        try { wv.Close(); } catch (Exception) { }
        return new(token);
    }
}

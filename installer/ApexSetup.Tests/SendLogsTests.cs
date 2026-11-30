using ApexSetup;

// "Send logs": the scrub, the size cap and the URL cap.
static class SendLogsTests
{
    public static void Run(Action<bool, string> check)
    {
        var s = SendLogs.Scrub(@"C:\Users\jane\Documents\a.log jane on JANE-PC /c:/users/jane/x", @"C:\Users\jane", "jane", "JANE-PC");
        check(!s.Contains("jane", StringComparison.OrdinalIgnoreCase) && s.Contains("<USER>") && s.Contains("<PC>"), "send logs: user name, profile path and PC name are scrubbed: " + s);
        var items = Enumerable.Range(0, 5).Select(i => new SendLogs.Item("p" + i, "f" + i, 10L * 1024 * 1024, DateTime.Now.AddMinutes(-i))).ToList();
        var (kept, dropped) = SendLogs.Fit(items);
        check(kept.Count == 4 && dropped.Count == 1 && dropped[0].Name == "f4", "send logs: the oldest file is dropped over 24 MB (each file counts at most its last 6 MB)");
        var url = SendLogs.IssueUrl("o/r", "title", new string('x', 20000) + "é &?", "bug");
        check(url.Length <= SendLogs.UrlCap && url.StartsWith("https://github.com/o/r/issues/new?title=title&body=") && url.EndsWith("&labels=bug"), $"send logs: URL capped ({url.Length})");
    }
}

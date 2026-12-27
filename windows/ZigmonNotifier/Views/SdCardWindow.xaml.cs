using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net.Http;
using System.Security.Cryptography;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Threading;
using ZigmonNotifier.Core.SdCard;
using ZigmonNotifier.SdCard;

namespace ZigmonNotifier.Views;

/// <summary>
/// (Pi) The Raspberry Pi SD card writer (CLAUDE.md "Disk writer"). A card can be chosen only when it appeared while this
/// window was open and passes every DiskGuard rule; the write itself is the elevated helper's (SdHelper), which checks
/// them all again on its own. The gateway's first-start settings go only onto the card, never anywhere else.
/// </summary>
public partial class SdCardWindow : Window
{
    private readonly AppController _app;
    private readonly WindowsDisks _disks = new();
    private readonly HashSet<int>? _before;   // null: the first look failed (DiskGuard.NewSince offers nothing then)
    private readonly DispatcherTimer _poll = new() { Interval = TimeSpan.FromSeconds(1) };
    private DiskInfo? _chosen;
    private PiImageInfo? _zigmonImage;
    private string? _file;
    private bool _busy;
    private CancellationTokenSource? _cts;
    private string _cardsShown = "";
    private readonly bool _baselineFailed;

    internal SdCardWindow(AppController app)
    {
        InitializeComponent();
        Menus.ForWindow(this);
        Ui.ApplyIcon(this);
        _app = app;
        SourceInitialized += (_, _) => Native.DarkTitleBar(this);
        // what is there now never qualifies; (1.12.0) and if Windows could not list the disks just now, nothing is ever
        // offered in this window (an empty first list would make every disk look new)
        try { _before = new HashSet<int>(_disks.List().Select(d => d.Number)); }
        catch (Exception e) when (e is Win32Exception || e is IOException || e is UnauthorizedAccessException) { _before = null; _baselineFailed = true; }
        _poll.Tick += (_, _) => RefreshCards();
        _poll.Start();
        Closed += (_, _) => { _poll.Stop(); _cts?.Cancel(); WifiPw.Clear(); AdminPw.Clear(); };
        Loaded += async (_, _) => await AskZigmon();
        RefreshCards();
        Update();
    }

    private IReadOnlyList<DiskInfo> SafeList()
    {
        try { return _disks.List(); }
        catch (Exception e) when (e is Win32Exception || e is IOException || e is UnauthorizedAccessException) { return Array.Empty<DiskInfo>(); }
    }
    private IReadOnlyCollection<int> NewDisks() =>
        DiskGuard.NewSince(_before, SafeList());

    private async Task AskZigmon()
    {
        var (info, why) = await _app.PiImageAsync(CancellationToken.None);
        _zigmonImage = info;
        FromZigmonWords.Text = info is null
            ? "The newest image ZIGMon names - not available: " + why
            : "The newest image ZIGMon names: gateway " + info.Version + (info.Size is long s ? " (" + (s / 1e9).ToString("0.0") + " GB download)" : "");
        FromZigmon.IsEnabled = info is not null;
        if (info is null && FromZigmon.IsChecked == true) FromFile.IsChecked = true;
        Update();
    }

    private void RefreshCards()
    {
        if (_busy) return;
        var fresh = NewDisks();
        var all = SafeList().Where(d => fresh.Contains(d.Number)).ToList();
        string sig = string.Join("|", all.Select(d => d.Number + ":" + d.Serial + ":" + d.SizeBytes));
        if (sig == _cardsShown) return;
        _cardsShown = sig;
        CardList.Children.Clear();
        if (_chosen is not null && !all.Any(d => DiskGuard.SameDisk(_chosen, d))) _chosen = null;
        foreach (var d in all)
        {
            var why = DiskGuard.Check(d, fresh);
            string words = DiskGuard.Describe(d);   // model, size, "USB card reader" (rule 6)
            if (why.Count == 0)
            {
                var rb = new RadioButton { Content = words, GroupName = "card", Foreground = (System.Windows.Media.Brush)FindResource("TextBrush"),
                                           Margin = new Thickness(0, 3, 0, 3), IsChecked = _chosen is not null && DiskGuard.SameDisk(_chosen, d) };
                var disk = d;
                rb.Checked += (_, _) => { _chosen = disk; Update(); };
                CardList.Children.Add(rb);
            }
            else
            {
                CardList.Children.Add(new TextBlock { Text = words + " - not offered: " + string.Join("; ", why.Select(DiskGuard.Words)),
                    TextWrapping = TextWrapping.Wrap, FontSize = 12, Margin = new Thickness(0, 3, 0, 3),
                    Foreground = (System.Windows.Media.Brush)FindResource("TextMutedBrush") });
            }
        }
        if (_baselineFailed) CardList.Children.Add(new TextBlock { Text = "Windows could not list the disks when this window opened, so no card can be told apart from the PC's disks: close the window and open it again.", TextWrapping = TextWrapping.Wrap, FontSize = 12, Foreground = (System.Windows.Media.Brush)FindResource("TextMutedBrush") });
        else if (all.Count == 0) CardList.Children.Add(new TextBlock { Text = "No card put in yet.", FontSize = 12, Foreground = (System.Windows.Media.Brush)FindResource("TextMutedBrush") });
        Update();
    }

    private void Update()
    {
        bool backup = DoBackup.IsChecked == true;
        SettingsPanel.Visibility = backup ? Visibility.Collapsed : Visibility.Visible;
        GoWords.Text = backup ? "Back the card up" : "Write the card";
        Confirm.Visibility = backup ? Visibility.Collapsed : Visibility.Visible;
        if (_chosen is null) ConfirmAsk.Text = "Choose a card first.";
        else if (backup) ConfirmAsk.Text = "The whole card (" + DiskGuard.SizeText(_chosen.SizeBytes) + ") is read into a file you choose.";
        else ConfirmAsk.Text = "Everything on the card is erased. Type its size, " + DiskGuard.SizeText(_chosen.SizeBytes) + ", or ERASE:";
        bool haveImage = backup || (FromZigmon.IsChecked == true && _zigmonImage is not null) || (FromFile.IsChecked == true && _file is not null);
        GoButton.IsEnabled = !_busy && _chosen is not null && haveImage && (backup || DiskGuard.Confirmed(Confirm.Text, _chosen.SizeBytes));
    }

    private void OnSourceChanged(object sender, RoutedEventArgs e) { if (IsLoaded) Update(); }
    private void OnConfirmChanged(object sender, TextChangedEventArgs e) => Update();
    private void OnClose(object sender, RoutedEventArgs e) => Close();

    private void OnBrowse(object sender, RoutedEventArgs e)
    {
        var dlg = new Microsoft.Win32.OpenFileDialog { Filter = "Raspberry Pi images (*.img;*.img.gz;*.zip)|*.img;*.gz;*.zip|All files|*.*", Title = "An image for the card" };
        if (dlg.ShowDialog(this) != true) return;
        _file = dlg.FileName;
        FileWords.Text = Path.GetFileName(_file);
        FromFile.IsChecked = true;
        Update();
    }

    private Dictionary<string, string> GwValues()
    {
        var v = new Dictionary<string, string> { ["wifi_ssid"] = Ssid.Text.Trim() };
        if (WifiPw.Password.Length > 0) v["wifi_password"] = WifiPw.Password;
        if (Country.Text.Trim().Length > 0) v["wifi_country"] = Country.Text.Trim().ToUpperInvariant();
        if (GwName.Text.Trim().Length > 0) v["name"] = GwName.Text.Trim();
        if (Host.Text.Trim().Length > 0) v["hostname"] = Host.Text.Trim().ToLowerInvariant();
        if (AdminPw.Password.Length > 0) v["admin_password"] = AdminPw.Password;
        if (Ssh.IsChecked == true) v["ssh"] = "on";
        return v;
    }

    private static string WorkDir(string sub)
    {
        var d = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "ZIGMonNotifier", sub);
        Directory.CreateDirectory(d);
        return d;
    }

    // ZIGMon's image, downloaded from GitHub into the app's own folder and its SHA-256 checked (kept for the next card)
    private async Task<string> Download(PiImageInfo info, CancellationToken ct)
    {
        string path = Path.Combine(WorkDir("images"), info.Name);
        if (File.Exists(path) && ImageSource.Sha256Of(path) == info.Sha256) return path;
        Status.Text = "Downloading " + info.Name + "...";
        Bar.Visibility = Visibility.Visible;
        using var http = new HttpClient { Timeout = TimeSpan.FromHours(2) };
        using var rsp = await http.GetAsync(info.Url, HttpCompletionOption.ResponseHeadersRead, ct);
        rsp.EnsureSuccessStatusCode();
        long total = rsp.Content.Headers.ContentLength ?? info.Size ?? 0;
        string part = path + ".part";
        using (var src = await rsp.Content.ReadAsStreamAsync(ct))
        using (var dst = File.Create(part))
        using (var sha = IncrementalHash.CreateHash(HashAlgorithmName.SHA256))
        {
            var buf = new byte[1 << 20];
            long done = 0;
            int n;
            while ((n = await src.ReadAsync(buf, ct)) > 0)
            {
                await dst.WriteAsync(buf.AsMemory(0, n), ct);
                sha.AppendData(buf, 0, n);
                done += n;
                if (total > 0) Bar.Value = 1000.0 * done / total;
            }
            if (Convert.ToHexString(sha.GetHashAndReset()).ToLowerInvariant() != info.Sha256)
            {
                dst.Close();
                File.Delete(part);
                throw new SdWriteException("the download's SHA-256 is not the one ZIGMon names: not used");
            }
        }
        File.Move(part, path, true);
        return path;
    }

    private async void OnGo(object sender, RoutedEventArgs e)
    {
        if (_chosen is null) return;
        bool backup = DoBackup.IsChecked == true;
        var values = backup ? null : GwValues();
        if (values is not null && values["wifi_ssid"].Length > 0)
        {
            var bad = GwTxt.Check(values);
            if (bad.Count > 0) { Status.Text = string.Join("; ", bad); return; }
        }
        string? outFile = null, aside = null;
        if (backup)
        {
            // (1.12.0, the fourth bug hunt) the helper makes a backup only inside your own folders: the dialog starts there,
            // and a place it would refuse is said before anything is touched
            string profile = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
            string docs = Environment.GetFolderPath(Environment.SpecialFolder.MyDocuments);
            var dlg = new Microsoft.Win32.SaveFileDialog
            {
                Filter = "Disk image (*.img)|*.img", FileName = "zigmon-gw-pi-backup.img", Title = "Back the card up into",
                InitialDirectory = SdHelperPaths.Chain(profile, docs) is not null && Directory.Exists(docs) ? docs : profile,
            };
            if (dlg.ShowDialog(this) != true) return;
            outFile = dlg.FileName;
            var why = SdHelperPaths.BackupProblem(profile, outFile, existingIsFine: true);
            if (why is not null) { Status.Text = "Not backed up: " + why + " (" + profile + ")."; return; }
        }
        _busy = true;
        _cts = new CancellationTokenSource();
        Update();
        try
        {
            string image = "";
            if (!backup) image = FromZigmon.IsChecked == true && _zigmonImage is not null ? await Download(_zigmonImage, _cts.Token) : _file!;
            var req = new SdRequest
            {
                Op = backup ? "backup" : "write", Disk = _chosen.Number, Serial = _chosen.Serial, Instance = _chosen.InstancePath,
                Size = _chosen.SizeBytes, NewDisks = NewDisks().ToList(), Typed = backup ? "" : Confirm.Text, Image = image, Out = outFile ?? "",
            };
            string dir = Path.Combine(WorkDir("sd"), Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(dir);
            // (1.12.0) the request on the helper's command line, never in a file another program could swap
            Status.Text = "Windows asks for administrator rights: the card is opened only by the helper, which checks it all again.";
            var psi = new ProcessStartInfo(Environment.ProcessPath!, "--sd-helper \"" + dir + "\" --sd-request " + SdHelper.Encode(req)) { UseShellExecute = true, Verb = "runas" };
            // (1.12.0, the fourth bug hunt) the helper never replaces a file: one you agreed to overwrite is moved aside just
            // before the helper starts, and put back unless the new backup is made
            if (outFile is not null && File.Exists(outFile))
            {
                aside = outFile + ".zgw-old-" + Guid.NewGuid().ToString("N")[..8];
                try { File.Move(outFile, aside); }
                catch (Exception ex) when (ex is IOException || ex is UnauthorizedAccessException) { aside = null; Status.Text = "Not backed up: " + ex.Message; return; }
            }
            Process? p;
            try { p = Process.Start(psi); }
            catch (Win32Exception) { Status.Text = (backup ? "Not backed up" : "Not written") + ": administrator rights were not given."; return; }
            Bar.Visibility = Visibility.Visible;
            while (p is not null && !p.HasExited)
            {
                await Task.Delay(300);
                try
                {
                    // (1.12.0) shared read and delete: the helper replaces the file meanwhile and must never be refused
                    string txt;
                    using (var f = new FileStream(Path.Combine(dir, SdHelper.ProgressFile), FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete))
                    using (var rd = new StreamReader(f)) txt = rd.ReadToEnd();
                    var pr = JsonSerializer.Deserialize<SdProgress>(txt);
                    if (pr is not null && pr.Total > 0)
                    {
                        Bar.Value = 1000.0 * pr.Done / pr.Total;
                        Status.Text = char.ToUpperInvariant(pr.Step[0]) + pr.Step[1..] + ": " + (pr.Done / 1e9).ToString("0.00") + " of " + (pr.Total / 1e9).ToString("0.00") + " GB";
                    }
                }
                catch (Exception x) when (x is IOException || x is JsonException) { }
            }
            var res = JsonSerializer.Deserialize<SdResult>(File.ReadAllText(Path.Combine(dir, SdHelper.ResultFile)));
            try { Directory.Delete(dir, true); } catch (IOException) { }
            if (res is null || !res.Ok) { Status.Text = "Not done: " + (res?.Message ?? "the helper said nothing"); return; }
            if (backup)
            {
                if (aside is not null) { try { File.Delete(aside); } catch (Exception x) when (x is IOException || x is UnauthorizedAccessException) { } aside = null; }
                Status.Text = "Backed up into " + outFile + ".";
                return;
            }
            Status.Text = "Written and read back.";
            if (values is not null && values["wifi_ssid"].Length > 0)
            {
                string? root = null;
                for (int i = 0; i < 60 && root is null; i++) { root = WindowsDisks.BootfsRoot(_chosen.Number); if (root is null) await Task.Delay(500); }
                if (root is null) Status.Text += " The card's boot partition did not show up: put zigmon-gw.txt on it yourself.";
                else
                {
                    File.WriteAllText(Path.Combine(root, "zigmon-gw.txt"), GwTxt.Render(values));
                    Status.Text += " Its first-start settings are on it. Take the card out and put it in the Pi.";
                }
            }
            else Status.Text += " Fill zigmon-gw.txt on its boot partition, then put the card in the Pi.";
        }
        catch (Exception x) when (x is SdWriteException || x is IOException || x is HttpRequestException || x is UnauthorizedAccessException || x is TaskCanceledException)
        {
            Status.Text = "Not done: " + x.Message;
        }
        finally
        {
            // (the fourth bug hunt) an old backup moved aside comes back when no new one was made
            if (aside is not null)
            {
                try { File.Move(aside, outFile!, overwrite: true); }   // over a half-made new one, if any
                catch (Exception x) when (x is IOException || x is UnauthorizedAccessException) { Status.Text += " The old backup is kept as " + aside + "."; }
            }
            WifiPw.Clear();
            AdminPw.Clear();
            values?.Clear();
            _busy = false;
            Bar.Visibility = Visibility.Collapsed;
            _cardsShown = "";
            RefreshCards();
        }
    }
}

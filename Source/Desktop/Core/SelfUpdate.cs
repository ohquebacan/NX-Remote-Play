// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
using System;
using System.Diagnostics;
using System.IO;
using System.Net.Http;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Threading;
using System.Threading.Tasks;
using static NxRemotePlay.Client.Core.Idioma;

namespace NxRemotePlay.Client.Core;

// Replaces this Mac app with the newest release by itself: downloads the .dmg, checks it against the size and SHA-256 that GitHub
// publishes for it, takes the app out, and lets a small helper change one for the other once this process has ended. The app that was
// there is kept until the new one has drawn its window; if it never does, the helper puts the old one back.
internal static class SelfUpdate
{
    public enum Step { Idle, Downloading, Installing, Restarting, Failed }
    public static volatile Step Current = Step.Idle;
    public static volatile string Problem = "";
    static long done;
    public static long Done => Interlocked.Read(ref done);
    public static bool Busy => Current is Step.Downloading or Step.Installing or Step.Restarting;

    // Everything of an update lives in one hidden folder next to the app: the same volume, so the change itself is only two renames.
    const string FolderName = ".OQB Remote Play - actualizando";
    const string Pending = "pendiente", Returned = "volvio", OldApp = "anterior", NewApp = "nueva.app";
    static readonly TimeSpan Silence = TimeSpan.FromSeconds(30);

    static CancellationTokenSource? cancel;

    [DllImport("libc", EntryPoint = "access", CharSet = CharSet.Ansi)] static extern int Access(string path, int mode);
    static bool Writable(string path) => Access(path, 2) == 0;

    // The .app this process runs from, or null when it is not one (a build folder, Windows).
    static readonly string? Bundle = FindBundle();
    static string? FindBundle()
    {
        if (!OperatingSystem.IsMacOS()) return null;
        var contents = new DirectoryInfo(AppContext.BaseDirectory).Parent;
        return contents is { Name: "Contents", Parent: { } app } && app.Name.EndsWith(".app", StringComparison.Ordinal) && File.Exists(Path.Combine(contents.FullName, "Info.plist")) ? app.FullName : null;
    }
    static string Folder => Path.Combine(Path.GetDirectoryName(Bundle!)!, FolderName);

    // False from the .dmg itself, from the read-only copy macOS makes of a freshly downloaded app, or without permission on the folder.
    public static bool Possible => UpdateCheck.MacDownload is not null && Bundle is not null && !Bundle.Contains("/AppTranslocation/", StringComparison.Ordinal)
        && Writable(Path.GetDirectoryName(Bundle)!) && Writable(Bundle);

    public static void Start()
    {
        if (Busy || !Possible || UpdateCheck.MacDownload is not { } file) return;
        cancel = new CancellationTokenSource();
        Interlocked.Exchange(ref done, 0);
        Problem = ""; Current = Step.Downloading;
        var token = cancel.Token;
        _ = Task.Run(() => Run(file, token));
    }

    // Only the download can be cancelled; the rest takes a few seconds.
    public static void Cancel() { if (Current == Step.Downloading) cancel?.Cancel(); }
    public static void Forget() { if (Current == Step.Failed) Current = Step.Idle; }

    sealed class Trouble(string message) : Exception(message);

    static async Task Run(UpdateCheck.Download file, CancellationToken token)
    {
        try
        {
            Clean();
            Directory.CreateDirectory(Folder);
            // The .dmg, the app taken out of it and some air.
            if (new DriveInfo(Folder).AvailableFreeSpace < file.Size * 4)
                throw new Trouble(L("Falta espacio en la Mac: deja libres unos ", "The Mac is short of space: free up about ") + file.Size * 4 / 1_000_000 + " MB.");
            string image = Path.Combine(Folder, "nueva.dmg");
            await Fetch(file, image, token).ConfigureAwait(false);
            token.ThrowIfCancellationRequested();
            Current = Step.Installing;
            TakeOut(image);
            Hand();
            Current = Step.Restarting;
        }
        catch (Exception ex)
        {
            try { Clean(); } catch (Exception left) { Program.LogError("update clean-up", left); }
            if (ex is OperationCanceledException && token.IsCancellationRequested) { Current = Step.Idle; return; }
            Program.LogError("self update", ex);
            Problem = ex switch
            {
                Trouble => ex.Message,
                HttpRequestException or OperationCanceledException or IOException when Current == Step.Downloading => L("Se cortó la descarga.", "The download was cut off."),
                _ => L("No se pudo instalar la versión nueva.", "The new version could not be installed."),
            };
            Current = Step.Failed;
        }
    }

    static async Task Fetch(UpdateCheck.Download file, string to, CancellationToken token)
    {
        using var http = new HttpClient { Timeout = Timeout.InfiniteTimeSpan };
        http.DefaultRequestHeaders.UserAgent.ParseAdd("NX-Remote-Play-Desktop/" + UpdateCheck.Version);
        using var quiet = CancellationTokenSource.CreateLinkedTokenSource(token);
        quiet.CancelAfter(Silence);
        using var response = await http.GetAsync(file.Url, HttpCompletionOption.ResponseHeadersRead, quiet.Token).ConfigureAwait(false);
        response.EnsureSuccessStatusCode();
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        await using (var from = await response.Content.ReadAsStreamAsync(quiet.Token).ConfigureAwait(false))
        await using (var disk = new FileStream(to, FileMode.Create, FileAccess.Write, FileShare.None))
        {
            var buffer = new byte[256 * 1024];
            while (true)
            {
                quiet.CancelAfter(Silence);
                int n = await from.ReadAsync(buffer, quiet.Token).ConfigureAwait(false);
                if (n == 0) break;
                if (Done + n > file.Size) break;   // longer than what was published: the check below refuses it
                hash.AppendData(buffer, 0, n);
                await disk.WriteAsync(buffer.AsMemory(0, n), token).ConfigureAwait(false);
                Interlocked.Add(ref done, n);
            }
        }
        if (Done != file.Size || !Convert.ToHexString(hash.GetHashAndReset()).Equals(file.Sha256, StringComparison.OrdinalIgnoreCase))
            throw new Trouble(L("La descarga llegó incompleta o cambiada, así que no se instaló.", "The download arrived incomplete or altered, so it was not installed."));
    }

    static void TakeOut(string image)
    {
        string disk = Path.Combine(Folder, "disco"), fresh = Path.Combine(Folder, NewApp);
        Directory.CreateDirectory(disk);
        Tool("/usr/bin/hdiutil", 60, "attach", "-nobrowse", "-readonly", "-noautoopen", "-mountpoint", disk, image);
        try
        {
            var apps = Directory.GetDirectories(disk, "*.app");
            if (apps.Length != 1) throw new InvalidDataException("expected one app in the disk image, found " + apps.Length);
            Tool("/usr/bin/ditto", 120, "--noqtn", apps[0], fresh);
        }
        finally
        {
            try { Tool("/usr/bin/hdiutil", 30, "detach", "-force", disk); } catch (Exception ex) { Program.LogError("update detach", ex); }
        }
        File.Delete(image);
        Tool("/usr/bin/codesign", 60, "--verify", "--deep", "--strict", fresh);
        string mine = Identifier(Bundle!), its = Identifier(fresh);
        if (mine != its) throw new InvalidDataException("the disk image holds another app: " + its);
    }
    static string Identifier(string app) => Tool("/usr/bin/plutil", 10, "-extract", "CFBundleIdentifier", "raw", "-o", "-", Path.Combine(app, "Contents", "Info.plist")).Trim();

    static string Tool(string path, int seconds, params string[] args)
    {
        var start = new ProcessStartInfo(path) { UseShellExecute = false, RedirectStandardOutput = true, RedirectStandardError = true, RedirectStandardInput = true };
        foreach (var arg in args) start.ArgumentList.Add(arg);
        using var process = Process.Start(start) ?? throw new IOException(path + " did not start");
        process.StandardInput.Close();
        var output = process.StandardOutput.ReadToEndAsync(); var error = process.StandardError.ReadToEndAsync();
        if (!process.WaitForExit(seconds * 1000)) { process.Kill(true); throw new TimeoutException(path + " took too long"); }
        process.WaitForExit();
        if (process.ExitCode != 0) throw new IOException($"{Path.GetFileName(path)} {args[0]} failed ({process.ExitCode}): {error.Result.Trim()}");
        return output.Result;
    }

    // Waits for this process to end, changes the apps, opens the new one and waits for its word (it deletes the "pendiente" file).
    // "set -m" gives it a process group of its own, so it outlives the app.
    const string Helper = """
        set -m
        (
        trap '' HUP
        pid=$1; app=$2; work=$3
        n=0; while kill -0 "$pid" 2>/dev/null; do n=$((n+1)); [ $n -eq 100 ] && kill "$pid"; [ $n -eq 150 ] && kill -9 "$pid"; sleep 0.2; done
        abre() { for i in 1 2 3 4 5; do /usr/bin/open "$app" && return 0; sleep 1; done; return 1; }
        vuelve() { rm -rf "$work/fallida"; [ -d "$app" ] && mv "$app" "$work/fallida"; mv "$work/anterior" "$app"; mv "$work/pendiente" "$work/volvio"; abre; }
        if ! mv "$app" "$work/anterior"; then mv "$work/pendiente" "$work/volvio"; abre; exit; fi
        if ! mv "$work/nueva.app" "$app"; then vuelve; exit; fi
        if ! abre; then vuelve; exit; fi
        n=0
        while [ -e "$work/pendiente" ]; do
            n=$((n+1)); sleep 0.5
            if [ $n -ge 16 ] && ! ps -axww -o command= | grep -F -- "$app/Contents/MacOS/" | grep -qv grep; then vuelve; exit; fi
            [ $n -ge 240 ] && exit
        done
        rm -rf "$work"
        ) </dev/null >/dev/null 2>&1 &
        """;

    static void Hand()
    {
        File.WriteAllText(Path.Combine(Folder, Pending), UpdateCheck.FullVersion);
        var start = new ProcessStartInfo("/bin/sh") { UseShellExecute = false, WorkingDirectory = "/" };
        foreach (var arg in new[] { "-c", Helper, "sh", Environment.ProcessId.ToString(), Bundle!, Folder }) start.ArgumentList.Add(arg);
        using var process = Process.Start(start) ?? throw new IOException("the helper did not start");
        if (!process.WaitForExit(5000) || process.ExitCode != 0) throw new IOException("the helper did not start");
    }

    public enum Outcome { None, Updated, WentBack }
    // Called once the window is up: tells how the last update ended, and gives the helper its word that this app works.
    public static Outcome Finished()
    {
        if (Bundle is null) return Outcome.None;
        try
        {
            if (!Directory.Exists(Folder)) return Outcome.None;
            string pending = Path.Combine(Folder, Pending);
            if (File.Exists(pending)) { File.Delete(pending); return Outcome.Updated; }   // the helper removes the folder
            bool back = File.Exists(Path.Combine(Folder, Returned));
            Clean();
            return back ? Outcome.WentBack : Outcome.None;
        }
        catch (Exception ex) { Program.LogError("update result", ex); return Outcome.None; }
    }

    static void Clean()
    {
        if (!Directory.Exists(Folder)) return;
        string disk = Path.Combine(Folder, "disco");
        if (Directory.Exists(disk) && Directory.GetFileSystemEntries(disk).Length > 0) Tool("/usr/bin/hdiutil", 30, "detach", "-force", disk);
        Directory.Delete(Folder, true);
    }
}

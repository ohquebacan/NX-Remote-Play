// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Contains code of NX Remote Play, by ElectroTamp and the projects it credits (see README.md).
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
using NxRemotePlay.Client.Targets;
using System;
using System.Diagnostics;
using System.IO;
using System.Threading.Tasks;

namespace NxRemotePlay.Client.Platform.Specific.Mac
{
    // The few things the app asks the desktop for, through the system's own scripting tool.
    internal static class MacDesktop
    {
        static async Task<string?> Script(string script, params string[] values)
        {
            var start = new ProcessStartInfo("/usr/bin/osascript") { UseShellExecute = false, RedirectStandardOutput = true, RedirectStandardError = true };
            start.ArgumentList.Add("-e");
            start.ArgumentList.Add(script);
            foreach (var value in values) start.ArgumentList.Add(value);   // as arguments: a path is never part of the script
            using var process = Process.Start(start);
            if (process is null) return null;
            var output = process.StandardOutput.ReadToEndAsync();
            var error = process.StandardError.ReadToEndAsync();
            await process.WaitForExitAsync();
            await error;
            return process.ExitCode == 0 ? (await output).Trim() : null;
        }

        // Completes with the chosen folder, or null when the dialog was cancelled or is unavailable.
        public static async Task<string?> PickFolder(string title, string? initialFolder)
        {
            try
            {
                return Directory.Exists(initialFolder)
                    ? await Script("on run a\nPOSIX path of (choose folder with prompt (item 1 of a) default location (POSIX file (item 2 of a)))\nend run", title, initialFolder!)
                    : await Script("on run a\nPOSIX path of (choose folder with prompt (item 1 of a))\nend run", title);
            }
            catch (Exception) { return null; }
        }

        public static void CopyCapture(IntPtr texture)
        {
            string file = Path.Combine(Path.GetTempPath(), "nxrp-" + Guid.NewGuid().ToString("N") + ".png");
            try
            {
                SDLCapture.ExportTexture(texture, file);
                if (Script("on run a\nset the clipboard to (read (POSIX file (item 1 of a)) as «class PNGf»)\nend run", file).GetAwaiter().GetResult() is null)
                    throw new Exception("The picture could not be copied to the clipboard.");
            }
            finally { File.Delete(file); }
        }
    }
}

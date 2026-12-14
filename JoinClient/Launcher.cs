using System;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Text.RegularExpressions;
using System.Windows.Forms;

// Replaces Join-Erangel.ps1 and JoinClient/Join.ps1 where PowerShell is unavailable (Wine).
internal static class JoinLauncher {
    private const string GameFile = "PUBGLite-Win64-Shipping.exe";

    [STAThread]
    private static int Main(string[] args) {
        try {
            return Launch(args);
        } catch (Exception error) {
            Console.Error.WriteLine(error.Message);
            return 1;
        }
    }

    private static int Launch(string[] args) {
        string gamePath = null, serverAddress = null;
        int positional = 0;
        for (int i = 0; i < args.Length; i++) {
            if (args[i].Equals("-GamePath", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length) gamePath = args[++i];
            else if (args[i].Equals("-ServerAddress", StringComparison.OrdinalIgnoreCase) && i + 1 < args.Length) serverAddress = args[++i];
            else if (positional == 0) { gamePath = args[i]; positional++; }
            else if (positional == 1) { serverAddress = args[i]; positional++; }
            else throw new ArgumentException("Unexpected argument: " + args[i]);
        }

        string root = AppDomain.CurrentDomain.BaseDirectory.TrimEnd('\\', '/');
        int port = Int32.Parse(File.ReadAllText(Path.Combine(root, "lan-port.txt")).Trim());
        string profileRoot = Environment.GetEnvironmentVariable("LITE_DM_TEST_JOIN_PROFILE");
        if (String.IsNullOrEmpty(profileRoot))
            profileRoot = Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
        string state = Path.Combine(profileRoot, "OGBG-Erangel-LAN");
        Directory.CreateDirectory(state);

        if (String.IsNullOrEmpty(serverAddress)) {
            Console.Write("Host IPv4 or IPv4:port (Enter = 127.0.0.1 for this computer): ");
            serverAddress = Console.ReadLine();
            if (serverAddress == null) return 1;
            serverAddress = serverAddress.Trim();
            if (serverAddress.Length == 0) serverAddress = "127.0.0.1";
        }

        const string addressError = "Enter a host IPv4 address such as 192.168.1.100 or 192.168.1.100:9001.";
        Match match = Regex.Match(serverAddress.Trim(), @"\A(?<ip>(?:[0-9]{1,3}\.){3}[0-9]{1,3})(?::(?<port>[0-9]{1,5}))?\z");
        if (!match.Success) throw new ArgumentException(addressError);
        if (match.Groups["port"].Success) port = Int32.Parse(match.Groups["port"].Value);
        IPAddress address;
        if (!IPAddress.TryParse(match.Groups["ip"].Value, out address) || address.Equals(IPAddress.Any) ||
            port < 1 || port > 65535)
            throw new ArgumentException(addressError);

        string saved = Path.Combine(state, "game-path.txt");
        if (String.IsNullOrEmpty(gamePath)) {
            foreach (string directory in new[] { root, Path.GetDirectoryName(root) }) {
                if (String.IsNullOrEmpty(directory)) continue;
                string nearby = Path.Combine(directory, GameFile);
                if (File.Exists(nearby)) { gamePath = nearby; break; }
            }
        }
        if (String.IsNullOrEmpty(gamePath) && File.Exists(saved)) {
            string stored = File.ReadAllText(saved).Trim();
            if (File.Exists(stored)) gamePath = stored;
        }
        if (String.IsNullOrEmpty(gamePath)) {
            using (var dialog = new OpenFileDialog()) {
                dialog.Title = "Select your installed PUBG Lite game executable";
                dialog.Filter = "PUBG Lite (" + GameFile + ")|" + GameFile;
                if (dialog.ShowDialog() != DialogResult.OK) return 0;
                gamePath = dialog.FileName;
            }
        }
        if (!File.Exists(gamePath) || !Path.GetFileName(gamePath).Equals(GameFile, StringComparison.OrdinalIgnoreCase))
            throw new FileNotFoundException("Select your installed " + GameFile + ".");
        gamePath = Path.GetFullPath(gamePath);

        foreach (Process process in Process.GetProcessesByName("PUBGLite-Win64-Shipping")) {
            bool same = false;
            try { same = process.MainModule.FileName.Equals(gamePath, StringComparison.OrdinalIgnoreCase); }
            catch (Exception) { } // Another user's or an exiting process; the IPC check still applies.
            if (same) throw new InvalidOperationException("Close the running game before joining the LAN game.");
        }
        File.WriteAllText(saved, gamePath);
        return JoinErangelLan.Run(Path.Combine(root, "JoinClient"), gamePath, address.ToString(), port);
    }
}

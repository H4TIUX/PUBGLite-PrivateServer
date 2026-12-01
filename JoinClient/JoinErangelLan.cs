using System;
using System.Diagnostics;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text.RegularExpressions;
using System.Windows.Forms;
using System.Web.Script.Serialization;
using ErangelLanClient;

namespace ErangelLanClient {
    internal static class LobbyWire {
        internal static bool ValidName(string name) {
            return Regex.IsMatch(name ?? "", @"\A[A-Za-z0-9_-]{1,24}\z");
        }
    }
}

public static class JoinErangelLan {
    private const string ClientFile = "PUBGLite-Win64-Shipping.exe";

    private static string PlayerSettingsDirectory(string testProfile) {
        string local = String.IsNullOrEmpty(testProfile)
            ? Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData)
            : Path.GetFullPath(testProfile);
        return Path.Combine(local, "OGBG-Erangel-LAN");
    }

    private static string ReadPlayerName(string directory) {
        string nameFile = Path.Combine(directory, "last-name.txt");
        string previous = File.Exists(nameFile) ? File.ReadAllText(nameFile).Trim() : "";
        if (!LobbyWire.ValidName(previous)) previous = "";

        while (true) {
            Console.Write(previous.Length == 0
                ? "Player name (1-24 letters, digits, _ or -): "
                : "Player name [" + previous + "] (Enter to reuse): ");
            string input = Console.ReadLine();
            if (input == null) return null;

            string name = input.Trim();
            if (name.Length == 0) name = previous;
            if (!LobbyWire.ValidName(name)) {
                Console.WriteLine("Invalid player name.");
                continue;
            }
            if (name != previous) {
                Directory.CreateDirectory(directory);
                string pending = nameFile + "." + Guid.NewGuid().ToString("N") + ".tmp";
                try {
                    File.WriteAllText(pending, name);
                    try {
                        File.Move(pending, nameFile);
                    } catch (IOException) {
                        if (!File.Exists(nameFile)) throw;
                        File.Replace(pending, nameFile, null);
                    }
                } finally {
                    File.Delete(pending);
                }
            }
            return name;
        }
    }

    private static string RejoinIdentity(string name, string settingsDirectory) {
        string directory = Path.Combine(settingsDirectory, "Players");
        Directory.CreateDirectory(directory);
        string identityFile = Path.Combine(directory, "player-" + name.ToUpperInvariant() + ".txt");
        if (!File.Exists(identityFile)) {
            byte[] secret = new byte[16];
            using (var random = RandomNumberGenerator.Create()) random.GetBytes(secret);
            string generated = "dmr-" + BitConverter.ToString(secret).Replace("-", "").ToLowerInvariant();
            string pending = identityFile + "." + Guid.NewGuid().ToString("N") + ".tmp";
            try {
                File.WriteAllText(pending, generated);
                try {
                    File.Move(pending, identityFile);
                } catch (IOException) {
                    if (!File.Exists(identityFile)) throw;
                }
            } finally {
                File.Delete(pending);
            }
        }
        string accountId = File.ReadAllText(identityFile);
        if (!Regex.IsMatch(accountId, @"\Admr-[a-f0-9]{32}\z"))
            throw new InvalidDataException("The saved LAN player identity is invalid.");
        return accountId;
    }

    private static string RequestEntry(IPAddress address, int port, string accountId) {
        var request = WebRequest.CreateHttp("http://" + address + ":" + port + "/entry/" + accountId);
        request.Proxy = null;
        request.Method = "POST";
        request.ContentLength = 0;
        request.Timeout = request.ReadWriteTimeout = 3500;
        try {
            using (var response = request.GetResponse())
            using (var reader = new StreamReader(response.GetResponseStream())) {
                if (response.ContentLength < 1 || response.ContentLength > 170)
                    throw new InvalidDataException("The LAN host returned an invalid entry ticket.");
                string entry = reader.ReadToEnd().Trim();
                if (!Regex.IsMatch(entry, @"\A" + Regex.Escape(accountId) + @"\.\d{1,12}\.[a-f0-9]{64}\z"))
                    throw new InvalidDataException("The LAN host returned an invalid entry ticket.");
                return entry;
            }
        } catch (WebException error) {
            throw new IOException("Could not reach the Erangel host at " + address + ":" + port +
                ". Check the IP and that Host-Erangel.cmd is ready.", error);
        }
    }

    [STAThread]
    public static int Run(string root, string gamePath, string serverAddress, int port) {
        try {
            Console.WriteLine("Join Erangel Solo LAN");
            string testProfile = Environment.GetEnvironmentVariable("LITE_DM_TEST_JOIN_PROFILE");
            string settingsDirectory = PlayerSettingsDirectory(testProfile);
            string name = ReadPlayerName(settingsDirectory);
            if (name == null) return 1;

            IPAddress address;
            if (!IPAddress.TryParse(serverAddress, out address) || address.AddressFamily != AddressFamily.InterNetwork ||
                port < 1 || port > 65535)
                throw new InvalidDataException("The LAN server address or port is invalid.");
            if (!LanNetworkPolicy.IsLocalServer(address))
                throw new InvalidDataException("Only hosts on this computer or the same local IPv4 subnet can be joined.");

            string win64 = Path.GetDirectoryName(root);
            string client = Path.GetFullPath(String.IsNullOrEmpty(gamePath) ? Path.Combine(win64, ClientFile) : gamePath);
            if (!String.Equals(Path.GetFileName(client), ClientFile, StringComparison.OrdinalIgnoreCase) || !File.Exists(client))
                throw new FileNotFoundException("Select your installed " + ClientFile + ".", client);

            string clientWin64 = Path.GetDirectoryName(client);
            string bridge = Path.GetFullPath(Path.Combine(clientWin64, @"..\..\Plugins\PUBGLauncher\Binaries\Win64\LauncherIpc.dll"));
            if (!File.Exists(bridge)) throw new FileNotFoundException("Missing launcher library in the installed game.", bridge);

            string accountId = RejoinIdentity(name, settingsDirectory);
            RequestEntry(address, port, accountId); // Reachability check only; never retain this credential.
            Application.EnableVisualStyles();
            using (var lobby = new LanSessionServer(root, name))
            using (var window = new Form { ShowInTaskbar = false, Opacity = 0, Width = 80, Height = 80 })
            using (var ipc = Environment.GetEnvironmentVariable("LITE_DM_TEST_JOIN_SHARED_IPC") == "1"
                ? null : new LocalGameBridge(bridge, lobby.Port, window.Handle)) {
                string session = new JavaScriptSerializer().Serialize(
                    new { SessionId = "lan-" + name, AccountGuid = accountId + "-" + name, Email = "", Provider = "gacct" });
                lobby.SessionProvider = () => session;
                lobby.EntryProvider = () => RequestEntry(address, port, accountId);
                string url = "http://127.0.0.1:" + lobby.Port + "/index.html?address=" + address +
                    "&port=" + port +
                    "&name=" + Uri.EscapeDataString(name);
                string arguments = "-UI -LobbyUrl=" + url + " -NOSPLASH -nothreadtimeout -NoCrashDialog";
                if (!String.IsNullOrEmpty(testProfile)) {
                    testProfile = Path.GetFullPath(testProfile);
                    arguments += " -windowed -ResX=640 -ResY=360 -UserDir=\"" + testProfile + "\"";
                    arguments += " -GameUserSettingsINI=\"" + Path.Combine(testProfile, @"Local\ShadowTrackerExtra\Saved\Config\WindowsNoEditor\GameUserSettings.ini") + "\"";
                }
                var start = new ProcessStartInfo(client, arguments) {
                    WorkingDirectory = Path.GetDirectoryName(client),
                    UseShellExecute = false
                };
                using (var game = Process.Start(start)) {
                    if (game == null) throw new InvalidOperationException("The game did not start.");
                    Console.WriteLine("Joining as " + name + ". Keep this window open while playing.");
                    while (!game.WaitForExit(500)) {
                        Application.DoEvents();
                        string message;
                        while (lobby.Events.TryDequeue(out message)) Console.WriteLine(message);
                    }
                    return game.ExitCode;
                }
            }
        } catch (Exception error) {
            Console.Error.WriteLine(error.Message);
            return 1;
        }
    }

}

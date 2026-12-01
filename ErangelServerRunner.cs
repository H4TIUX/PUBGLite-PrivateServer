using System;
using System.Diagnostics;
using System.IO;
using System.Text;

public static class ErangelLanServerRunner {
    public static int Run(string worker, string root, string address, int port, string log, string stop, int minutes) {
        return Run(worker, root, address, port, log, stop, minutes, false);
    }

    public static int Run(string worker, string root, string address, int port, string log, string stop, int minutes, bool erangelBattleRoyale) {
        using (var output = new StreamWriter(log, false, new UTF8Encoding(false)))
        using (var server = new Process()) {
            output.AutoFlush = true;
            var sync = new object();
            bool ready = false;
            var arguments = "--training-worker --bind " + address + " --game-port " + port;
            if (erangelBattleRoyale) arguments += " --erangel-br";
            server.StartInfo = new ProcessStartInfo(worker, arguments) {
                WorkingDirectory = root,
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardInput = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true
            };
            DataReceivedEventHandler record = delegate(object sender, DataReceivedEventArgs line) {
                if (line.Data == null) return;
                lock (sync) {
                    output.WriteLine(line.Data);
                    if (line.Data == "TRAINING_WORKER_READY") {
                        ready = true;
                        Console.WriteLine("SERVER_READY=YES");
                    }
                }
            };
            server.OutputDataReceived += record;
            server.ErrorDataReceived += record;
            server.Start();
            try {
                server.BeginOutputReadLine();
                server.BeginErrorReadLine();
                var timeout = Stopwatch.StartNew();
                var unlimited = erangelBattleRoyale && minutes == 0;
                while (!server.WaitForExit(250) && (unlimited || timeout.Elapsed.TotalMinutes < minutes) && !File.Exists(stop)) { }
                if (!server.HasExited) {
                    try {
                        server.StandardInput.WriteLine("stop");
                        server.StandardInput.Flush();
                    } catch (IOException) {
                        // A worker that stopped during shutdown already closed its input.
                    }
                    if (!server.WaitForExit(5000)) server.Kill();
                }
                server.WaitForExit();
                output.WriteLine("SERVER_EXIT_CODE=" + server.ExitCode);
                return ready ? server.ExitCode : 10;
            } finally {
                if (!server.HasExited) server.Kill();
            }
        }
    }
}

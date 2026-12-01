using System;
using System.Globalization;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;

public sealed class LanTickets : IDisposable
{
    private static readonly Regex EntryRequest = new Regex(
        @"\APOST /entry/(dmr-[a-f0-9]{32}) HTTP/1\.[01]\z", RegexOptions.CultureInvariant);
    private readonly TcpListener listener;
    private readonly byte[] signingKey;
    private readonly int port;
    private readonly LanNetworkPolicy policy;
    private volatile bool stopping;

    public LanTickets(int port, string key, string subnets)
    {
        this.port = port;
        policy = new LanNetworkPolicy(subnets);
        signingKey = Encoding.ASCII.GetBytes(key);
        listener = new TcpListener(IPAddress.Any, port);
        listener.Start();
        var worker = new Thread(Accept) { IsBackground = true };
        worker.Start();
    }

    private void Accept()
    {
        while (!stopping)
        {
            try { Serve(listener.AcceptTcpClient()); }
            catch (SocketException) { if (stopping) return; }
            catch (ObjectDisposedException) { return; }
        }
    }

    private void Serve(TcpClient socket)
    {
        using (socket)
        {
            var peer = socket.Client.RemoteEndPoint as IPEndPoint;
            if (peer == null || !policy.Allows(peer.Address)) return;
            socket.ReceiveTimeout = 1500;
            socket.SendTimeout = 1500;
            try
            {
                var stream = socket.GetStream();
                var headers = new StringBuilder();
                while (headers.Length < 4096)
                {
                    int next = stream.ReadByte();
                    if (next < 0) return;
                    headers.Append((char)next);
                    int n = headers.Length;
                    if (n < 4 || headers[n-1] != '\n' || headers[n-2] != '\r' ||
                        headers[n-3] != '\n' || headers[n-4] != '\r') continue;
                    string request = headers.ToString();
                    var match = EntryRequest.Match(request.Substring(0, request.IndexOf("\r\n", StringComparison.Ordinal)));
                    if (!match.Success)
                    {
                        Reply(stream, "400 Bad Request", "");
                        return;
                    }
                    string body = match.Groups[1].Value + "." +
                        (DateTimeOffset.UtcNow.ToUnixTimeSeconds() + 90).ToString(CultureInfo.InvariantCulture);
                    using (var hmac = new HMACSHA256(signingKey))
                    {
                        string domain = "erangel:" + port.ToString(CultureInfo.InvariantCulture) + ":" + body;
                        var digest = hmac.ComputeHash(Encoding.ASCII.GetBytes(domain));
                        Reply(stream, "200 OK", body + "." + BitConverter.ToString(digest).Replace("-", "").ToLowerInvariant());
                    }
                    return;
                }
            }
            catch (IOException) { }
            catch (SocketException) { }
        }
    }

    private static void Reply(Stream stream, string status, string text)
    {
        byte[] body = Encoding.ASCII.GetBytes(text);
        byte[] header = Encoding.ASCII.GetBytes("HTTP/1.1 " + status + "\r\nContent-Type: text/plain\r\n" +
            "Content-Length: " + body.Length + "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n");
        stream.Write(header, 0, header.Length);
        stream.Write(body, 0, body.Length);
    }

    public void Dispose()
    {
        stopping = true;
        listener.Stop();
    }
}

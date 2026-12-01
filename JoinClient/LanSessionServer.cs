using System;
using System.Collections.Concurrent;
using System.IO;
using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;

namespace ErangelLanClient {
    // Loopback-only session endpoint for the installed game. The identity is local.
    internal sealed class LanSessionServer : IDisposable {
        readonly TcpListener listener;readonly string root,session;volatile bool running;
        internal readonly ConcurrentQueue<string> Events=new ConcurrentQueue<string>();
        internal Func<string> SessionProvider;
        internal Func<string> EntryProvider;
        private int sentInitialJoin;
        internal int Port {get{return ((IPEndPoint)listener.LocalEndpoint).Port;}}
        internal LanSessionServer(string clientDirectory,string lanName){
            if(!LobbyWire.ValidName(lanName))throw new ArgumentException("Invalid LAN player name.");
            root=Path.Combine(clientDirectory,"RuntimeAssets","Lobby");
            foreach(string file in new[]{"index.html","coherent.js"})if(!File.Exists(Path.Combine(root,file)))throw new FileNotFoundException("Missing local lobby asset.",file);
            session=new JavaScriptSerializer().Serialize(new {SessionId="local-"+Guid.NewGuid().ToString("N"),AccountGuid=lanName,Email="",Provider="gacct"});
            listener=new TcpListener(IPAddress.Loopback,0);listener.Start();running=true;
            var thread=new Thread(Accept);thread.IsBackground=true;thread.Start();
        }
        void Accept(){while(running){try{var client=listener.AcceptTcpClient();ThreadPool.QueueUserWorkItem(Serve,client);}catch(SocketException){if(!running)return;}catch(ObjectDisposedException){return;}}}
        void Serve(object state){
            using(var client=(TcpClient)state){try{
                client.ReceiveTimeout=5000;client.SendTimeout=5000;using(var stream=client.GetStream()){
                    var bytes=new MemoryStream();int next;bool complete=false;
                    while(bytes.Length<16384 && (next=stream.ReadByte())>=0){bytes.WriteByte((byte)next);byte[] b=bytes.GetBuffer();int n=(int)bytes.Length;if(n>=4&&b[n-4]==13&&b[n-3]==10&&b[n-2]==13&&b[n-1]==10){complete=true;break;}}
                    if(!complete)return;string[] lines=Encoding.ASCII.GetString(bytes.ToArray()).Split(new[]{"\r\n"},StringSplitOptions.None),request=lines[0].Split(' ');if(request.Length<2)return;
                    string[] target=request[1].Split(new[]{'?'},2);string path=target[0];
                    if(request[0]=="POST" && path=="/join-once"){
                        if(Interlocked.CompareExchange(ref sentInitialJoin,1,0)!=0){Reply(stream,409,"text/plain",new byte[0]);return;}
                        try {
                            var provider=EntryProvider;
                            if(provider==null){Reply(stream,204,"text/plain",new byte[0]);return;}
                            string ticket=provider();
                            if(String.IsNullOrEmpty(ticket)||ticket.Length>170)throw new InvalidDataException("Invalid local LAN entry response.");
                            Events.Enqueue("Fresh LAN entry received immediately before connection.");
                            Reply(stream,200,"application/json",Encoding.UTF8.GetBytes(new JavaScriptSerializer().Serialize(new {entry=ticket})));
                        }catch(IOException error){
                            Interlocked.Exchange(ref sentInitialJoin,0);
                            Events.Enqueue("LAN entry request failed: "+error.Message);
                            Reply(stream,503,"application/json",Encoding.UTF8.GetBytes(new JavaScriptSerializer().Serialize(new {error="Could not get a fresh LAN entry from the host. Check the Host window and restart Join."})));
                        }
                        return;
                    }
                    if(request[0]=="GET" && path=="/api/session"){var provider=SessionProvider;Reply(stream,200,"application/json",Encoding.UTF8.GetBytes(provider==null?session:provider()));return;}
                    if(request[0]=="POST" && path=="/status"){
                        int length=0;foreach(string line in lines)if(line.StartsWith("Content-Length:",StringComparison.OrdinalIgnoreCase))Int32.TryParse(line.Substring(15).Trim(),out length);
                        if(length<0||length>1024){Reply(stream,400,"text/plain",new byte[0]);return;}
                        byte[] body=new byte[length];int read=0;while(read<length){int count=stream.Read(body,read,length-read);if(count==0)return;read+=count;}
                        Events.Enqueue(Encoding.UTF8.GetString(body).Replace("\r","").Replace("\n",""));Reply(stream,204,"text/plain",new byte[0]);return;
                    }
                    string file=path=="/"||path=="/index.html"?"index.html":path=="/coherent.js"?"coherent.js":null;
                    if(request[0]!="GET" || file==null){Reply(stream,404,"text/plain",new byte[0]);return;}
                    Reply(stream,200,file.EndsWith(".js")?"application/javascript":"text/html; charset=utf-8",File.ReadAllBytes(Path.Combine(root,file)));
                }
            }catch(IOException){}catch(SocketException){}catch(ObjectDisposedException){}}
        }
        static void Reply(Stream stream,int code,string type,byte[] body){string status=code==200?"OK":code==204?"No Content":code==400?"Bad Request":code==409?"Conflict":code==503?"Service Unavailable":"Not Found";byte[] header=Encoding.ASCII.GetBytes("HTTP/1.1 "+code+" "+status+"\r\nContent-Type: "+type+"\r\nContent-Length: "+body.Length+"\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n");stream.Write(header,0,header.Length);stream.Write(body,0,body.Length);}
        public void Dispose(){running=false;listener.Stop();}
    }
}

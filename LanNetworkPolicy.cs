using System;
using System.Collections.Generic;
using System.Globalization;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;

// Local IPv4 policy shared by the host ticket listener and the name-based Join.
// No account service, remote configuration, credentials or fixed server address.
public sealed class LanNetworkPolicy {
    private struct Subnet { public uint Network, Mask; }
    private readonly List<Subnet> subnets = new List<Subnet>();
    private static uint Number(IPAddress ip) {
        byte[] b = ip.GetAddressBytes();
        if (b.Length != 4) throw new ArgumentException("IPv4 is required.");
        return ((uint)b[0] << 24) | ((uint)b[1] << 16) | ((uint)b[2] << 8) | b[3];
    }
    private static bool Private(uint ip) {
        return (ip >> 24) == 10 || (ip >> 20) == 0xAC1 ||
               (ip >> 16) == 0xC0A8 || (ip >> 16) == 0xA9FE;
    }
    public LanNetworkPolicy(string ranges) {
        foreach (string part in (ranges ?? "").Split(new [] {';'}, StringSplitOptions.RemoveEmptyEntries)) {
            string[] item = part.Split('/'); IPAddress ip; int prefix;
            if (item.Length != 2 || !IPAddress.TryParse(item[0], out ip) ||
                ip.AddressFamily != AddressFamily.InterNetwork ||
                !Int32.TryParse(item[1], NumberStyles.None, CultureInfo.InvariantCulture, out prefix) || prefix < 1 || prefix > 32)
                throw new ArgumentException("Invalid local subnet configuration.");
            uint first = Number(ip), mask = UInt32.MaxValue << (32-prefix), last = first | ~mask;
            if ((first & mask) != first) throw new ArgumentException("A subnet must use its network address.");
            if (first == 0x7F000001 && prefix == 32) continue;
            if (!Private(first) || !Private(last) ||
                ((first >> 24) == 10 ? (last >> 24) != 10 :
                 (first >> 20) == 0xAC1 ? (last >> 20) != 0xAC1 : (first >> 16) != (last >> 16)))
                throw new ArgumentException("Public or routed Internet ranges are not supported.");
            subnets.Add(new Subnet { Network=first, Mask=mask });
        }
    }
    public bool Allows(IPAddress ip) {
        if (ip == null || ip.AddressFamily != AddressFamily.InterNetwork) return false;
        uint n = Number(ip);
        if (n == 0x7F000001) return true;
        if (!Private(n)) return false;
        foreach (Subnet range in subnets) {
            uint host=n & ~range.Mask;
            if ((n & range.Mask)==range.Network &&
                (range.Mask==UInt32.MaxValue || (host!=0 && host!=~range.Mask))) return true;
        }
        return false;
    }
    public static string DiscoverLocalSubnets() {
        var result=new SortedSet<string>(StringComparer.Ordinal);
        result.Add("127.0.0.1/32");
        foreach (NetworkInterface nic in NetworkInterface.GetAllNetworkInterfaces()) {
            if (nic.OperationalStatus!=OperationalStatus.Up || nic.NetworkInterfaceType==NetworkInterfaceType.Tunnel ||
                nic.NetworkInterfaceType==NetworkInterfaceType.Loopback) continue;
            string description=(nic.Name+" "+nic.Description).ToLowerInvariant();
            bool virtualLink=false;
            foreach (string word in new [] {"tailscale","zerotier","wireguard","vpn","tap-","tunnel","virtual","vethernet"})
                if(description.Contains(word)) virtualLink=true;
            if(virtualLink) continue;
            foreach (UnicastIPAddressInformation address in nic.GetIPProperties().UnicastAddresses) {
                if(address.Address.AddressFamily!=AddressFamily.InterNetwork || address.IPv4Mask==null) continue;
                uint ip=Number(address.Address), mask=Number(address.IPv4Mask);
                if(!Private(ip) || mask==0) continue;
                int prefix=0; bool zero=false,valid=true;
                for(int bit=31;bit>=0;--bit) {
                    bool set=(mask & (1u<<bit))!=0;
                    if(set) { if(zero) valid=false; ++prefix; } else zero=true;
                }
                if(!valid) continue;
                uint network=ip & mask;
                var b=new [] {(byte)(network>>24),(byte)(network>>16),(byte)(network>>8),(byte)network};
                string range=new IPAddress(b)+"/"+prefix.ToString(CultureInfo.InvariantCulture);
                // Reuse the same boundary validation before publishing to the native server.
                new LanNetworkPolicy(range);
                result.Add(range);
            }
        }
        return String.Join(";",result);
    }
    public static bool IsLocalServer(IPAddress address) {
        return new LanNetworkPolicy(DiscoverLocalSubnets()).Allows(address);
    }
}

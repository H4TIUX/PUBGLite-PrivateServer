## PUBGLite-PrivateServer
Experimental PUBG PC Lite Open Source Private Server.

OG:BG Telegram: https://t.me/ogbattlegrounds
Stable releases are thoroughly stress tested on our public server before every source code release. Staging releases include changes we haven't tested enough, but that work.
To play online with other players, join the Telegram link above. 

Source code is in /native/src :)

## Cross-platform build (boost)
The native server builds on Windows (MSVC via `Build.ps1` or CMake) and on Linux/macOS (GCC/Clang via `cmake -B build-cmake && cmake --build build-cmake`). All former winsock / CNG / kernel32 calls were moved behind header-only boost (asio, uuid, endian, predef); no compiled boost library is needed — only the headers and a threading runtime. SHA-256/HMAC for the signed entry tickets lives in the portable `native/src/net/Digest.h`.

## Running the server (Erangel Solo)
Build from the repository root. You need CMake 3.16+, a C++17 compiler and the Boost 1.71+ headers (Arch/Artix: `pacman -S cmake boost`).

```sh
cmake -B build-cmake
cmake --build build-cmake
./build-cmake/Erangel-LAN-Server --config server.conf
```

No PowerShell or C# is needed: the server issues entry tickets itself. Keep `server.conf` in the repository root, because relative paths (including `RuntimeAssets`) start from its directory. Stop the server with Ctrl+C or SIGTERM; it does not read stdin in this mode, so it can run as a service.

### server.conf
`key=value` lines; lines starting with `#` are comments. An unknown key is an error.

| Key | Default | Meaning |
|---|---|---|
| `port` | `9001` | TCP (entry tickets) and UDP (game). Open both in the firewall. |
| `bind` | `0.0.0.0` | IPv4 address to listen on. |
| `allow` | `lan` | `lan`: private subnets of this machine. `any`: every IPv4 address. Or a list such as `10.0.0.0/8;192.168.1.0/24`. |
| `min_humans` | `1` | Human players needed to start. |
| `bots` | `98` | Number of bots. |
| `late_join_file` | `ErangelLateJoin.ini` | Late entry and flight interval settings. |
| `LITE_CPP_*` | see file | Gameplay switches, passed to the server as environment variables. |

**Warning:** with `allow=any`, anyone who can reach the port gets a ticket. There is no password or player list.

## Joining
Run `Join-Erangel.cmd` and enter the host's IPv4 address, or `address:port`. The client accepts any IPv4 address; the server's `allow` setting decides who gets in.

Under Wine the client needs `wine-mono`. Build it on Linux first (needs `mono`):

```sh
./build-join.sh
wine cmd /c Join-Erangel.cmd -ServerAddress 192.168.1.100:9001
```

Run the game and the client in the same `WINEPREFIX`. Delete `Join-Erangel.exe` or rebuild it after updating the sources.

## Limitations
IPv4 only, Erangel solo only. The Linux server and the Wine client have been tested with stand-ins, not yet with the real game.

## LICENSE NOTICE
Copyright (C) 2026 H4TIUX, Phikill & Tressy

This program is free software: you can redistribute it and/or modify
it under the terms of the GNU Affero General Public License as published
by the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
GNU Affero General Public License for more details.

You should have received a copy of the GNU Affero General Public License
along with this program. If not, see <https://www.gnu.org/licenses/>.

## Support me
XMR (Monero): `47Zi9SA11YMFmMevp6BFaQ3oH3NBH779tYrt3odTpBQ28BKWv7mYPCDihNyuZYU9sbMgbgFXkJpXkahgCp6drc1U5Wmrqpb` \
BTC (Bitcoin): `bc1qdztvwfeuduhprvytzrpdh2cn6tg4t9lgz36es0` \
SOL (Solana/USDC/USDT): `3C6pjLxfZZxQxX5KbF4zTWm2KqDgMfDFMFvHRf8HZWaF`

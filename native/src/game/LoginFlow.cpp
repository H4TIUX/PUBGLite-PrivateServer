#include "game/LoginFlow.h"
#include "game/MatchWeaponSkins.h"
#include "game/MatchWardrobe.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "core/Log.h"

namespace ogbg::game {
namespace {

// FUniqueNetIdRepl::operator<<, research/onlinereplstructs_418.cpp:15-43: an int32 size, then the
// id text as an FString when the id is valid.
std::string readUniqueNetId(net::BitReader& payload) {
    const std::int32_t size = payload.readInt32();
    if (size <= 0) {
        return {};
    }
    return payload.readString();
}

bool isPeriverkaIdentity(const std::string& id) {
    return id.size() >= 38 && id.size() <= 61 && id[36] == '-' &&
           std::all_of(id.begin() + 4, id.begin() + 36, [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
           }) &&
           std::all_of(id.begin() + 37, id.end(), [](char c) {
               return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                      (c >= 'A' && c <= 'Z') || c == '_' || c == '-';
           });
}

}  // namespace

LoginFlow::LoginFlow(net::UeNetConnection& connection, std::string levelName, std::string gameName, bool lateJoinAtTables, unsigned port)
    : connection_(connection),
      replication_(connection,lateJoinAtTables),
      levelName_(std::move(levelName)),
      gameName_(std::move(gameName)), port_(port) {}

const char* LoginFlow::stageName() const {
    switch (stage_) {
    case Stage::AwaitingHello:
        return "awaiting NMT_Hello";
    case Stage::AwaitingLogin:
        return "challenge sent, awaiting NMT_Login";
    case Stage::Welcomed:
        return "welcomed, awaiting NMT_Join";
    case Stage::Joined:
        return "joined";
    case Stage::Rejected:
        return "rejected";
    }
    return "unknown stage";
}

std::string LoginFlow::urlOption(const std::string& url, const std::string& key) {
    const std::string needle = key + "=";
    for (std::size_t at = url.find(needle); at != std::string::npos; at = url.find(needle, at + 1)) {
        if (at != 0 && url[at - 1] != '?' && url[at - 1] != '&') {
            continue;
        }
        // UE travel URLs commonly chain options with '?' as well as '&'.
        const std::size_t end = url.find_first_of("?&", at + needle.size());
        return url.substr(at + needle.size(),
                          end == std::string::npos ? std::string::npos : end - at - needle.size());
    }
    return {};
}

void LoginFlow::onControlMessage(net::UeNetConnection& connection,
                                 net::UeNetConnection::MessageType type, net::BitReader& payload) {
    using net::UeNetConnection;

    switch (type) {
    case UeNetConnection::NMT_Hello: {
        const unsigned endian = payload.readUInt8();
        remoteNetworkVersion_ = payload.readUInt32();
        const std::string token = payload.readString();
        if (payload.isError()) {
            connection.close("malformed NMT_Hello");
            return;
        }
        ogbg::log::info("login", "hello from " + connection.address() + ": endian=" +
                                     std::to_string(endian) + " network version=" +
                                     std::to_string(remoteNetworkVersion_) + " token=" +
                                     (token.empty() ? std::string("<none>") : "<present>"));
        if (stage_ != Stage::AwaitingHello) {
            ogbg::log::warn("login", "NMT_Hello in stage '" + std::string(stageName()) +
                                         "'; the engine would refuse it (IsClientMsgTypeValid)");
            if (stage_ == Stage::AwaitingLogin) {
                // The client retransmits its Hello bunch until it is answered; the challenge is
                // already on its way, so repeat it instead of stalling the dialog.
                sendChallenge();
            }
            return;
        }
        if (!token.empty()) {
            // world_418.cpp:4242-4256: a non-empty token needs the encryption key delegates,
            // which a from-scratch server cannot serve.
            sendFailure("Encryption failure");
            return;
        }
        replication_.onHello();
        if (replication_.hasReplay()) {
            // The captured challenge is what makes the client run its Lite login steps (and
            // register the static guids the actor open bunch later names); our own challenge
            // skips them and the controller channel breaks on an unknown guid.
            stage_ = Stage::AwaitingLogin;
            return;
        }
        sendChallenge();
        break;
    }

    case UeNetConnection::NMT_Login: {
        clientResponse_ = payload.readString();
        const std::vector<unsigned char> urlBytes = payload.readBytearray();
        const std::string uniqueId = readUniqueNetId(payload);
        platformName_ = payload.readString();
        if (payload.isError()) {
            connection.close("malformed NMT_Login");
            return;
        }
        // UTF8_TO_TCHAR stops at the terminator the client appended (world_418.cpp:4291), so the
        // trailing zero byte of the array is not part of the URL.
        requestUrl_.assign(urlBytes.begin(), urlBytes.end());
        const std::size_t terminator = requestUrl_.find('\0');
        if (terminator != std::string::npos) {
            requestUrl_.resize(terminator);
        }

        if (stage_ != Stage::AwaitingLogin) {
            ogbg::log::warn("login", "IsClientMsgTypeValid FAILED for NMT_Login in stage '" +
                                         std::string(stageName()) + "' from " +
                                         connection.address());
            return;
        }
        playerName_ = urlOption(requestUrl_, "Name");
        playerWatchAccount_ = uniqueId.size() <= 256 ? uniqueId : std::string{};
        const bool hasRejoinIdentity = uniqueId.compare(0, 4, "dmr-") == 0;
        const auto observerTicket = urlOption(requestUrl_, "ErangelObserverEntry");
        if (!observerTicket.empty() && !erangelEntryCheck_) {
            sendFailure("Observer access is unavailable.");
            return;
        }
        if (erangelEntryCheck_) {
            if (auto reason = erangelEntryCheck_(urlOption(requestUrl_, "ErangelEntry"), observerTicket); !reason.empty()) {
                sendFailure(reason);
                return;
            }
            if (hasRejoinIdentity && isPeriverkaIdentity(uniqueId)) playerName_ = uniqueId.substr(37);
            else if (playerName_.empty()) playerName_ = urlOption(requestUrl_, "PlayerName");
            ogbg::log::info("login", "Erangel login request from " + playerName_);
        } else if (loginCheck_ && hasRejoinIdentity) {
            if (!isPeriverkaIdentity(uniqueId)) {
                sendFailure("Invalid Periverka player identity.");
                return;
            }
            playerName_ = uniqueId.substr(37);
            if (!loginCheck_(uniqueId.substr(0, 36))) {
                sendFailure("This Periverka seat is unavailable. Wait a moment before rejoining.");
                return;
            }
            ogbg::log::info("login", "Periverka login request from " + playerName_);
        } else if (!loginCheck_ && std::getenv("LITE_CPP_MATCH_ERANGEL_BR") &&
                   hasRejoinIdentity && isPeriverkaIdentity(uniqueId)) {
            playerName_ = uniqueId.substr(37);
            ogbg::log::info("login", "Erangel login request from " + playerName_);
        } else {
            if (loginCheck_ && !loginCheck_({})) {
                sendFailure("The Periverka match is full.");
                return;
            }
            ogbg::log::info("login", "login request from " + connection.address() +
                                         ": url=" + (requestUrl_.empty() ? "<empty>" : requestUrl_.substr(0, requestUrl_.find("?MatchWardrobe="))) +
                                         " userId=" + (uniqueId.empty() ? std::string("Invalid") : uniqueId) +
                                         " platform=" + (platformName_.empty() ? std::string("<none>") : platformName_));
        }
        matchAppearance_ = training::readMatchWardrobe(urlOption(requestUrl_, "MatchWardrobe"), port_);
        connection.setMatchWeaponSkins(training::readMatchWeaponSkins(
            urlOption(requestUrl_, "WeaponSkins"),port_).value_or(training::WeaponSkinSelections{}));
        // AGameModeBase::PreLogin has nothing to check here: no whitelist, no capacity gate, so the
        // join is admitted and the client is welcomed.
        if (replication_.hasReplay()) {
            replication_.onLoginMessage();
            stage_ = Stage::Welcomed;
            return;
        }
        sendWelcome();
        break;
    }

    case UeNetConnection::NMT_GameSpecific: {
        // Lite-specific login chatter; nothing to answer from a from-scratch server.
        break;
    }

    case UeNetConnection::NMT_Netspeed: {
        const std::int32_t rate = payload.readInt32();
        ogbg::log::info("login", "client netspeed is " + std::to_string(rate) + " from " +
                                     connection.address());
        break;
    }

    case UeNetConnection::NMT_Join: {
        if (stage_ != Stage::Welcomed) {
            ogbg::log::debug("login", "NMT_Join received in stage " + std::string(stageName()));
            return;
        }
        stage_ = Stage::Joined;
        ogbg::log::info("login", "join request accepted: " +
                                     (playerName_.empty() ? connection.address() : playerName_) +
                                     " is in the level; opening its player controller channel");
        // A real server would now RunStartPlay and let UActorChannel::ReplicateActor write the
        // bunch. The layout the client accepts is measured, so this replays the engine's own.
        replication_.setPlayerName(playerName_);
        if(ffaJoinPhase_)replication_.setLateJoinAtTables(ffaJoinPhase_());
        replication_.setMatchAppearance(matchAppearance_);
        if (matchAppearance_) ogbg::log::info("startup", "saved match appearance applied to " + playerName_);
        replication_.onJoin();
        break;
    }

    case UeNetConnection::NMT_ActorChannelFailure: {
        // int32 over FArchive is four raw bytes (archive_418.h:453-462).
        const std::int32_t chIndex = payload.readInt32();
        ogbg::log::warn("login", "NMT_ActorChannelFailure(" + std::to_string(chIndex) +
                                     ") from " + connection.address());
        replication_.onChannelFailure(chIndex);
        break;
    }

    case UeNetConnection::NMT_PCSwap: {
        const std::int32_t index = payload.readInt32();
        ogbg::log::info("login",
                        "NMT_PCSwap(" + std::to_string(index) + ") from " + connection.address() +
                            ": the client swapped its local player controller for the replicated "
                            "one, so its connection is USOCK_Open (netconnection_418.cpp:1969-1999)");
        break;
    }

    case UeNetConnection::NMT_DebugText: {
        ogbg::log::info("login", "client debug text from " + connection.address() + ": " +
                                     payload.readString());
        break;
    }

    case UeNetConnection::NMT_SecurityViolation: {
        ogbg::log::error("login", "security violation from " + connection.address() + ": " +
                                      payload.readString());
        break;
    }

    default: {
        ogbg::log::warn("login", "unexpected control message " +
                                     std::string(net::UeNetConnection::messageName(type)) +
                                     " from " + connection.address() + " ignored");
        break;
    }
    }
}

void LoginFlow::sendChallenge() {
    // Connection->Challenge = FString::Printf(TEXT("%08X"), FPlatformTime::Cycles()), then
    // SetExpectedClientLoginMsgType(NMT_Login) and FlushNet (world_418.cpp:4535-4555).
    char text[16];
    std::snprintf(text, sizeof(text), "%08X", static_cast<unsigned>(++challengeCounter_));
    const std::string challenge(text);

    // Deliberately not flushed here: ReceivedPacket appends SendAck to the very send buffer the
    // reply was written to before FlushNet runs (netconnection_418.cpp:1337), so the client expects
    // the challenge bunch and the ack of its Hello in one datagram.
    connection_.queueControlMessage(net::UeNetConnection::NMT_Challenge,
                                    [&challenge](net::BitWriter& writer) {
                                        writer.writeString(challenge);
                                    });
    stage_ = Stage::AwaitingLogin;
    ogbg::log::info("login", "challenge " + challenge + " sent to " + connection_.address() +
                                 "; waiting for NMT_Login");
}

void LoginFlow::sendWelcome() {
    // WelcomePlayer: LevelName = the current level's package path, GameName = the game mode class's
    // GetPathName(), RedirectURL stays empty (world_418.cpp:4108-4130).
    connection_.queueControlMessage(net::UeNetConnection::NMT_Welcome,
                                    [this](net::BitWriter& writer) {
                                        writer.writeString(levelName_);
                                        writer.writeString(gameName_);
                                        writer.writeString({});
                                    });
    stage_ = Stage::Welcomed;
    ogbg::log::info("login", "welcomed " + connection_.address() + " into " + levelName_ + " with " +
                                 gameName_);
}

void LoginFlow::sendFailure(const std::string& reason) {
    connection_.queueControlMessage(net::UeNetConnection::NMT_Failure,
                                    [&reason](net::BitWriter& writer) {
                                        writer.writeString(reason);
                                    });
    stage_ = Stage::Rejected;
    ogbg::log::warn("login", "NMT_Failure sent to " + connection_.address() + ": " + reason);
}

}  // namespace ogbg::game

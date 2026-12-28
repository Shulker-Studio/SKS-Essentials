#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class Player;

namespace sks::essentials {

class EssentialsConfigManager;
class RankBridge;
class TeleportEngine;

enum class TpaKind : uint8_t {
    ToTarget = 0,
    HereToSender,
};

struct IncomingTpaInfo {
    uint64_t    id               = 0;
    TpaKind     kind             = TpaKind::ToTarget;
    std::string senderName;
    int         remainingSeconds = 0;
};

class TpaManager {
public:
    TpaManager(EssentialsConfigManager const& config, RankBridge const& rankBridge, TeleportEngine& teleportEngine);

    bool sendRequest(Player& sender, std::string_view targetName, TpaKind kind);
    bool acceptRequest(Player& target, std::optional<std::string_view> selector);
    bool denyRequest(Player& target, std::optional<std::string_view> selector);

    bool acceptById(std::string_view targetXuid, uint64_t requestId);
    bool denyById(std::string_view targetXuid, uint64_t requestId);

    [[nodiscard]] std::vector<IncomingTpaInfo> listIncomingRequests(std::string_view targetXuid) const;

    void clear();

private:
    using SteadyClock = std::chrono::steady_clock;

    struct TpaRequest {
        uint64_t                id = 0;
        TpaKind                 kind = TpaKind::ToTarget;
        std::string             senderXuid;
        std::string             senderName;
        std::string             targetXuid;
        std::string             targetName;
        SteadyClock::time_point expiresAt{};
    };

    void                         purgeExpired(SteadyClock::time_point now);
    std::optional<TpaRequest>    takeMatchingRequest(std::string_view targetXuid, std::optional<std::string_view> selector);
    std::optional<TpaRequest>    takeRequestById(std::string_view targetXuid, uint64_t requestId);
    bool                         executeAccept(TpaRequest req, Player& target);

    EssentialsConfigManager const&                         mConfig;
    RankBridge const&                                      mRankBridge;
    TeleportEngine&                                        mTeleportEngine;
    uint64_t                                               mNextId = 0;
    std::vector<TpaRequest>                                mPending;
    std::unordered_map<std::string, SteadyClock::time_point> mLastRequestAt;
};

} // namespace sks::essentials

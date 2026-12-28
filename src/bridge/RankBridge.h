#pragma once

#include "ll/api/event/ListenerBase.h"

#include <memory>
#include <mutex>
#include <string_view>

class Player;

#if __has_include("sks/ranks/IRankService.h")
#define SKS_ESSENTIALS_HAS_RANKS_API 1
namespace sks::ranks {
class IRankService;
}
#else
#define SKS_ESSENTIALS_HAS_RANKS_API 0
#endif

namespace sks::essentials {

class EssentialsConfigManager;

class RankBridge {
public:
    static constexpr bool isApiHeaderAvailable() noexcept { return SKS_ESSENTIALS_HAS_RANKS_API != 0; }

    explicit RankBridge(EssentialsConfigManager const& config);
    ~RankBridge() = default;

    RankBridge(RankBridge const&)            = delete;
    RankBridge(RankBridge&&)                 = delete;
    RankBridge& operator=(RankBridge const&) = delete;
    RankBridge& operator=(RankBridge&&)      = delete;

    void subscribe();
    void unsubscribe();

    [[nodiscard]] bool isConnected() const;

    // Generic helpers with graceful fallback to EssentialsConfig & vanilla OP
    [[nodiscard]] bool
    hasPermission(Player const& player, std::string_view node, bool defaultForPlayer, bool opDefault = true) const;
    [[nodiscard]] int getInt(std::string_view xuid, std::string_view node, int fallback, int minValue = 0) const;

    // Typed helpers for Home / Warp / Spawn / Teleport bypass
    [[nodiscard]] bool canUseHome(Player const& player) const;
    [[nodiscard]] bool canSetHome(Player const& player) const;
    [[nodiscard]] bool canDeleteHome(Player const& player) const;
    [[nodiscard]] bool canListHomes(Player const& player) const;
    [[nodiscard]] bool canListOtherHomes(Player const& player) const;
    [[nodiscard]] int  getHomeMax(std::string_view xuid) const;
    [[nodiscard]] int  getHomeCooldown(std::string_view xuid) const;
    [[nodiscard]] int  getHomeWarmup(std::string_view xuid) const;

    [[nodiscard]] bool canUseWarp(Player const& player) const;
    [[nodiscard]] bool canListWarps(Player const& player) const;
    [[nodiscard]] bool canSetWarp(Player const& player) const;
    [[nodiscard]] bool canDeleteWarp(Player const& player) const;
    [[nodiscard]] bool canManageWarp(Player const& player) const;
    [[nodiscard]] int  getWarpCooldown(std::string_view xuid) const;
    [[nodiscard]] int  getWarpWarmup(std::string_view xuid) const;

    [[nodiscard]] bool canUseSpawn(Player const& player) const;
    [[nodiscard]] bool canSetSpawn(Player const& player) const;
    [[nodiscard]] int  getSpawnCooldown(std::string_view xuid) const;
    [[nodiscard]] int  getSpawnWarmup(std::string_view xuid) const;

    [[nodiscard]] bool canUseTpa(Player const& player) const;
    [[nodiscard]] bool canUseTpaHere(Player const& player) const;
    [[nodiscard]] bool canUseTpAccept(Player const& player) const;
    [[nodiscard]] bool canUseTpDeny(Player const& player) const;
    [[nodiscard]] int  getTpaCooldown(std::string_view xuid) const;
    [[nodiscard]] int  getTpaWarmup(std::string_view xuid) const;

    [[nodiscard]] bool canUseBack(Player const& player) const;
    [[nodiscard]] int  getBackCooldown(std::string_view xuid) const;
    [[nodiscard]] int  getBackWarmup(std::string_view xuid) const;

    [[nodiscard]] bool canUseRtp(Player const& player) const;
    [[nodiscard]] int  getRtpCooldown(std::string_view xuid) const;
    [[nodiscard]] int  getRtpWarmup(std::string_view xuid) const;
    [[nodiscard]] int  getRtpMinDistance(std::string_view xuid) const;
    [[nodiscard]] int  getRtpMaxDistance(std::string_view xuid) const;
    [[nodiscard]] int  getRtpMaxTries(std::string_view xuid) const;

    [[nodiscard]] bool canUseNick(Player const& player) const;
    [[nodiscard]] bool canUseNickOthers(Player const& player) const;
    [[nodiscard]] bool canUseHat(Player const& player) const;
    [[nodiscard]] bool canUseHeal(Player const& player) const;
    [[nodiscard]] bool canUseHealOthers(Player const& player) const;
    [[nodiscard]] int  getHealCooldown(std::string_view xuid) const;
    [[nodiscard]] bool canUseFeed(Player const& player) const;
    [[nodiscard]] bool canUseFeedOthers(Player const& player) const;
    [[nodiscard]] int  getFeedCooldown(std::string_view xuid) const;
    [[nodiscard]] bool canUseTrash(Player const& player) const;
    [[nodiscard]] bool canUseSuicide(Player const& player) const;

    [[nodiscard]] bool canBypassCooldown(Player const& player) const;
    [[nodiscard]] bool canBypassWarmup(Player const& player) const;

private:
    EssentialsConfigManager const& mConfig;
#if SKS_ESSENTIALS_HAS_RANKS_API
    mutable std::mutex                        mMutex;
    std::shared_ptr<sks::ranks::IRankService> mRankService;
    ll::event::ListenerPtr                    mSubscription;
#endif
};

} // namespace sks::essentials

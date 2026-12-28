#include "bridge/RankBridge.h"

#include "config/EssentialsConfig.h"

#include "mc/world/actor/player/Player.h"

#if SKS_ESSENTIALS_HAS_RANKS_API
#include "sks/ranks/IRankService.h"
#include "sks/ranks/RankTypes.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/service/ServiceManager.h"
#endif

#include <algorithm>
#include <string>

namespace sks::essentials {

namespace {

#if SKS_ESSENTIALS_HAS_RANKS_API
constexpr std::string_view kOwnerMod = "SKS-Essentials";

void registerAllKnownNodes(sks::ranks::IRankService& svc, EssentialsConfig const& cfg) {
    auto regBool = [&](std::string_view node, bool defaultVal) {
        svc.registerKnownNode(node, sks::ranks::NodeType::Bool, defaultVal ? "true" : "false", kOwnerMod);
    };
    auto regInt = [&](std::string_view node, int defaultVal) {
        svc.registerKnownNode(node, sks::ranks::NodeType::Int, std::to_string(defaultVal), kOwnerMod);
    };

    // Home
    regBool("sks.essentials.command.home", true);
    regBool("sks.essentials.command.sethome", true);
    regBool("sks.essentials.command.delhome", true);
    regBool("sks.essentials.command.homes", true);
    regBool("sks.essentials.command.homes.others", false);
    regInt("sks.essentials.home.max", cfg.home.defaultMax);
    regInt("sks.essentials.home.cooldown", cfg.home.cooldown);
    regInt("sks.essentials.home.warmup", cfg.home.warmup);

    // Warp
    regBool("sks.essentials.command.warp", true);
    regBool("sks.essentials.command.warps", true);
    regBool("sks.essentials.command.setwarp", false);
    regBool("sks.essentials.command.delwarp", false);
    regInt("sks.essentials.warp.cooldown", cfg.warp.cooldown);
    regInt("sks.essentials.warp.warmup", cfg.warp.warmup);

    // Spawn
    regBool("sks.essentials.command.spawn", true);
    regBool("sks.essentials.command.setspawn", false);
    regInt("sks.essentials.spawn.cooldown", cfg.spawn.cooldown);
    regInt("sks.essentials.spawn.warmup", cfg.spawn.warmup);

    // TPA
    regBool("sks.essentials.command.tpa", true);
    regBool("sks.essentials.command.tpahere", true);
    regBool("sks.essentials.command.tpaccept", true);
    regBool("sks.essentials.command.tpdeny", true);
    regInt("sks.essentials.tpa.cooldown", cfg.tpa.cooldown);
    regInt("sks.essentials.tpa.warmup", cfg.tpa.warmup);

    // Back
    regBool("sks.essentials.command.back", true);
    regInt("sks.essentials.back.cooldown", cfg.back.cooldown);
    regInt("sks.essentials.back.warmup", cfg.back.warmup);

    // RTP
    regBool("sks.essentials.command.rtp", true);
    regInt("sks.essentials.rtp.cooldown", cfg.rtp.cooldown);
    regInt("sks.essentials.rtp.warmup", cfg.rtp.warmup);
    regInt("sks.essentials.rtp.min_distance", cfg.rtp.minDistance);
    regInt("sks.essentials.rtp.max_distance", cfg.rtp.maxDistance);
    regInt("sks.essentials.rtp.max_tries", cfg.rtp.maxTries);

    // Utilities
    regBool("sks.essentials.command.nick", true);
    regBool("sks.essentials.command.nick.others", false);
    regBool("sks.essentials.command.hat", true);
    regBool("sks.essentials.command.heal", false);
    regBool("sks.essentials.command.heal.others", false);
    regInt("sks.essentials.heal.cooldown", cfg.heal.cooldown);
    regBool("sks.essentials.command.feed", false);
    regBool("sks.essentials.command.feed.others", false);
    regInt("sks.essentials.feed.cooldown", cfg.feed.cooldown);
    regBool("sks.essentials.command.trash", true);
    regBool("sks.essentials.command.suicide", true);

    // Teleport bypass
    regBool("sks.essentials.teleport.bypass_cooldown", false);
    regBool("sks.essentials.teleport.bypass_warmup", false);
}
#endif

} // namespace

RankBridge::RankBridge(EssentialsConfigManager const& config) : mConfig(config) {}

void RankBridge::subscribe() {
#if SKS_ESSENTIALS_HAS_RANKS_API
    try {
        auto listener = ll::service::ServiceManager::getInstance().subscribeService<sks::ranks::IRankService>(
            [this](std::shared_ptr<sks::ranks::IRankService> const& service) {
                std::shared_ptr<sks::ranks::IRankService> oldService;
                {
                    std::lock_guard lock{mMutex};
                    oldService   = std::move(mRankService);
                    mRankService = service;
                }
                oldService.reset();
                if (!service) {
                    return;
                }
                try {
                    registerAllKnownNodes(*service, mConfig.get());
                } catch (...) {}
            }
        );
        std::lock_guard lock{mMutex};
        mSubscription = std::move(listener);
    } catch (...) {}
#endif
}

void RankBridge::unsubscribe() {
#if SKS_ESSENTIALS_HAS_RANKS_API
    ll::event::ListenerPtr                    listener;
    std::shared_ptr<sks::ranks::IRankService> oldService;
    {
        std::lock_guard lock{mMutex};
        listener   = std::move(mSubscription);
        oldService = std::move(mRankService);
    }
    oldService.reset();
    if (listener) {
        try {
            ll::event::EventBus::getInstance().removeListener(listener);
        } catch (...) {}
    }
#endif
}

bool RankBridge::isConnected() const {
#if SKS_ESSENTIALS_HAS_RANKS_API
    std::lock_guard lock{mMutex};
    return mRankService != nullptr;
#else
    return false;
#endif
}

bool RankBridge::hasPermission(
    Player const&    player,
    std::string_view node,
    bool             defaultForPlayer,
    bool             opDefault
) const {
    bool const fallback = defaultForPlayer || (opDefault && player.isOperator());
#if SKS_ESSENTIALS_HAS_RANKS_API
    std::shared_ptr<sks::ranks::IRankService> svc;
    {
        std::lock_guard lock{mMutex};
        svc = mRankService;
    }
    if (!svc) {
        return fallback;
    }
    try {
        if (auto val = svc->getBool(player.getXuid(), node); val.has_value()) {
            return *val;
        }
        return fallback;
    } catch (...) {
        return fallback;
    }
#else
    static_cast<void>(node);
    return fallback;
#endif
}

int RankBridge::getInt(std::string_view xuid, std::string_view node, int fallback, int minValue) const {
    int const safeFallback = std::max(minValue, fallback);
#if SKS_ESSENTIALS_HAS_RANKS_API
    std::shared_ptr<sks::ranks::IRankService> svc;
    {
        std::lock_guard lock{mMutex};
        svc = mRankService;
    }
    if (!svc) {
        return safeFallback;
    }
    try {
        if (auto val = svc->getInt(xuid, node); val.has_value()) {
            return std::max(minValue, *val);
        }
        return safeFallback;
    } catch (...) {
        return safeFallback;
    }
#else
    static_cast<void>(xuid);
    static_cast<void>(node);
    return safeFallback;
#endif
}

bool RankBridge::canUseHome(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.home", true);
}

bool RankBridge::canSetHome(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.sethome", true);
}

bool RankBridge::canDeleteHome(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.delhome", true);
}

bool RankBridge::canListHomes(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.homes", true);
}

bool RankBridge::canListOtherHomes(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.homes.others", false, true);
}

int RankBridge::getHomeMax(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.home.max", mConfig.get().home.defaultMax, 0);
}

int RankBridge::getHomeCooldown(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.home.cooldown", mConfig.get().home.cooldown, 0);
}

int RankBridge::getHomeWarmup(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.home.warmup", mConfig.get().home.warmup, 0);
}

bool RankBridge::canUseWarp(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.warp", true);
}

bool RankBridge::canListWarps(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.warps", true);
}

bool RankBridge::canSetWarp(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.setwarp", false, true);
}

bool RankBridge::canDeleteWarp(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.delwarp", false, true);
}

bool RankBridge::canManageWarp(Player const& player) const {
    return canSetWarp(player) || canDeleteWarp(player);
}

int RankBridge::getWarpCooldown(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.warp.cooldown", mConfig.get().warp.cooldown, 0);
}

int RankBridge::getWarpWarmup(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.warp.warmup", mConfig.get().warp.warmup, 0);
}

bool RankBridge::canUseSpawn(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.spawn", true);
}

bool RankBridge::canSetSpawn(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.setspawn", false, true);
}

int RankBridge::getSpawnCooldown(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.spawn.cooldown", mConfig.get().spawn.cooldown, 0);
}

int RankBridge::getSpawnWarmup(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.spawn.warmup", mConfig.get().spawn.warmup, 0);
}

bool RankBridge::canUseTpa(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.tpa", true);
}

bool RankBridge::canUseTpaHere(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.tpahere", true);
}

bool RankBridge::canUseTpAccept(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.tpaccept", true);
}

bool RankBridge::canUseTpDeny(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.tpdeny", true);
}

int RankBridge::getTpaCooldown(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.tpa.cooldown", mConfig.get().tpa.cooldown, 0);
}

int RankBridge::getTpaWarmup(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.tpa.warmup", mConfig.get().tpa.warmup, 0);
}

bool RankBridge::canUseBack(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.back", true);
}

int RankBridge::getBackCooldown(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.back.cooldown", mConfig.get().back.cooldown, 0);
}

int RankBridge::getBackWarmup(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.back.warmup", mConfig.get().back.warmup, 0);
}

bool RankBridge::canUseRtp(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.rtp", true);
}

int RankBridge::getRtpCooldown(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.rtp.cooldown", mConfig.get().rtp.cooldown, 0);
}

int RankBridge::getRtpWarmup(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.rtp.warmup", mConfig.get().rtp.warmup, 0);
}

int RankBridge::getRtpMinDistance(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.rtp.min_distance", mConfig.get().rtp.minDistance, 0);
}

int RankBridge::getRtpMaxDistance(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.rtp.max_distance", mConfig.get().rtp.maxDistance, 0);
}

int RankBridge::getRtpMaxTries(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.rtp.max_tries", mConfig.get().rtp.maxTries, 1);
}

bool RankBridge::canUseNick(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.nick", true);
}

bool RankBridge::canUseNickOthers(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.nick.others", false, true);
}

bool RankBridge::canUseHat(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.hat", true);
}

bool RankBridge::canUseHeal(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.heal", false, true);
}

bool RankBridge::canUseHealOthers(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.heal.others", false, true);
}

int RankBridge::getHealCooldown(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.heal.cooldown", mConfig.get().heal.cooldown, 0);
}

bool RankBridge::canUseFeed(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.feed", false, true);
}

bool RankBridge::canUseFeedOthers(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.feed.others", false, true);
}

int RankBridge::getFeedCooldown(std::string_view xuid) const {
    return getInt(xuid, "sks.essentials.feed.cooldown", mConfig.get().feed.cooldown, 0);
}

bool RankBridge::canUseTrash(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.trash", true);
}

bool RankBridge::canUseSuicide(Player const& player) const {
    return hasPermission(player, "sks.essentials.command.suicide", true);
}

bool RankBridge::canBypassCooldown(Player const& player) const {
    return hasPermission(player, "sks.essentials.teleport.bypass_cooldown", false, true);
}

bool RankBridge::canBypassWarmup(Player const& player) const {
    return hasPermission(player, "sks.essentials.teleport.bypass_warmup", false, true);
}

} // namespace sks::essentials

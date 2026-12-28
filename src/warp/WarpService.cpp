#include "warp/WarpService.h"

#include "bridge/RankBridge.h"
#include "config/EssentialsConfig.h"
#include "home/HomeService.h"
#include "teleport/TeleportEngine.h"

#include "mc/world/actor/player/Player.h"

#include "fmt/format.h"

#include <cmath>
#include <string>

namespace sks::essentials {

namespace {

std::string tr(EssentialsConfigManager const& cfg, std::string_view key, std::string_view locale) {
    return cfg.translate(key, locale);
}

std::string fmt1(std::string_view tmpl, std::string const& a) {
    try {
        return fmt::vformat(tmpl, fmt::make_format_args(a));
    } catch (...) {
        return std::string{tmpl};
    }
}

std::string fmt4(
    std::string_view   tmpl,
    std::string const& a,
    std::string const& b,
    std::string const& c,
    std::string const& d
) {
    try {
        return fmt::vformat(tmpl, fmt::make_format_args(a, b, c, d));
    } catch (...) {
        return std::string{tmpl};
    }
}

std::string fmt5(
    std::string_view   tmpl,
    std::string const& a,
    std::string const& b,
    std::string const& c,
    std::string const& d,
    std::string const& e
) {
    try {
        return fmt::vformat(tmpl, fmt::make_format_args(a, b, c, d, e));
    } catch (...) {
        return std::string{tmpl};
    }
}

std::string dimensionLabel(EssentialsConfigManager const& cfg, int32_t dimId, std::string_view locale) {
    switch (dimId) {
    case 0:
        return tr(cfg, "essentials.dim.overworld", locale);
    case 1:
        return tr(cfg, "essentials.dim.nether", locale);
    case 2:
        return tr(cfg, "essentials.dim.end", locale);
    default:
        return fmt1(tr(cfg, "essentials.dim.custom", locale), std::to_string(dimId));
    }
}

void sendTeleportOutcomeMessage(
    EssentialsConfigManager const& cfg,
    std::string_view               xuid,
    TeleportOutcome                outcome,
    int                            remainingCooldownSec
) {
    auto* player = TeleportEngine::findOnlinePlayer(xuid);
    if (player == nullptr) {
        return;
    }
    auto const locale = player->getLocaleCode();
    switch (outcome) {
    case TeleportOutcome::Success:
        player->sendMessage(tr(cfg, "essentials.tp.success", locale));
        break;
    case TeleportOutcome::Busy:
        player->sendMessage(tr(cfg, "essentials.tp.busy", locale));
        break;
    case TeleportOutcome::OnCooldown:
        player->sendMessage(fmt1(tr(cfg, "essentials.tp.cooldown", locale), std::to_string(remainingCooldownSec)));
        break;
    case TeleportOutcome::CanceledMove:
        player->sendMessage(tr(cfg, "essentials.tp.canceled_move", locale));
        break;
    case TeleportOutcome::CanceledDamage:
        player->sendMessage(tr(cfg, "essentials.tp.canceled_damage", locale));
        break;
    case TeleportOutcome::PlayerDead:
        player->sendMessage(tr(cfg, "essentials.tp.canceled_dead", locale));
        break;
    case TeleportOutcome::Aborted:
        player->sendMessage(tr(cfg, "essentials.tp.aborted", locale));
        break;
    case TeleportOutcome::InvalidTarget:
        player->sendMessage(tr(cfg, "essentials.tp.invalid_target", locale));
        break;
    case TeleportOutcome::NoSafePos:
        player->sendMessage(tr(cfg, "essentials.tp.no_safe_pos", locale));
        break;
    case TeleportOutcome::Timeout:
        player->sendMessage(tr(cfg, "essentials.tp.timeout", locale));
        break;
    case TeleportOutcome::PlayerOffline:
        break;
    }
}

} // namespace

WarpService::WarpService(
    EssentialsConfigManager const& config,
    EssentialsRepository&          repository,
    RankBridge const&              rankBridge,
    TeleportEngine&                teleportEngine
)
: mConfig(config),
  mRepository(repository),
  mRankBridge(rankBridge),
  mTeleportEngine(teleportEngine) {}

std::vector<WarpRecord> WarpService::listWarps() const { return mRepository.listWarps(); }

std::optional<WarpRecord> WarpService::getWarp(std::string_view name) const { return mRepository.getWarp(name); }

bool WarpService::setWarp(Player& player, std::string_view name) {
    auto const locale = player.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.warp.enabled) {
        player.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canSetWarp(player)) {
        player.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }
    if (player.isDead()) {
        player.sendMessage(tr(mConfig, "essentials.common.player_dead", locale));
        return false;
    }
    if (!HomeService::validateName(name)) {
        player.sendMessage(tr(mConfig, "essentials.common.invalid_name", locale));
        return false;
    }

    Location const loc = TeleportEngine::captureLocation(player);
    mRepository.upsertWarp(
        WarpRecord{
            .name      = std::string{name},
            .location  = loc,
            .createdBy = player.getXuid(),
            .updatedAt = EssentialsRepository::nowUnixSeconds(),
        }
    );

    player.sendMessage(fmt5(
        tr(mConfig, "essentials.warp.set.success", locale),
        std::string{name},
        dimensionLabel(mConfig, loc.dimId, locale),
        std::to_string(static_cast<int>(std::lround(loc.x))),
        std::to_string(static_cast<int>(std::lround(loc.y))),
        std::to_string(static_cast<int>(std::lround(loc.z)))
    ));
    return true;
}

bool WarpService::deleteWarp(Player& player, std::string_view name) {
    auto const locale = player.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.warp.enabled) {
        player.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canDeleteWarp(player)) {
        player.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }

    if (!mRepository.deleteWarp(name)) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.warp.not_found", locale), std::string{name}));
        return false;
    }
    player.sendMessage(fmt1(tr(mConfig, "essentials.warp.del.success", locale), std::string{name}));
    return true;
}

bool WarpService::teleportWarp(Player& player, std::string_view name) {
    auto const locale = player.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.warp.enabled) {
        player.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canUseWarp(player)) {
        player.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }

    auto const rec = mRepository.getWarp(name);
    if (!rec.has_value()) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.warp.not_found", locale), std::string{name}));
        return false;
    }

    auto const xuid        = player.getXuid();
    int const  cooldownSec = mRankBridge.canBypassCooldown(player) ? 0 : mRankBridge.getWarpCooldown(xuid);
    int const  warmupSec   = mRankBridge.canBypassWarmup(player) ? 0 : mRankBridge.getWarpWarmup(xuid);

    bool const started = mTeleportEngine.requestTeleport(
        TeleportRequest{
            .playerXuid        = xuid,
            .cooldownOwnerXuid = xuid,
            .cooldownKey       = "warp",
            .reason            = "warp",
            .target            = rec->location,
            .warmupSeconds     = warmupSec,
            .cooldownSeconds   = cooldownSec,
            .cancelOnMove      = cfg.teleport.defaultCancelOnMove,
            .cancelOnDamage    = cfg.teleport.defaultCancelOnDamage,
            .onFinish =
                [&cfgRef = mConfig, targetXuid = xuid](TeleportOutcome outcome, int remainingSec) {
                    sendTeleportOutcomeMessage(cfgRef, targetXuid, outcome, remainingSec);
                },
        }
    );
    if (started && warmupSec > 0) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.tp.warmup_start", locale), std::to_string(warmupSec)));
    }
    return started;
}

std::optional<Location> WarpService::getSpawn() const { return mRepository.getSpawn(); }

bool WarpService::setSpawn(Player& player) {
    auto const locale = player.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.spawn.enabled) {
        player.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canSetSpawn(player)) {
        player.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }
    if (player.isDead()) {
        player.sendMessage(tr(mConfig, "essentials.common.player_dead", locale));
        return false;
    }

    Location const loc = TeleportEngine::captureLocation(player);
    mRepository.setSpawn(loc);
    player.sendMessage(fmt4(
        tr(mConfig, "essentials.spawn.set.success", locale),
        dimensionLabel(mConfig, loc.dimId, locale),
        std::to_string(static_cast<int>(std::lround(loc.x))),
        std::to_string(static_cast<int>(std::lround(loc.y))),
        std::to_string(static_cast<int>(std::lround(loc.z)))
    ));
    return true;
}

bool WarpService::teleportSpawn(Player& player) {
    auto const locale = player.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.spawn.enabled) {
        player.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canUseSpawn(player)) {
        player.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }

    auto const spawn = mRepository.getSpawn();
    if (!spawn.has_value()) {
        player.sendMessage(tr(mConfig, "essentials.spawn.not_set", locale));
        return false;
    }

    auto const xuid        = player.getXuid();
    int const  cooldownSec = mRankBridge.canBypassCooldown(player) ? 0 : mRankBridge.getSpawnCooldown(xuid);
    int const  warmupSec   = mRankBridge.canBypassWarmup(player) ? 0 : mRankBridge.getSpawnWarmup(xuid);

    bool const started = mTeleportEngine.requestTeleport(
        TeleportRequest{
            .playerXuid        = xuid,
            .cooldownOwnerXuid = xuid,
            .cooldownKey       = "spawn",
            .reason            = "spawn",
            .target            = *spawn,
            .warmupSeconds     = warmupSec,
            .cooldownSeconds   = cooldownSec,
            .cancelOnMove      = cfg.teleport.defaultCancelOnMove,
            .cancelOnDamage    = cfg.teleport.defaultCancelOnDamage,
            .onFinish =
                [&cfgRef = mConfig, targetXuid = xuid](TeleportOutcome outcome, int remainingSec) {
                    sendTeleportOutcomeMessage(cfgRef, targetXuid, outcome, remainingSec);
                },
        }
    );
    if (started && warmupSec > 0) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.tp.warmup_start", locale), std::to_string(warmupSec)));
    }
    return started;
}

} // namespace sks::essentials

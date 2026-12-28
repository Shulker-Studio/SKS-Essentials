#include "back/BackService.h"

#include "bridge/RankBridge.h"
#include "config/EssentialsConfig.h"
#include "sks/essentials/PreTeleportEvent.h"
#include "storage/EssentialsRepository.h"
#include "teleport/TeleportEngine.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerDieEvent.h"
#include "ll/api/service/Bedrock.h"

#include "mc/world/actor/player/Player.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/ChunkPos.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/dimension/Dimension.h"
#include "mc/world/level/dimension/DimensionHeightRange.h"
#include "mc/world/level/dimension/DimensionType.h"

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

void sendOutcomeMessage(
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

BackService::BackService(
    EssentialsConfigManager const& config,
    EssentialsRepository&          repository,
    RankBridge const&              rankBridge,
    TeleportEngine&                teleportEngine
)
: mConfig(config),
  mRepository(repository),
  mRankBridge(rankBridge),
  mTeleportEngine(teleportEngine) {}

BackService::~BackService() { stop(); }

void BackService::start() {
    auto& bus = ll::event::EventBus::getInstance();

    if (!mDieListener) {
        mDieListener = bus.emplaceListener<ll::event::player::PlayerDieEvent>(
            [this](ll::event::player::PlayerDieEvent& ev) {
                auto& player = ev.self();
                if (player.isSimulated()) {
                    return;
                }
                auto const xuid = player.getXuid();
                if (xuid.empty()) {
                    return;
                }
                mRepository.upsertBack(
                    BackRecord{
                        .xuid      = xuid,
                        .location  = TeleportEngine::captureLocation(player),
                        .reason    = "death",
                        .updatedAt = EssentialsRepository::nowUnixSeconds(),
                    }
                );
            },
            ll::event::EventPriority::Normal
        );
    }

    if (!mPreTeleportListener) {
        // Record ALL teleports including reason == "back" to support A <-> B round-trips.
        mPreTeleportListener = bus.emplaceListener<PreTeleportEvent>(
            [this](PreTeleportEvent& ev) {
                if (ev.xuid().empty()) {
                    return;
                }
                mRepository.upsertBack(
                    BackRecord{
                        .xuid      = ev.xuid(),
                        .location  = ev.origin(),
                        .reason    = ev.reason(),
                        .updatedAt = EssentialsRepository::nowUnixSeconds(),
                    }
                );
            },
            ll::event::EventPriority::Normal
        );
    }
}

void BackService::stop() {
    auto& bus = ll::event::EventBus::getInstance();
    if (mDieListener) {
        try {
            bus.removeListener(mDieListener);
        } catch (...) {}
        mDieListener.reset();
    }
    if (mPreTeleportListener) {
        try {
            bus.removeListener(mPreTeleportListener);
        } catch (...) {}
        mPreTeleportListener.reset();
    }
}

bool BackService::teleportBack(Player& player) {
    auto const locale = player.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.back.enabled) {
        player.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canUseBack(player)) {
        player.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }
    if (player.isDead()) {
        player.sendMessage(tr(mConfig, "essentials.common.player_dead", locale));
        return false;
    }

    auto const xuid = player.getXuid();
    auto const rec  = mRepository.getBack(xuid);
    if (!rec.has_value()) {
        player.sendMessage(tr(mConfig, "essentials.back.empty", locale));
        return false;
    }

    Location target = rec->location;

    // Void-death protection: avoid teleporting below dimension minimum height.
    int minY = (target.dimId == 0) ? -64 : 0;
    std::shared_ptr<Dimension> dim;
    if (auto level = ll::service::getLevel(); level) {
        dim = level->getOrCreateDimension(DimensionType{target.dimId}).lock();
        if (dim) {
            minY = static_cast<int>(dim->mHeightRange->mMin);
        }
    }
    if (target.y < static_cast<float>(minY)) {
        bool adjusted = false;
        if (dim) {
            auto const& region = dim->getBlockSourceFromMainChunkSource();
            int const   bx     = static_cast<int>(std::floor(target.x));
            int const   bz     = static_cast<int>(std::floor(target.z));
            if (region.hasChunk(ChunkPos{BlockPos{bx, 0, bz}}, true)) {
                if (auto safe = TeleportEngine::findSafeY(region, target.dimId, bx, bz, target.yaw, target.pitch);
                    safe.has_value()) {
                    target   = *safe;
                    adjusted = true;
                }
            }
        }
        if (adjusted) {
            player.sendMessage(tr(mConfig, "essentials.back.void_adjusted", locale));
        } else {
            player.sendMessage(tr(mConfig, "essentials.back.void_unsafe", locale));
            return false;
        }
    }

    int const cooldownSec = mRankBridge.canBypassCooldown(player) ? 0 : mRankBridge.getBackCooldown(xuid);
    int const warmupSec   = mRankBridge.canBypassWarmup(player) ? 0 : mRankBridge.getBackWarmup(xuid);

    bool const started = mTeleportEngine.requestTeleport(
        TeleportRequest{
            .playerXuid        = xuid,
            .cooldownOwnerXuid = xuid,
            .cooldownKey       = "back",
            .reason            = "back",
            .target            = target,
            .warmupSeconds     = warmupSec,
            .cooldownSeconds   = cooldownSec,
            .cancelOnMove      = cfg.teleport.defaultCancelOnMove,
            .cancelOnDamage    = cfg.teleport.defaultCancelOnDamage,
            .onFinish =
                [&cfgRef = mConfig, targetXuid = xuid](TeleportOutcome outcome, int remainingSec) {
                    sendOutcomeMessage(cfgRef, targetXuid, outcome, remainingSec);
                },
        }
    );
    if (started && warmupSec > 0) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.tp.warmup_start", locale), std::to_string(warmupSec)));
    }
    return started;
}

} // namespace sks::essentials

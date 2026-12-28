#include "rtp/RtpService.h"

#include "bridge/RankBridge.h"
#include "config/EssentialsConfig.h"
#include "teleport/TeleportEngine.h"

#include "mc/world/actor/player/Player.h"

#include "fmt/format.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <random>
#include <string>
#include <utility>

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

std::pair<int, int> sampleAnnulusXZ(int minDist, int maxDist) {
    thread_local std::mt19937_64 rng{std::random_device{}()};
    std::uniform_real_distribution<double> unit{0.0, 1.0};

    // Convert to double before squaring to prevent 32-bit int overflow.
    double const rMin  = static_cast<double>(minDist);
    double const rMax  = static_cast<double>(maxDist);
    double const u     = unit(rng);
    double const r     = std::sqrt(u * (rMax * rMax - rMin * rMin) + rMin * rMin);
    double const theta = unit(rng) * (2.0 * std::numbers::pi);

    int const x = static_cast<int>(std::llround(r * std::cos(theta)));
    int const z = static_cast<int>(std::llround(r * std::sin(theta)));
    return {x, z};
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
        player->sendMessage(tr(cfg, "essentials.rtp.no_safe_pos", locale));
        break;
    case TeleportOutcome::Timeout:
        player->sendMessage(tr(cfg, "essentials.tp.timeout", locale));
        break;
    case TeleportOutcome::PlayerOffline:
        break;
    }
}

} // namespace

RtpService::RtpService(
    EssentialsConfigManager const& config,
    RankBridge const&              rankBridge,
    TeleportEngine&                teleportEngine
)
: mConfig(config),
  mRankBridge(rankBridge),
  mTeleportEngine(teleportEngine) {}

bool RtpService::randomTeleport(Player& player) {
    auto const locale = player.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.rtp.enabled) {
        player.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canUseRtp(player)) {
        player.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }
    if (player.isDead()) {
        player.sendMessage(tr(mConfig, "essentials.common.player_dead", locale));
        return false;
    }

    int32_t const dimId = static_cast<int32_t>(player.getDimensionId());
    auto const&   dims  = cfg.rtp.allowedDimensions;
    if (std::find(dims.begin(), dims.end(), dimId) == dims.end()) {
        player.sendMessage(tr(mConfig, "essentials.rtp.dim_not_allowed", locale));
        return false;
    }

    auto const xuid    = player.getXuid();
    int const  minDist = mRankBridge.getRtpMinDistance(xuid);
    int const  maxDist = mRankBridge.getRtpMaxDistance(xuid);
    if (minDist < 0 || maxDist < minDist) {
        player.sendMessage(tr(mConfig, "essentials.rtp.invalid_range", locale));
        return false;
    }

    int const maxTries    = std::max(1, mRankBridge.getRtpMaxTries(xuid));
    int const cooldownSec = mRankBridge.canBypassCooldown(player) ? 0 : mRankBridge.getRtpCooldown(xuid);
    int const warmupSec   = mRankBridge.canBypassWarmup(player) ? 0 : mRankBridge.getRtpWarmup(xuid);

    auto const [initX, initZ] = sampleAnnulusXZ(minDist, maxDist);

    bool const started = mTeleportEngine.startSafeTeleport(
        SafeTeleportRequest{
            .playerXuid        = xuid,
            .cooldownOwnerXuid = xuid,
            .cooldownKey       = "rtp",
            .reason            = "rtp",
            .targetDimId       = dimId,
            .initialX          = initX,
            .initialZ          = initZ,
            .warmupSeconds     = warmupSec,
            .cooldownSeconds   = cooldownSec,
            .cancelOnMove      = cfg.teleport.defaultCancelOnMove,
            .cancelOnDamage    = cfg.teleport.defaultCancelOnDamage,
            .maxAttempts       = maxTries,
            .maxPollCount      = std::max(1, cfg.rtp.maxPollCount),
            .sampleNextXZ      = [minDist, maxDist]() -> std::optional<std::pair<int, int>> {
                return sampleAnnulusXZ(minDist, maxDist);
            },
            .onFinish =
                [&cfgRef = mConfig, targetXuid = xuid](TeleportOutcome outcome, int remainingSec) {
                    sendOutcomeMessage(cfgRef, targetXuid, outcome, remainingSec);
                },
            .onHoverStart =
                [&cfgRef = mConfig, targetXuid = xuid]() {
                    if (auto* p = TeleportEngine::findOnlinePlayer(targetXuid); p != nullptr) {
                        p->sendMessage(tr(cfgRef, "essentials.rtp.searching", p->getLocaleCode()));
                    }
                },
        }
    );
    if (started && warmupSec > 0) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.tp.warmup_start", locale), std::to_string(warmupSec)));
    }
    return started;
}

} // namespace sks::essentials

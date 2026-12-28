#include "home/HomeService.h"

#include "bridge/RankBridge.h"
#include "config/EssentialsConfig.h"
#include "teleport/TeleportEngine.h"

#include "mc/world/actor/player/Player.h"

#include "fmt/format.h"

#include <cctype>
#include <cmath>
#include <string>

namespace sks::essentials {

namespace {

constexpr size_t kMaxNameCodepoints = 24;
constexpr size_t kMaxNameBytes      = 64;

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

std::string fmt2(std::string_view tmpl, std::string const& a, std::string const& b) {
    try {
        return fmt::vformat(tmpl, fmt::make_format_args(a, b));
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

HomeService::HomeService(
    EssentialsConfigManager const& config,
    EssentialsRepository&          repository,
    RankBridge const&              rankBridge,
    TeleportEngine&                teleportEngine
)
: mConfig(config),
  mRepository(repository),
  mRankBridge(rankBridge),
  mTeleportEngine(teleportEngine) {}

bool HomeService::validateName(std::string_view name) {
    if (name.empty() || name.size() > kMaxNameBytes) {
        return false;
    }

    size_t codepoints = 0;
    for (size_t i = 0; i < name.size(); ++i) {
        auto const c = static_cast<unsigned char>(name[i]);
        // Reject ASCII control chars and whitespace
        if (c <= 0x20 || c == 0x7F) {
            return false;
        }
        // Reject UTF-8 section sign (§ = 0xC2 0xA7)
        if (c == 0xC2 && i + 1 < name.size() && static_cast<unsigned char>(name[i + 1]) == 0xA7) {
            return false;
        }
        // Count UTF-8 leading bytes (not 10xxxxxx continuation bytes)
        if ((c & 0xC0) != 0x80) {
            ++codepoints;
            if (codepoints > kMaxNameCodepoints) {
                return false;
            }
        }
    }
    return codepoints > 0;
}

std::vector<HomeRecord> HomeService::listHomes(std::string_view xuid) const { return mRepository.listHomes(xuid); }

std::optional<HomeRecord> HomeService::getHome(std::string_view xuid, std::string_view name) const {
    return mRepository.getHome(xuid, name);
}

int HomeService::getHomeCount(std::string_view xuid) const { return mRepository.getHomeCount(xuid); }

int HomeService::getHomeMax(std::string_view xuid) const { return mRankBridge.getHomeMax(xuid); }

bool HomeService::setHome(Player& player, std::string_view name) {
    auto const locale = player.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.home.enabled) {
        player.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canSetHome(player)) {
        player.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }
    if (player.isDead()) {
        player.sendMessage(tr(mConfig, "essentials.common.player_dead", locale));
        return false;
    }
    if (!validateName(name)) {
        player.sendMessage(tr(mConfig, "essentials.common.invalid_name", locale));
        return false;
    }

    auto const xuid   = player.getXuid();
    bool const exists = mRepository.getHome(xuid, name).has_value();
    if (!exists) {
        int const currentCount = mRepository.getHomeCount(xuid);
        int const maxHomes     = mRankBridge.getHomeMax(xuid);
        if (currentCount >= maxHomes) {
            player.sendMessage(
                fmt2(tr(mConfig, "essentials.home.set.limit", locale), std::to_string(currentCount), std::to_string(maxHomes))
            );
            return false;
        }
    }

    Location const loc = TeleportEngine::captureLocation(player);
    bool const     overwritten = mRepository.upsertHome(
        HomeRecord{
            .xuid      = xuid,
            .name      = std::string{name},
            .location  = loc,
            .updatedAt = EssentialsRepository::nowUnixSeconds(),
        }
    );

    auto const msgKey = overwritten ? "essentials.home.set.overwritten" : "essentials.home.set.success";
    player.sendMessage(fmt5(
        tr(mConfig, msgKey, locale),
        std::string{name},
        dimensionLabel(mConfig, loc.dimId, locale),
        std::to_string(static_cast<int>(std::lround(loc.x))),
        std::to_string(static_cast<int>(std::lround(loc.y))),
        std::to_string(static_cast<int>(std::lround(loc.z)))
    ));
    return true;
}

bool HomeService::deleteHome(Player& player, std::string_view name) {
    auto const locale = player.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.home.enabled) {
        player.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canDeleteHome(player)) {
        player.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }

    if (!mRepository.deleteHome(player.getXuid(), name)) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.home.not_found", locale), std::string{name}));
        return false;
    }
    player.sendMessage(fmt1(tr(mConfig, "essentials.home.del.success", locale), std::string{name}));
    return true;
}

bool HomeService::teleportHome(Player& player, std::string_view name) {
    auto const locale = player.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.home.enabled) {
        player.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canUseHome(player)) {
        player.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }

    auto const xuid = player.getXuid();
    auto const rec  = mRepository.getHome(xuid, name);
    if (!rec.has_value()) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.home.not_found", locale), std::string{name}));
        return false;
    }

    int const cooldownSec = mRankBridge.canBypassCooldown(player) ? 0 : mRankBridge.getHomeCooldown(xuid);
    int const warmupSec   = mRankBridge.canBypassWarmup(player) ? 0 : mRankBridge.getHomeWarmup(xuid);

    bool const started = mTeleportEngine.requestTeleport(
        TeleportRequest{
            .playerXuid        = xuid,
            .cooldownOwnerXuid = xuid,
            .cooldownKey       = "home",
            .reason            = "home",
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

} // namespace sks::essentials

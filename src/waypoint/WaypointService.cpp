#include "waypoint/WaypointService.h"

#include "bridge/RankBridge.h"
#include "config/EssentialsConfig.h"
#include "teleport/TeleportEngine.h"

#include "mc/world/actor/player/Player.h"

#include "fmt/format.h"

#include <charconv>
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

std::string fmt3(std::string_view tmpl, std::string const& a, std::string const& b, std::string const& c) {
    try {
        return fmt::vformat(tmpl, fmt::make_format_args(a, b, c));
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

std::optional<WaypointRecord> resolvePersonalTarget(
    EssentialsRepository const& repository,
    std::string_view            xuid,
    ParsedWaypointTarget const& parsed
) {
    if (parsed.kind == TargetParseKind::Id) {
        auto rec = repository.getWaypointById(parsed.id);
        if (!rec.has_value() || rec->scope != WaypointScope::Personal || rec->ownerId != xuid) {
            return std::nullopt;
        }
        return rec;
    }
    if (parsed.kind == TargetParseKind::Name) {
        return repository.getPersonalWaypoint(xuid, parsed.name);
    }
    return std::nullopt;
}

std::optional<WaypointRecord> resolveServerTarget(
    EssentialsRepository const& repository,
    ParsedWaypointTarget const& parsed
) {
    if (parsed.kind == TargetParseKind::Id) {
        auto rec = repository.getWaypointById(parsed.id);
        if (!rec.has_value() || rec->scope != WaypointScope::Server) {
            return std::nullopt;
        }
        return rec;
    }
    if (parsed.kind == TargetParseKind::Name) {
        return repository.getServerWaypoint(parsed.name);
    }
    return std::nullopt;
}

} // namespace

WaypointService::WaypointService(
    EssentialsConfigManager const& config,
    EssentialsRepository&          repository,
    RankBridge const&              rankBridge,
    TeleportEngine&                teleportEngine
)
: mConfig(config),
  mRepository(repository),
  mRankBridge(rankBridge),
  mTeleportEngine(teleportEngine) {}

bool WaypointService::validateName(std::string_view name) {
    if (name.empty() || name.size() > kMaxNameBytes || name.front() == '#') {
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

ParsedWaypointTarget WaypointService::parseTarget(std::string_view target) {
    if (target.empty()) {
        return ParsedWaypointTarget{.kind = TargetParseKind::InvalidIdFormat};
    }
    if (target.front() != '#') {
        return ParsedWaypointTarget{.kind = TargetParseKind::Name, .id = 0, .name = target};
    }

    auto const digits = target.substr(1);
    if (digits.empty() || digits.front() == '0') {
        return ParsedWaypointTarget{.kind = TargetParseKind::InvalidIdFormat};
    }
    for (char const c : digits) {
        if (c < '0' || c > '9') {
            return ParsedWaypointTarget{.kind = TargetParseKind::InvalidIdFormat};
        }
    }

    int64_t    id       = 0;
    auto const [ptr, ec] = std::from_chars(digits.data(), digits.data() + digits.size(), id);
    if (ec != std::errc{} || ptr != digits.data() + digits.size() || id <= 0) {
        return ParsedWaypointTarget{.kind = TargetParseKind::InvalidIdFormat};
    }
    return ParsedWaypointTarget{.kind = TargetParseKind::Id, .id = id, .name = {}};
}

std::string WaypointService::formatWaypointTag(int64_t id, std::string_view name) {
    return fmt::format("[#{}] {}", id, name);
}

std::vector<WaypointRecord> WaypointService::listHomes(std::string_view xuid) const {
    return mRepository.listPersonalWaypoints(xuid);
}

std::optional<WaypointRecord> WaypointService::getHome(std::string_view xuid, std::string_view target) const {
    auto const parsed = parseTarget(target);
    return resolvePersonalTarget(mRepository, xuid, parsed);
}

int WaypointService::getHomeCount(std::string_view xuid) const { return mRepository.getPersonalWaypointCount(xuid); }

int WaypointService::getHomeMax(std::string_view xuid) const { return mRankBridge.getHomeMax(xuid); }

bool WaypointService::setHome(Player& player, std::string_view target) {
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

    auto const parsed = parseTarget(target);
    if (parsed.kind == TargetParseKind::InvalidIdFormat) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.waypoint.invalid_id", locale), std::string{target}));
        return false;
    }

    auto const     xuid = player.getXuid();
    Location const loc  = TeleportEngine::captureLocation(player);

    if (parsed.kind == TargetParseKind::Id) {
        auto existing = resolvePersonalTarget(mRepository, xuid, parsed);
        if (!existing.has_value()) {
            player.sendMessage(fmt1(tr(mConfig, "essentials.home.not_found", locale), std::string{target}));
            return false;
        }
        auto updated = mRepository.updateWaypointLocationById(existing->id, loc);
        if (!updated.has_value()) {
            player.sendMessage(fmt1(tr(mConfig, "essentials.home.not_found", locale), std::string{target}));
            return false;
        }
        player.sendMessage(fmt5(
            tr(mConfig, "essentials.home.set.overwritten", locale),
            formatWaypointTag(updated->id, updated->name),
            dimensionLabel(mConfig, loc.dimId, locale),
            std::to_string(static_cast<int>(std::lround(loc.x))),
            std::to_string(static_cast<int>(std::lround(loc.y))),
            std::to_string(static_cast<int>(std::lround(loc.z)))
        ));
        return true;
    }

    if (!validateName(parsed.name)) {
        player.sendMessage(tr(mConfig, "essentials.common.invalid_name", locale));
        return false;
    }

    bool const exists = mRepository.getPersonalWaypoint(xuid, parsed.name).has_value();
    if (!exists) {
        int const currentCount = mRepository.getPersonalWaypointCount(xuid);
        int const maxHomes     = mRankBridge.getHomeMax(xuid);
        if (currentCount >= maxHomes) {
            player.sendMessage(fmt2(
                tr(mConfig, "essentials.home.set.limit", locale),
                std::to_string(currentCount),
                std::to_string(maxHomes)
            ));
            return false;
        }
    }

    auto const res    = mRepository.upsertPersonalWaypoint(xuid, parsed.name, loc);
    auto const msgKey = res.updatedExisting ? "essentials.home.set.overwritten" : "essentials.home.set.success";
    player.sendMessage(fmt5(
        tr(mConfig, msgKey, locale),
        formatWaypointTag(res.record.id, res.record.name),
        dimensionLabel(mConfig, loc.dimId, locale),
        std::to_string(static_cast<int>(std::lround(loc.x))),
        std::to_string(static_cast<int>(std::lround(loc.y))),
        std::to_string(static_cast<int>(std::lround(loc.z)))
    ));
    return true;
}

bool WaypointService::renameHome(Player& player, std::string_view target, std::string_view newName) {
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
    if (!validateName(newName)) {
        player.sendMessage(tr(mConfig, "essentials.common.invalid_name", locale));
        return false;
    }

    auto const parsed = parseTarget(target);
    if (parsed.kind == TargetParseKind::InvalidIdFormat) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.waypoint.invalid_id", locale), std::string{target}));
        return false;
    }

    auto const existing = resolvePersonalTarget(mRepository, player.getXuid(), parsed);
    if (!existing.has_value()) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.home.not_found", locale), std::string{target}));
        return false;
    }

    auto const res = mRepository.renameWaypointById(existing->id, newName);
    if (res.status == WaypointRenameStatus::DuplicateName) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.home.rename.duplicate", locale), std::string{newName}));
        return false;
    }
    if (res.status != WaypointRenameStatus::Ok) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.home.not_found", locale), std::string{target}));
        return false;
    }

    player.sendMessage(fmt3(
        tr(mConfig, "essentials.home.rename.success", locale),
        std::to_string(res.record.id),
        res.oldName,
        res.record.name
    ));
    return true;
}

bool WaypointService::deleteHome(Player& player, std::string_view target) {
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

    auto const parsed = parseTarget(target);
    if (parsed.kind == TargetParseKind::InvalidIdFormat) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.waypoint.invalid_id", locale), std::string{target}));
        return false;
    }

    auto const existing = resolvePersonalTarget(mRepository, player.getXuid(), parsed);
    if (!existing.has_value()) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.home.not_found", locale), std::string{target}));
        return false;
    }

    auto const removed = mRepository.deleteWaypointById(existing->id);
    if (!removed.has_value()) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.home.not_found", locale), std::string{target}));
        return false;
    }
    player.sendMessage(
        fmt1(tr(mConfig, "essentials.home.del.success", locale), formatWaypointTag(removed->id, removed->name))
    );
    return true;
}

bool WaypointService::teleportHome(Player& player, std::string_view target) {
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

    auto const parsed = parseTarget(target);
    if (parsed.kind == TargetParseKind::InvalidIdFormat) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.waypoint.invalid_id", locale), std::string{target}));
        return false;
    }

    auto const xuid = player.getXuid();
    auto const rec  = resolvePersonalTarget(mRepository, xuid, parsed);
    if (!rec.has_value()) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.home.not_found", locale), std::string{target}));
        return false;
    }

    return teleportHomeById(player, rec->id);
}

bool WaypointService::teleportHomeById(Player& player, int64_t id) {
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
    auto const rec  = mRepository.getWaypointById(id);
    if (!rec.has_value() || rec->scope != WaypointScope::Personal || rec->ownerId != xuid) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.home.not_found", locale), "#" + std::to_string(id)));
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

std::vector<WaypointRecord> WaypointService::listWarps() const { return mRepository.listServerWaypoints(); }

std::optional<WaypointRecord> WaypointService::getWarp(std::string_view target) const {
    auto const parsed = parseTarget(target);
    return resolveServerTarget(mRepository, parsed);
}

bool WaypointService::setWarp(Player& player, std::string_view target) {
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

    auto const parsed = parseTarget(target);
    if (parsed.kind == TargetParseKind::InvalidIdFormat) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.waypoint.invalid_id", locale), std::string{target}));
        return false;
    }

    Location const loc = TeleportEngine::captureLocation(player);
    if (parsed.kind == TargetParseKind::Id) {
        if (parsed.id == EssentialsRepository::kSpawnWaypointId) {
            player.sendMessage(tr(mConfig, "essentials.warp.spawn_use_setspawn", locale));
            return false;
        }
        auto existing = resolveServerTarget(mRepository, parsed);
        if (!existing.has_value()) {
            player.sendMessage(fmt1(tr(mConfig, "essentials.warp.not_found", locale), std::string{target}));
            return false;
        }
        auto updated = mRepository.updateWaypointLocationById(existing->id, loc);
        if (!updated.has_value()) {
            player.sendMessage(fmt1(tr(mConfig, "essentials.warp.not_found", locale), std::string{target}));
            return false;
        }
        player.sendMessage(fmt5(
            tr(mConfig, "essentials.warp.set.overwritten", locale),
            formatWaypointTag(updated->id, updated->name),
            dimensionLabel(mConfig, loc.dimId, locale),
            std::to_string(static_cast<int>(std::lround(loc.x))),
            std::to_string(static_cast<int>(std::lround(loc.y))),
            std::to_string(static_cast<int>(std::lround(loc.z)))
        ));
        return true;
    }

    if (parsed.name == "spawn") {
        player.sendMessage(tr(mConfig, "essentials.warp.spawn_use_setspawn", locale));
        return false;
    }
    if (!validateName(parsed.name)) {
        player.sendMessage(tr(mConfig, "essentials.common.invalid_name", locale));
        return false;
    }

    auto const res    = mRepository.upsertServerWaypoint(parsed.name, loc, player.getXuid());
    auto const msgKey = res.updatedExisting ? "essentials.warp.set.overwritten" : "essentials.warp.set.success";
    player.sendMessage(fmt5(
        tr(mConfig, msgKey, locale),
        formatWaypointTag(res.record.id, res.record.name),
        dimensionLabel(mConfig, loc.dimId, locale),
        std::to_string(static_cast<int>(std::lround(loc.x))),
        std::to_string(static_cast<int>(std::lround(loc.y))),
        std::to_string(static_cast<int>(std::lround(loc.z)))
    ));
    return true;
}

bool WaypointService::renameWarp(Player& player, std::string_view target, std::string_view newName) {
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
    if (!validateName(newName)) {
        player.sendMessage(tr(mConfig, "essentials.common.invalid_name", locale));
        return false;
    }
    if (newName == "spawn") {
        player.sendMessage(tr(mConfig, "essentials.warp.spawn_reserved", locale));
        return false;
    }

    auto const parsed = parseTarget(target);
    if (parsed.kind == TargetParseKind::InvalidIdFormat) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.waypoint.invalid_id", locale), std::string{target}));
        return false;
    }

    auto const existing = resolveServerTarget(mRepository, parsed);
    if (!existing.has_value()) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.warp.not_found", locale), std::string{target}));
        return false;
    }
    if (existing->id == EssentialsRepository::kSpawnWaypointId) {
        player.sendMessage(tr(mConfig, "essentials.warp.spawn_cannot_rename", locale));
        return false;
    }

    auto const res = mRepository.renameWaypointById(existing->id, newName);
    if (res.status == WaypointRenameStatus::DuplicateName) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.warp.rename.duplicate", locale), std::string{newName}));
        return false;
    }
    if (res.status != WaypointRenameStatus::Ok) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.warp.not_found", locale), std::string{target}));
        return false;
    }

    player.sendMessage(fmt3(
        tr(mConfig, "essentials.warp.rename.success", locale),
        std::to_string(res.record.id),
        res.oldName,
        res.record.name
    ));
    return true;
}

bool WaypointService::deleteWarp(Player& player, std::string_view target) {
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

    auto const parsed = parseTarget(target);
    if (parsed.kind == TargetParseKind::InvalidIdFormat) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.waypoint.invalid_id", locale), std::string{target}));
        return false;
    }

    auto const existing = resolveServerTarget(mRepository, parsed);
    if (!existing.has_value()) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.warp.not_found", locale), std::string{target}));
        return false;
    }
    if (existing->id == EssentialsRepository::kSpawnWaypointId) {
        player.sendMessage(tr(mConfig, "essentials.warp.spawn_cannot_delete", locale));
        return false;
    }

    auto const removed = mRepository.deleteWaypointById(existing->id);
    if (!removed.has_value()) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.warp.not_found", locale), std::string{target}));
        return false;
    }
    player.sendMessage(
        fmt1(tr(mConfig, "essentials.warp.del.success", locale), formatWaypointTag(removed->id, removed->name))
    );
    return true;
}

bool WaypointService::teleportWarp(Player& player, std::string_view target) {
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

    auto const parsed = parseTarget(target);
    if (parsed.kind == TargetParseKind::InvalidIdFormat) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.waypoint.invalid_id", locale), std::string{target}));
        return false;
    }

    auto const rec = resolveServerTarget(mRepository, parsed);
    if (!rec.has_value()) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.warp.not_found", locale), std::string{target}));
        return false;
    }

    return teleportWarpById(player, rec->id);
}

bool WaypointService::teleportWarpById(Player& player, int64_t id) {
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

    auto const rec = mRepository.getWaypointById(id);
    if (!rec.has_value() || rec->scope != WaypointScope::Server) {
        player.sendMessage(fmt1(tr(mConfig, "essentials.warp.not_found", locale), "#" + std::to_string(id)));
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

std::optional<WaypointRecord> WaypointService::getSpawn() const { return mRepository.getSpawnWaypoint(); }

bool WaypointService::setSpawn(Player& player) {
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
    mRepository.setSpawnWaypoint(loc, player.getXuid());
    player.sendMessage(fmt4(
        tr(mConfig, "essentials.spawn.set.success", locale),
        dimensionLabel(mConfig, loc.dimId, locale),
        std::to_string(static_cast<int>(std::lround(loc.x))),
        std::to_string(static_cast<int>(std::lround(loc.y))),
        std::to_string(static_cast<int>(std::lround(loc.z)))
    ));
    return true;
}

bool WaypointService::teleportSpawn(Player& player) {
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

    auto const spawn = mRepository.getSpawnWaypoint();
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
            .target            = spawn->location,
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

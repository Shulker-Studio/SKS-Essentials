#include "tpa/TpaManager.h"

#include "bridge/RankBridge.h"
#include "config/EssentialsConfig.h"
#include "mod/SksEssentials.h"
#include "sks/ui/FormHelper.hpp"
#include "teleport/TeleportEngine.h"

#include "ll/api/form/ModalForm.h"
#include "ll/api/service/Bedrock.h"

#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include "fmt/format.h"

#include <algorithm>
#include <cctype>
#include <charconv>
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

bool equalsIgnoreCaseAscii(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
            return false;
        }
    }
    return true;
}

std::optional<uint64_t> parseRequestId(std::string_view s) {
    if (s.empty()) {
        return std::nullopt;
    }
    uint64_t value = 0;
    auto const [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), value);
    if (ec != std::errc{} || ptr != s.data() + s.size()) {
        return std::nullopt;
    }
    return value;
}

Player* findOnlinePlayerByName(std::string_view name) {
    if (name.empty()) {
        return nullptr;
    }
    auto level = ll::service::getLevel();
    if (!level) {
        return nullptr;
    }
    if (auto* exact = level->getPlayer(std::string{name}); exact != nullptr && !exact->isSimulated()) {
        return exact;
    }
    return level->findPlayer([name](Player const& candidate) {
        return !candidate.isSimulated() && equalsIgnoreCaseAscii(candidate.getRealName(), name);
    });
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

TpaManager::TpaManager(
    EssentialsConfigManager const& config,
    RankBridge const&              rankBridge,
    TeleportEngine&                teleportEngine
)
: mConfig(config),
  mRankBridge(rankBridge),
  mTeleportEngine(teleportEngine) {}

std::vector<IncomingTpaInfo> TpaManager::listIncomingRequests(std::string_view targetXuid) const {
    std::vector<IncomingTpaInfo> out;
    auto const                   now = SteadyClock::now();
    for (auto it = mPending.rbegin(); it != mPending.rend(); ++it) {
        if (now >= it->expiresAt || it->targetXuid != targetXuid) {
            continue;
        }
        auto const remMs = std::chrono::duration_cast<std::chrono::milliseconds>(it->expiresAt - now).count();
        out.push_back(IncomingTpaInfo{
            .id               = it->id,
            .kind             = it->kind,
            .senderName       = it->senderName,
            .remainingSeconds = static_cast<int>((remMs + 999) / 1000),
        });
    }
    return out;
}

void TpaManager::clear() {
    mPending.clear();
    mLastRequestAt.clear();
}

void TpaManager::purgeExpired(SteadyClock::time_point now) {
    std::erase_if(mPending, [now](TpaRequest const& req) { return now >= req.expiresAt; });
    for (auto it = mLastRequestAt.begin(); it != mLastRequestAt.end();) {
        if ((now - it->second) > std::chrono::hours{1}) {
            it = mLastRequestAt.erase(it);
            continue;
        }
        ++it;
    }
}

bool TpaManager::sendRequest(Player& sender, std::string_view targetName, TpaKind kind) {
    auto const locale = sender.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.tpa.enabled) {
        sender.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    bool const allowed = (kind == TpaKind::ToTarget) ? mRankBridge.canUseTpa(sender) : mRankBridge.canUseTpaHere(sender);
    if (!allowed) {
        sender.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }
    if (sender.isDead()) {
        sender.sendMessage(tr(mConfig, "essentials.common.player_dead", locale));
        return false;
    }

    auto const senderXuid  = sender.getXuid();
    int const  cooldownSec = mRankBridge.canBypassCooldown(sender) ? 0 : mRankBridge.getTpaCooldown(senderXuid);
    if (cooldownSec > 0) {
        if (int const rem = mTeleportEngine.getRemainingCooldown(senderXuid, "tpa"); rem > 0) {
            sender.sendMessage(fmt1(tr(mConfig, "essentials.tp.cooldown", locale), std::to_string(rem)));
            return false;
        }
    }

    auto* target = findOnlinePlayerByName(targetName);
    if (target == nullptr) {
        sender.sendMessage(fmt1(tr(mConfig, "essentials.common.player_not_found", locale), std::string{targetName}));
        return false;
    }

    auto const targetXuid = target->getXuid();
    if (senderXuid == targetXuid) {
        sender.sendMessage(tr(mConfig, "essentials.tpa.self_forbidden", locale));
        return false;
    }

    auto const now = SteadyClock::now();
    purgeExpired(now);

    // Anti-spam: reject duplicate pending request between the same pair without overwriting or re-popping form.
    for (auto const& existing : mPending) {
        if (existing.senderXuid == senderXuid && existing.targetXuid == targetXuid) {
            sender.sendMessage(fmt1(tr(mConfig, "essentials.tpa.already_pending", locale), target->getRealName()));
            return false;
        }
    }

    // Rate limit per sender.
    if (cfg.tpa.requestRateLimit > 0) {
        if (auto it = mLastRequestAt.find(senderXuid); it != mLastRequestAt.end()) {
            auto const elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second).count();
            int64_t const limitMs = static_cast<int64_t>(cfg.tpa.requestRateLimit) * 1000;
            if (elapsed < limitMs) {
                int const waitSec = static_cast<int>((limitMs - elapsed + 999) / 1000);
                sender.sendMessage(fmt1(tr(mConfig, "essentials.tpa.rate_limited", locale), std::to_string(waitSec)));
                return false;
            }
        }
    }

    TpaRequest req{
        .id         = ++mNextId,
        .kind       = kind,
        .senderXuid = senderXuid,
        .senderName = sender.getRealName(),
        .targetXuid = targetXuid,
        .targetName = target->getRealName(),
        .expiresAt  = now + std::chrono::seconds{std::max(1, cfg.tpa.expireSeconds)},
    };
    mLastRequestAt.insert_or_assign(senderXuid, now);
    mPending.push_back(req);

    auto const targetLocale = target->getLocaleCode();
    auto const idStr        = std::to_string(req.id);
    auto const expireStr    = std::to_string(std::max(1, cfg.tpa.expireSeconds));
    auto const sentKey      = (kind == TpaKind::ToTarget) ? "essentials.tpa.sent" : "essentials.tpa.sent_here";
    auto const recvKey      = (kind == TpaKind::ToTarget) ? "essentials.tpa.received" : "essentials.tpa.received_here";

    sender.sendMessage(fmt3(tr(mConfig, sentKey, locale), req.targetName, idStr, expireStr));
    target->sendMessage(fmt3(tr(mConfig, recvKey, targetLocale), req.senderName, idStr, expireStr));

    if (cfg.tpa.popupForm) {
        auto const titleKey =
            (kind == TpaKind::ToTarget) ? "essentials.tpa.form.title" : "essentials.tpa.form.title_here";
        auto const bodyKey =
            (kind == TpaKind::ToTarget) ? "essentials.tpa.form.content" : "essentials.tpa.form.content_here";

        ll::form::ModalForm form{
            sks::ui::formatTitle("essentials.tpa.request", tr(mConfig, titleKey, targetLocale)),
            fmt2(tr(mConfig, bodyKey, targetLocale), req.senderName, idStr),
            tr(mConfig, "essentials.tpa.form.accept", targetLocale),
            tr(mConfig, "essentials.tpa.form.deny", targetLocale),
        };
        form.sendTo(
            *target,
            [reqId = req.id, expectedTarget = targetXuid](
                Player&,
                ll::form::ModalFormResult result,
                ll::form::FormCancelReason reason
            ) {
                if (reason.has_value() || !result.has_value()) {
                    return;
                }
                auto tpa = SksEssentials::getInstance().tpaManager();
                if (!tpa) {
                    return;
                }
                if (*result == ll::form::ModalFormSelectedButton::Upper) {
                    static_cast<void>(tpa->acceptById(expectedTarget, reqId));
                } else {
                    static_cast<void>(tpa->denyById(expectedTarget, reqId));
                }
            }
        );
    }

    return true;
}

std::optional<TpaManager::TpaRequest>
TpaManager::takeMatchingRequest(std::string_view targetXuid, std::optional<std::string_view> selector) {
    purgeExpired(SteadyClock::now());

    if (!selector.has_value() || selector->empty()) {
        // Default: take the latest pending request for this target.
        for (auto it = mPending.rbegin(); it != mPending.rend(); ++it) {
            if (it->targetXuid == targetXuid) {
                TpaRequest found = *it;
                mPending.erase(std::next(it).base());
                return found;
            }
        }
        return std::nullopt;
    }

    auto const parsedId = parseRequestId(*selector);
    for (auto it = mPending.rbegin(); it != mPending.rend(); ++it) {
        if (it->targetXuid != targetXuid) {
            continue;
        }
        if ((parsedId.has_value() && it->id == *parsedId) || equalsIgnoreCaseAscii(it->senderName, *selector)) {
            TpaRequest found = *it;
            mPending.erase(std::next(it).base());
            return found;
        }
    }
    return std::nullopt;
}

std::optional<TpaManager::TpaRequest> TpaManager::takeRequestById(std::string_view targetXuid, uint64_t requestId) {
    purgeExpired(SteadyClock::now());
    for (auto it = mPending.begin(); it != mPending.end(); ++it) {
        if (it->id == requestId && it->targetXuid == targetXuid) {
            TpaRequest found = *it;
            mPending.erase(it);
            return found;
        }
    }
    return std::nullopt;
}

bool TpaManager::executeAccept(TpaRequest req, Player& target) {
    auto const targetLocale = target.getLocaleCode();
    auto const cfg          = mConfig.get();
    if (!cfg.tpa.enabled) {
        target.sendMessage(tr(mConfig, "essentials.common.feature_disabled", targetLocale));
        return false;
    }
    if (!mRankBridge.canUseTpAccept(target)) {
        target.sendMessage(tr(mConfig, "essentials.common.no_permission", targetLocale));
        return false;
    }
    if (target.isDead()) {
        target.sendMessage(tr(mConfig, "essentials.common.player_dead", targetLocale));
        return false;
    }

    auto* sender = TeleportEngine::findOnlinePlayer(req.senderXuid);
    if (sender == nullptr || sender->isDead()) {
        target.sendMessage(fmt1(tr(mConfig, "essentials.tpa.sender_unavailable", targetLocale), req.senderName));
        return false;
    }

    // Cooldown is always billed to senderXuid; warmup applies to the teleported player.
    Player*           teleportedPlayer = (req.kind == TpaKind::ToTarget) ? sender : &target;
    Player*           destPlayer       = (req.kind == TpaKind::ToTarget) ? &target : sender;
    std::string       teleportedXuid   = teleportedPlayer->getXuid();
    Location          destSnapshot     = TeleportEngine::captureLocation(*destPlayer);

    int const cooldownSec    = mRankBridge.canBypassCooldown(*sender) ? 0 : mRankBridge.getTpaCooldown(req.senderXuid);
    int const warmupSec      = mRankBridge.canBypassWarmup(*teleportedPlayer) ? 0 : mRankBridge.getTpaWarmup(teleportedXuid);
    std::string const reason = (req.kind == TpaKind::ToTarget) ? "tpa" : "tpahere";

    bool const started = mTeleportEngine.requestTeleport(
        TeleportRequest{
            .playerXuid        = teleportedXuid,
            .cooldownOwnerXuid = req.senderXuid,
            .cooldownKey       = "tpa",
            .reason            = reason,
            .target            = destSnapshot,
            .warmupSeconds     = warmupSec,
            .cooldownSeconds   = cooldownSec,
            .cancelOnMove      = cfg.teleport.defaultCancelOnMove,
            .cancelOnDamage    = cfg.teleport.defaultCancelOnDamage,
            .onFinish =
                [&cfgRef = mConfig, notifyXuid = teleportedXuid](TeleportOutcome outcome, int remainingSec) {
                    sendOutcomeMessage(cfgRef, notifyXuid, outcome, remainingSec);
                },
        }
    );
    if (started) {
        if (auto* targetNow = TeleportEngine::findOnlinePlayer(req.targetXuid); targetNow != nullptr) {
            targetNow->sendMessage(
                fmt1(tr(mConfig, "essentials.tpa.accepted_target", targetNow->getLocaleCode()), req.senderName)
            );
        }
        if (auto* senderNow = TeleportEngine::findOnlinePlayer(req.senderXuid); senderNow != nullptr) {
            senderNow->sendMessage(
                fmt1(tr(mConfig, "essentials.tpa.accepted_sender", senderNow->getLocaleCode()), req.targetName)
            );
        }
        if (warmupSec > 0) {
            if (auto* tpNow = TeleportEngine::findOnlinePlayer(teleportedXuid); tpNow != nullptr) {
                tpNow->sendMessage(
                    fmt1(tr(mConfig, "essentials.tp.warmup_start", tpNow->getLocaleCode()), std::to_string(warmupSec))
                );
            }
        }
    }
    return started;
}

bool TpaManager::acceptRequest(Player& target, std::optional<std::string_view> selector) {
    auto const locale = target.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.tpa.enabled) {
        target.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canUseTpAccept(target)) {
        target.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }
    auto req = takeMatchingRequest(target.getXuid(), selector);
    if (!req.has_value()) {
        target.sendMessage(tr(mConfig, "essentials.tpa.no_pending", locale));
        return false;
    }
    return executeAccept(std::move(*req), target);
}

bool TpaManager::denyRequest(Player& target, std::optional<std::string_view> selector) {
    auto const locale = target.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.tpa.enabled) {
        target.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canUseTpDeny(target)) {
        target.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }
    auto req = takeMatchingRequest(target.getXuid(), selector);
    if (!req.has_value()) {
        target.sendMessage(tr(mConfig, "essentials.tpa.no_pending", locale));
        return false;
    }
    target.sendMessage(fmt1(tr(mConfig, "essentials.tpa.denied_target", locale), req->senderName));
    if (auto* sender = TeleportEngine::findOnlinePlayer(req->senderXuid); sender != nullptr) {
        sender->sendMessage(fmt1(tr(mConfig, "essentials.tpa.denied_sender", sender->getLocaleCode()), req->targetName));
    }
    return true;
}

bool TpaManager::acceptById(std::string_view targetXuid, uint64_t requestId) {
    auto* target = TeleportEngine::findOnlinePlayer(targetXuid);
    if (target == nullptr) {
        return false;
    }
    auto req = takeRequestById(targetXuid, requestId);
    if (!req.has_value()) {
        target->sendMessage(tr(mConfig, "essentials.tpa.expired_or_handled", target->getLocaleCode()));
        return false;
    }
    return executeAccept(std::move(*req), *target);
}

bool TpaManager::denyById(std::string_view targetXuid, uint64_t requestId) {
    auto* target = TeleportEngine::findOnlinePlayer(targetXuid);
    if (target == nullptr) {
        return false;
    }
    auto req = takeRequestById(targetXuid, requestId);
    if (!req.has_value()) {
        target->sendMessage(tr(mConfig, "essentials.tpa.expired_or_handled", target->getLocaleCode()));
        return false;
    }
    target->sendMessage(fmt1(tr(mConfig, "essentials.tpa.denied_target", target->getLocaleCode()), req->senderName));
    if (auto* sender = TeleportEngine::findOnlinePlayer(req->senderXuid); sender != nullptr) {
        sender->sendMessage(fmt1(tr(mConfig, "essentials.tpa.denied_sender", sender->getLocaleCode()), req->targetName));
    }
    return true;
}

} // namespace sks::essentials

#include "utility/UtilityCommands.h"

#include "bridge/RankBridge.h"
#include "config/EssentialsConfig.h"
#include "mod/SksEssentials.h"
#include "service/EssentialsApiProvider.h"
#include "sks/core/Core.h"
#include "sks/core/IdentityService.h"
#include "storage/EssentialsRepository.h"
#include "teleport/TeleportEngine.h"

#include "ll/api/command/CommandHandle.h"
#include "ll/api/command/CommandRegistrar.h"
#include "ll/api/service/Bedrock.h"

#include "mc/server/commands/CommandOrigin.h"
#include "mc/server/commands/CommandOutput.h"
#include "mc/server/commands/CommandPermissionLevel.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include "fmt/format.h"

#include <cctype>
#include <optional>
#include <string>

namespace sks::essentials {

struct NickSelfParam {
    std::string name;
};

struct NickOtherParam {
    std::string player;
    std::string name;
};

struct NickResetOtherParam {
    std::string player;
};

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

std::string trimAscii(std::string_view s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return std::string{s.substr(start, end - start)};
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

struct ResolvedIdentity {
    std::string xuid;
    std::string displayName;
};

std::optional<ResolvedIdentity> resolveIdentityByName(std::string_view name) {
    if (auto* online = findOnlinePlayerByName(name); online != nullptr) {
        return ResolvedIdentity{
            .xuid        = online->getXuid(),
            .displayName = online->getRealName(),
        };
    }
    auto xuid = sks::core::identity().resolveXuidByName(name);
    if (!xuid.has_value() || xuid->empty()) {
        return std::nullopt;
    }
    auto resolved = sks::core::identity().resolveNameByXuid(*xuid);
    return ResolvedIdentity{
        .xuid        = *xuid,
        .displayName = (resolved.has_value() && !resolved->empty()) ? *resolved : std::string{name},
    };
}

Player* requireOriginPlayer(CommandOrigin const& origin, CommandOutput& output) {
    auto const locale = origin.getLocaleCode();
    if (origin.getOriginType() != CommandOriginType::Player) {
        output.error(SksEssentials::getInstance().config().translate("essentials.common.player_only", locale));
        return nullptr;
    }
    auto* entity = origin.getEntity();
    if (entity == nullptr) {
        output.error(SksEssentials::getInstance().config().translate("essentials.common.player_only", locale));
        return nullptr;
    }
    auto* player = static_cast<Player*>(entity);
    if (player->isSimulated()) {
        return nullptr;
    }
    return player;
}

} // namespace

UtilityService::UtilityService(
    EssentialsConfigManager const& config,
    EssentialsRepository&          repository,
    RankBridge const&              rankBridge
)
: mConfig(config),
  mRepository(repository),
  mRankBridge(rankBridge) {}

void UtilityService::clear() {}

bool UtilityService::showOwnNick(Player& player) const {
    auto const locale = player.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.nick.enabled) {
        player.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canUseNick(player)) {
        player.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }
    auto const nick = mRepository.getNick(player.getXuid());
    if (!nick.has_value() || nick->empty()) {
        player.sendMessage(tr(mConfig, "essentials.nick.none", locale));
    } else {
        player.sendMessage(fmt1(tr(mConfig, "essentials.nick.current", locale), *nick));
    }
    return true;
}

bool UtilityService::setOwnNick(Player& player, std::string_view rawNick) {
    auto const locale = player.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.nick.enabled) {
        player.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canUseNick(player)) {
        player.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }

    auto const trimmed   = trimAscii(rawNick);
    auto const sanitized = EssentialsApiProvider::sanitizeNick(trimmed, cfg.nick);
    if (!sanitized.has_value()) {
        player.sendMessage(fmt2(
            tr(mConfig, "essentials.nick.invalid", locale),
            std::to_string(cfg.nick.maxLength),
            std::to_string(cfg.nick.maxBytes)
        ));
        return false;
    }

    mRepository.upsertNick(player.getXuid(), *sanitized);
    player.sendMessage(fmt1(tr(mConfig, "essentials.nick.set", locale), *sanitized));
    return true;
}

bool UtilityService::resetOwnNick(Player& player) {
    auto const locale = player.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.nick.enabled) {
        player.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canUseNick(player)) {
        player.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }

    static_cast<void>(mRepository.deleteNick(player.getXuid()));
    player.sendMessage(tr(mConfig, "essentials.nick.reset", locale));
    return true;
}

bool UtilityService::setOtherNick(
    CommandOrigin const& origin,
    CommandOutput&       output,
    std::string_view     targetName,
    std::string_view     rawNick
) {
    auto const locale = origin.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.nick.enabled) {
        output.error(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (origin.getOriginType() == CommandOriginType::Player) {
        auto* caller = requireOriginPlayer(origin, output);
        if (caller == nullptr) {
            return false;
        }
        if (!mRankBridge.canUseNickOthers(*caller)) {
            output.error(tr(mConfig, "essentials.common.no_permission", caller->getLocaleCode()));
            return false;
        }
    } else if (origin.getPermissionsLevel() < CommandPermissionLevel::GameDirectors) {
        output.error(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }

    auto const target = resolveIdentityByName(targetName);
    if (!target.has_value()) {
        output.error(fmt1(tr(mConfig, "essentials.common.player_not_found", locale), std::string{targetName}));
        return false;
    }

    auto const trimmed   = trimAscii(rawNick);
    auto const sanitized = EssentialsApiProvider::sanitizeNick(trimmed, cfg.nick);
    if (!sanitized.has_value()) {
        output.error(fmt2(
            tr(mConfig, "essentials.nick.invalid", locale),
            std::to_string(cfg.nick.maxLength),
            std::to_string(cfg.nick.maxBytes)
        ));
        return false;
    }

    mRepository.upsertNick(target->xuid, *sanitized);
    output.success(fmt2(tr(mConfig, "essentials.nick.set_other", locale), target->displayName, *sanitized));
    if (auto* p = TeleportEngine::findOnlinePlayer(target->xuid); p != nullptr) {
        p->sendMessage(fmt1(tr(mConfig, "essentials.nick.set", p->getLocaleCode()), *sanitized));
    }
    return true;
}

bool UtilityService::resetOtherNick(
    CommandOrigin const& origin,
    CommandOutput&       output,
    std::string_view     targetName
) {
    auto const locale = origin.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.nick.enabled) {
        output.error(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (origin.getOriginType() == CommandOriginType::Player) {
        auto* caller = requireOriginPlayer(origin, output);
        if (caller == nullptr) {
            return false;
        }
        if (!mRankBridge.canUseNickOthers(*caller)) {
            output.error(tr(mConfig, "essentials.common.no_permission", caller->getLocaleCode()));
            return false;
        }
    } else if (origin.getPermissionsLevel() < CommandPermissionLevel::GameDirectors) {
        output.error(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }

    auto const target = resolveIdentityByName(targetName);
    if (!target.has_value()) {
        output.error(fmt1(tr(mConfig, "essentials.common.player_not_found", locale), std::string{targetName}));
        return false;
    }

    static_cast<void>(mRepository.deleteNick(target->xuid));
    output.success(fmt1(tr(mConfig, "essentials.nick.reset_other", locale), target->displayName));
    if (auto* p = TeleportEngine::findOnlinePlayer(target->xuid); p != nullptr) {
        p->sendMessage(tr(mConfig, "essentials.nick.reset", p->getLocaleCode()));
    }
    return true;
}

bool UtilityService::suicide(Player& player) {
    auto const locale = player.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.suicide.enabled) {
        player.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canUseSuicide(player)) {
        player.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }
    if (player.isDead() || player.isCreative() || player.isSpectator()) {
        player.sendMessage(tr(mConfig, "essentials.suicide.invalid_state", locale));
        return false;
    }

    player.sendMessage(tr(mConfig, "essentials.suicide.success", locale));
    player.kill();
    return true;
}

void registerUtilityCommands() {
    auto& registrar = ll::command::CommandRegistrar::getServerInstance();
    auto& app       = SksEssentials::getInstance();

    // /nick | /nick set <name> | /nick set <player> <name> | /nick reset [player]
    auto& nickCmd = registrar.getOrCreateCommand(
        "nick",
        app.config().translate("essentials.nick.cmd.desc"),
        CommandPermissionLevel::Any
    );
    nickCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requireOriginPlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        if (auto util = SksEssentials::getInstance().utilityService(); util) {
            static_cast<void>(util->showOwnNick(*player));
        }
    });
    nickCmd.overload<NickSelfParam>().text("set").required("name").execute(
        [](CommandOrigin const& origin, CommandOutput& output, NickSelfParam const& params) {
            auto* player = requireOriginPlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto util = SksEssentials::getInstance().utilityService(); util) {
                static_cast<void>(util->setOwnNick(*player, params.name));
            }
        }
    );
    nickCmd.overload<NickOtherParam>().text("set").required("player").required("name").execute(
        [](CommandOrigin const& origin, CommandOutput& output, NickOtherParam const& params) {
            if (auto util = SksEssentials::getInstance().utilityService(); util) {
                static_cast<void>(util->setOtherNick(origin, output, params.player, params.name));
            }
        }
    );
    nickCmd.overload().text("reset").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requireOriginPlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        if (auto util = SksEssentials::getInstance().utilityService(); util) {
            static_cast<void>(util->resetOwnNick(*player));
        }
    });
    nickCmd.overload<NickResetOtherParam>().text("reset").required("player").execute(
        [](CommandOrigin const& origin, CommandOutput& output, NickResetOtherParam const& params) {
            if (auto util = SksEssentials::getInstance().utilityService(); util) {
                static_cast<void>(util->resetOtherNick(origin, output, params.player));
            }
        }
    );

    // /suicide (alias /die)
    auto& suicideCmd = registrar.getOrCreateCommand(
        "suicide",
        app.config().translate("essentials.suicide.cmd.desc"),
        CommandPermissionLevel::Any
    );
    suicideCmd.alias("die");
    suicideCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requireOriginPlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        if (auto util = SksEssentials::getInstance().utilityService(); util) {
            static_cast<void>(util->suicide(*player));
        }
    });
}

} // namespace sks::essentials

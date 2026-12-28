#include "command/EssentialsCommands.h"

#include "back/BackService.h"
#include "bridge/RankBridge.h"
#include "config/EssentialsConfig.h"
#include "home/HomeService.h"
#include "mod/SksEssentials.h"
#include "rtp/RtpService.h"
#include "sks/core/Core.h"
#include "sks/core/IdentityService.h"
#include "tpa/TpaManager.h"
#include "ui/EssentialsForms.h"
#include "warp/WarpService.h"

#include "ll/api/command/CommandHandle.h"
#include "ll/api/command/CommandRegistrar.h"
#include "ll/api/service/Bedrock.h"

#include "mc/server/commands/CommandOrigin.h"
#include "mc/server/commands/CommandOutput.h"
#include "mc/server/commands/CommandPermissionLevel.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"

#include "fmt/format.h"

#include <cmath>
#include <optional>
#include <string>
#include <string_view>

namespace sks::essentials {

struct NameParam {
    std::string name;
};

struct TargetPlayerParam {
    std::string player;
};

struct TpaSelectorParam {
    std::string target;
};

namespace {

std::string tr(std::string_view key, std::string_view locale) {
    return SksEssentials::getInstance().config().translate(key, locale);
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

std::string dimensionLabel(int32_t dimId, std::string_view locale) {
    switch (dimId) {
    case 0:
        return tr("essentials.dim.overworld", locale);
    case 1:
        return tr("essentials.dim.nether", locale);
    case 2:
        return tr("essentials.dim.end", locale);
    default:
        return fmt1(tr("essentials.dim.custom", locale), std::to_string(dimId));
    }
}

Player* requirePlayer(CommandOrigin const& origin, CommandOutput& output) {
    auto const locale = origin.getLocaleCode();
    if (origin.getOriginType() != CommandOriginType::Player) {
        output.error(tr("essentials.common.player_only", locale));
        return nullptr;
    }
    auto* entity = origin.getEntity();
    if (entity == nullptr) {
        output.error(tr("essentials.common.player_only", locale));
        return nullptr;
    }
    auto* player = static_cast<Player*>(entity);
    if (player->isSimulated()) {
        return nullptr;
    }
    return player;
}

struct ResolvedPlayer {
    std::string xuid;
    std::string displayName;
};

std::optional<ResolvedPlayer> resolveTargetPlayer(std::string_view name) {
    if (name.empty()) {
        return std::nullopt;
    }
    if (auto level = ll::service::getLevel(); level) {
        if (auto* online = level->getPlayer(std::string{name}); online != nullptr) {
            return ResolvedPlayer{
                .xuid        = online->getXuid(),
                .displayName = online->getRealName(),
            };
        }
    }
    auto xuid = sks::core::identity().resolveXuidByName(name);
    if (!xuid.has_value() || xuid->empty()) {
        return std::nullopt;
    }
    auto resolvedName = sks::core::identity().resolveNameByXuid(*xuid);
    return ResolvedPlayer{
        .xuid        = *xuid,
        .displayName = (resolvedName.has_value() && !resolvedName->empty()) ? *resolvedName : std::string{name},
    };
}

} // namespace

void registerEssentialsCommands() {
    auto& registrar = ll::command::CommandRegistrar::getServerInstance();
    auto& app       = SksEssentials::getInstance();

    // /home [name]
    auto& homeCmd = registrar.getOrCreateCommand(
        "home",
        app.config().translate("essentials.home.cmd.desc"),
        CommandPermissionLevel::Any
    );
    homeCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        auto const locale = player->getLocaleCode();
        auto const cfg    = SksEssentials::getInstance().config().get();
        if (!cfg.home.enabled) {
            output.error(tr("essentials.common.feature_disabled", locale));
            return;
        }
        if (!SksEssentials::getInstance().rankBridge().canUseHome(*player)) {
            output.error(tr("essentials.common.no_permission", locale));
            return;
        }
        openHomesForm(*player, false);
    });
    homeCmd.overload<NameParam>().required("name").execute(
        [](CommandOrigin const& origin, CommandOutput& output, NameParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto homeSvc = SksEssentials::getInstance().homeService(); homeSvc) {
                static_cast<void>(homeSvc->teleportHome(*player, params.name));
            }
        }
    );

    // /homes
    auto& homesCmd = registrar.getOrCreateCommand(
        "homes",
        app.config().translate("essentials.home.list.cmd.desc"),
        CommandPermissionLevel::Any
    );
    homesCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        auto const locale = player->getLocaleCode();
        auto const cfg    = SksEssentials::getInstance().config().get();
        if (!cfg.home.enabled) {
            output.error(tr("essentials.common.feature_disabled", locale));
            return;
        }
        if (!SksEssentials::getInstance().rankBridge().canListHomes(*player)) {
            output.error(tr("essentials.common.no_permission", locale));
            return;
        }
        auto homeSvc = SksEssentials::getInstance().homeService();
        if (!homeSvc) {
            return;
        }
        auto const xuid   = player->getXuid();
        auto const homes  = homeSvc->listHomes(xuid);
        int const  maxCnt = homeSvc->getHomeMax(xuid);
        if (homes.empty()) {
            output.success(fmt1(tr("essentials.home.list.empty", locale), std::to_string(maxCnt)));
            return;
        }
        std::string msg = fmt2(
            tr("essentials.home.list.header", locale),
            std::to_string(homes.size()),
            std::to_string(maxCnt)
        );
        for (auto const& rec : homes) {
            msg.push_back('\n');
            msg.append(fmt5(
                tr("essentials.home.list.item", locale),
                rec.name,
                dimensionLabel(rec.location.dimId, locale),
                std::to_string(static_cast<int>(std::lround(rec.location.x))),
                std::to_string(static_cast<int>(std::lround(rec.location.y))),
                std::to_string(static_cast<int>(std::lround(rec.location.z)))
            ));
        }
        output.success(msg);
    });
    homesCmd.overload<TargetPlayerParam>().required("player").execute(
        [](CommandOrigin const& origin, CommandOutput& output, TargetPlayerParam const& params) {
            auto const locale = origin.getLocaleCode();
            auto const cfg    = SksEssentials::getInstance().config().get();
            if (!cfg.home.enabled) {
                output.error(tr("essentials.common.feature_disabled", locale));
                return;
            }
            if (origin.getOriginType() == CommandOriginType::Player) {
                auto* player = requirePlayer(origin, output);
                if (player == nullptr) {
                    return;
                }
                if (!SksEssentials::getInstance().rankBridge().canListOtherHomes(*player)) {
                    output.error(tr("essentials.common.no_permission", player->getLocaleCode()));
                    return;
                }
            } else if (origin.getPermissionsLevel() < CommandPermissionLevel::GameDirectors) {
                output.error(tr("essentials.common.no_permission", locale));
                return;
            }

            auto const target = resolveTargetPlayer(params.player);
            if (!target.has_value()) {
                output.error(fmt1(tr("essentials.common.player_not_found", locale), params.player));
                return;
            }
            auto homeSvc = SksEssentials::getInstance().homeService();
            if (!homeSvc) {
                return;
            }
            auto const homes  = homeSvc->listHomes(target->xuid);
            int const  maxCnt = homeSvc->getHomeMax(target->xuid);
            if (homes.empty()) {
                output.success(fmt2(
                    tr("essentials.home.list.other_empty", locale),
                    target->displayName,
                    std::to_string(maxCnt)
                ));
                return;
            }
            std::string msg = fmt3(
                tr("essentials.home.list.other_header", locale),
                target->displayName,
                std::to_string(homes.size()),
                std::to_string(maxCnt)
            );
            for (auto const& rec : homes) {
                msg.push_back('\n');
                msg.append(fmt5(
                    tr("essentials.home.list.item", locale),
                    rec.name,
                    dimensionLabel(rec.location.dimId, locale),
                    std::to_string(static_cast<int>(std::lround(rec.location.x))),
                    std::to_string(static_cast<int>(std::lround(rec.location.y))),
                    std::to_string(static_cast<int>(std::lround(rec.location.z)))
                ));
            }
            output.success(msg);
        }
    );

    // /sethome <name>
    auto& setHomeCmd = registrar.getOrCreateCommand(
        "sethome",
        app.config().translate("essentials.home.set.cmd.desc"),
        CommandPermissionLevel::Any
    );
    setHomeCmd.overload<NameParam>().required("name").execute(
        [](CommandOrigin const& origin, CommandOutput& output, NameParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto homeSvc = SksEssentials::getInstance().homeService(); homeSvc) {
                static_cast<void>(homeSvc->setHome(*player, params.name));
            }
        }
    );

    // /delhome <name>
    auto& delHomeCmd = registrar.getOrCreateCommand(
        "delhome",
        app.config().translate("essentials.home.del.cmd.desc"),
        CommandPermissionLevel::Any
    );
    delHomeCmd.overload<NameParam>().required("name").execute(
        [](CommandOrigin const& origin, CommandOutput& output, NameParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto homeSvc = SksEssentials::getInstance().homeService(); homeSvc) {
                static_cast<void>(homeSvc->deleteHome(*player, params.name));
            }
        }
    );

    // /warp [name]
    auto& warpCmd = registrar.getOrCreateCommand(
        "warp",
        app.config().translate("essentials.warp.cmd.desc"),
        CommandPermissionLevel::Any
    );
    warpCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        auto const locale = player->getLocaleCode();
        auto const cfg    = SksEssentials::getInstance().config().get();
        if (!cfg.warp.enabled) {
            output.error(tr("essentials.common.feature_disabled", locale));
            return;
        }
        if (!SksEssentials::getInstance().rankBridge().canUseWarp(*player)) {
            output.error(tr("essentials.common.no_permission", locale));
            return;
        }
        openWarpsForm(*player, false);
    });
    warpCmd.overload<NameParam>().required("name").execute(
        [](CommandOrigin const& origin, CommandOutput& output, NameParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto warpSvc = SksEssentials::getInstance().warpService(); warpSvc) {
                static_cast<void>(warpSvc->teleportWarp(*player, params.name));
            }
        }
    );

    // /warps
    auto& warpsCmd = registrar.getOrCreateCommand(
        "warps",
        app.config().translate("essentials.warp.list.cmd.desc"),
        CommandPermissionLevel::Any
    );
    warpsCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        auto const locale = player->getLocaleCode();
        auto const cfg    = SksEssentials::getInstance().config().get();
        if (!cfg.warp.enabled) {
            output.error(tr("essentials.common.feature_disabled", locale));
            return;
        }
        if (!SksEssentials::getInstance().rankBridge().canListWarps(*player)) {
            output.error(tr("essentials.common.no_permission", locale));
            return;
        }
        auto warpSvc = SksEssentials::getInstance().warpService();
        if (!warpSvc) {
            return;
        }
        auto const warps = warpSvc->listWarps();
        if (warps.empty()) {
            output.success(tr("essentials.warp.list.empty", locale));
            return;
        }
        std::string msg = fmt1(tr("essentials.warp.list.header", locale), std::to_string(warps.size()));
        for (auto const& rec : warps) {
            msg.push_back('\n');
            msg.append(fmt5(
                tr("essentials.warp.list.item", locale),
                rec.name,
                dimensionLabel(rec.location.dimId, locale),
                std::to_string(static_cast<int>(std::lround(rec.location.x))),
                std::to_string(static_cast<int>(std::lround(rec.location.y))),
                std::to_string(static_cast<int>(std::lround(rec.location.z)))
            ));
        }
        output.success(msg);
    });

    // /setwarp <name>
    auto& setWarpCmd = registrar.getOrCreateCommand(
        "setwarp",
        app.config().translate("essentials.warp.set.cmd.desc"),
        CommandPermissionLevel::Any
    );
    setWarpCmd.overload<NameParam>().required("name").execute(
        [](CommandOrigin const& origin, CommandOutput& output, NameParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto warpSvc = SksEssentials::getInstance().warpService(); warpSvc) {
                static_cast<void>(warpSvc->setWarp(*player, params.name));
            }
        }
    );

    // /delwarp <name>
    auto& delWarpCmd = registrar.getOrCreateCommand(
        "delwarp",
        app.config().translate("essentials.warp.del.cmd.desc"),
        CommandPermissionLevel::Any
    );
    delWarpCmd.overload<NameParam>().required("name").execute(
        [](CommandOrigin const& origin, CommandOutput& output, NameParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto warpSvc = SksEssentials::getInstance().warpService(); warpSvc) {
                static_cast<void>(warpSvc->deleteWarp(*player, params.name));
            }
        }
    );

    // /spawn
    auto& spawnCmd = registrar.getOrCreateCommand(
        "spawn",
        app.config().translate("essentials.spawn.cmd.desc"),
        CommandPermissionLevel::Any
    );
    spawnCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        if (auto warpSvc = SksEssentials::getInstance().warpService(); warpSvc) {
            static_cast<void>(warpSvc->teleportSpawn(*player));
        }
    });

    // /setspawn
    auto& setSpawnCmd = registrar.getOrCreateCommand(
        "setspawn",
        app.config().translate("essentials.spawn.set.cmd.desc"),
        CommandPermissionLevel::Any
    );
    setSpawnCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        if (auto warpSvc = SksEssentials::getInstance().warpService(); warpSvc) {
            static_cast<void>(warpSvc->setSpawn(*player));
        }
    });

    // /tpa <player>
    auto& tpaCmd = registrar.getOrCreateCommand(
        "tpa",
        app.config().translate("essentials.tpa.cmd.desc"),
        CommandPermissionLevel::Any
    );
    tpaCmd.overload<TargetPlayerParam>().required("player").execute(
        [](CommandOrigin const& origin, CommandOutput& output, TargetPlayerParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto tpa = SksEssentials::getInstance().tpaManager(); tpa) {
                static_cast<void>(tpa->sendRequest(*player, params.player, TpaKind::ToTarget));
            }
        }
    );

    // /tpahere <player>
    auto& tpaHereCmd = registrar.getOrCreateCommand(
        "tpahere",
        app.config().translate("essentials.tpahere.cmd.desc"),
        CommandPermissionLevel::Any
    );
    tpaHereCmd.overload<TargetPlayerParam>().required("player").execute(
        [](CommandOrigin const& origin, CommandOutput& output, TargetPlayerParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto tpa = SksEssentials::getInstance().tpaManager(); tpa) {
                static_cast<void>(tpa->sendRequest(*player, params.player, TpaKind::HereToSender));
            }
        }
    );

    // /tpaccept [target]
    auto& tpAcceptCmd = registrar.getOrCreateCommand(
        "tpaccept",
        app.config().translate("essentials.tpaccept.cmd.desc"),
        CommandPermissionLevel::Any
    );
    tpAcceptCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        if (auto tpa = SksEssentials::getInstance().tpaManager(); tpa) {
            static_cast<void>(tpa->acceptRequest(*player, std::nullopt));
        }
    });
    tpAcceptCmd.overload<TpaSelectorParam>().required("target").execute(
        [](CommandOrigin const& origin, CommandOutput& output, TpaSelectorParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto tpa = SksEssentials::getInstance().tpaManager(); tpa) {
                static_cast<void>(tpa->acceptRequest(*player, params.target));
            }
        }
    );

    // /tpdeny [target]
    auto& tpDenyCmd = registrar.getOrCreateCommand(
        "tpdeny",
        app.config().translate("essentials.tpdeny.cmd.desc"),
        CommandPermissionLevel::Any
    );
    tpDenyCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        if (auto tpa = SksEssentials::getInstance().tpaManager(); tpa) {
            static_cast<void>(tpa->denyRequest(*player, std::nullopt));
        }
    });
    tpDenyCmd.overload<TpaSelectorParam>().required("target").execute(
        [](CommandOrigin const& origin, CommandOutput& output, TpaSelectorParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto tpa = SksEssentials::getInstance().tpaManager(); tpa) {
                static_cast<void>(tpa->denyRequest(*player, params.target));
            }
        }
    );

    // /back
    auto& backCmd = registrar.getOrCreateCommand(
        "back",
        app.config().translate("essentials.back.cmd.desc"),
        CommandPermissionLevel::Any
    );
    backCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        if (auto back = SksEssentials::getInstance().backService(); back) {
            static_cast<void>(back->teleportBack(*player));
        }
    });

    // /rtp
    auto& rtpCmd = registrar.getOrCreateCommand(
        "rtp",
        app.config().translate("essentials.rtp.cmd.desc"),
        CommandPermissionLevel::Any
    );
    rtpCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        if (auto rtp = SksEssentials::getInstance().rtpService(); rtp) {
            static_cast<void>(rtp->randomTeleport(*player));
        }
    });
}

} // namespace sks::essentials

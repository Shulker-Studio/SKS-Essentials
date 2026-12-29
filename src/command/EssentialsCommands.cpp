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
#include "waypoint/WaypointService.h"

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

enum class HomeAction : int { go, del };
struct HomeActionIdParam {
    HomeAction action{};
    int32_t    id = 0;
};
struct HomeActionNameParam {
    HomeAction  action{};
    std::string name;
};

struct WaypointSetIdParam {
    int32_t id = 0;
};
struct WaypointSetNameParam {
    std::string name;
};

struct WaypointRenameIdParam {
    int32_t     id = 0;
    std::string newName;
};
struct WaypointRenameNameParam {
    std::string name;
    std::string newName;
};

struct TargetPlayerParam {
    std::string player;
};

enum class WarpAction : int { go, del };
struct WarpActionIdParam {
    WarpAction action{};
    int32_t    id = 0;
};
struct WarpActionNameParam {
    WarpAction  action{};
    std::string name;
};

enum class TpaSendAction : int { to, here };
struct TpaSendParam {
    TpaSendAction action{};
    std::string   player;
};

enum class TpaReplyAction : int { accept, deny };
struct TpaReplyParam {
    TpaReplyAction action{};
};
struct TpaReplyTargetParam {
    TpaReplyAction action{};
    std::string    target;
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

    // /home | /home <go|del> <target> | /home set <target> [newName] | /home list [player]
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
    homeCmd.overload<HomeActionIdParam>().required("action").required("id").execute(
        [](CommandOrigin const& origin, CommandOutput& output, HomeActionIdParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto homeSvc = SksEssentials::getInstance().homeService();
            if (!homeSvc) {
                return;
            }
            if (params.action == HomeAction::go) {
                static_cast<void>(homeSvc->teleportHomeByIdOrName(*player, params.id));
            } else {
                static_cast<void>(homeSvc->deleteHomeById(*player, params.id));
            }
        }
    );
    homeCmd.overload<HomeActionNameParam>().required("action").required("name").execute(
        [](CommandOrigin const& origin, CommandOutput& output, HomeActionNameParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto homeSvc = SksEssentials::getInstance().homeService();
            if (!homeSvc) {
                return;
            }
            if (params.action == HomeAction::go) {
                static_cast<void>(homeSvc->teleportHome(*player, params.name));
            } else {
                static_cast<void>(homeSvc->deleteHome(*player, params.name));
            }
        }
    );
    homeCmd.overload<WaypointSetIdParam>().text("set").required("id").execute(
        [](CommandOrigin const& origin, CommandOutput& output, WaypointSetIdParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto homeSvc = SksEssentials::getInstance().homeService(); homeSvc) {
                static_cast<void>(homeSvc->setHomeById(*player, params.id));
            }
        }
    );
    homeCmd.overload<WaypointSetNameParam>().text("set").required("name").execute(
        [](CommandOrigin const& origin, CommandOutput& output, WaypointSetNameParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto homeSvc = SksEssentials::getInstance().homeService(); homeSvc) {
                static_cast<void>(homeSvc->setHome(*player, params.name));
            }
        }
    );
    homeCmd.overload<WaypointRenameIdParam>().text("set").required("id").required("newName").execute(
        [](CommandOrigin const& origin, CommandOutput& output, WaypointRenameIdParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto homeSvc = SksEssentials::getInstance().homeService(); homeSvc) {
                static_cast<void>(homeSvc->renameHomeById(*player, params.id, params.newName));
            }
        }
    );
    homeCmd.overload<WaypointRenameNameParam>().text("set").required("name").required("newName").execute(
        [](CommandOrigin const& origin, CommandOutput& output, WaypointRenameNameParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto homeSvc = SksEssentials::getInstance().homeService(); homeSvc) {
                static_cast<void>(homeSvc->renameHome(*player, params.name, params.newName));
            }
        }
    );
    homeCmd.overload().text("list").execute([](CommandOrigin const& origin, CommandOutput& output) {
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
                WaypointService::formatWaypointTag(rec.id, rec.name),
                dimensionLabel(rec.location.dimId, locale),
                std::to_string(static_cast<int>(std::lround(rec.location.x))),
                std::to_string(static_cast<int>(std::lround(rec.location.y))),
                std::to_string(static_cast<int>(std::lround(rec.location.z)))
            ));
        }
        output.success(msg);
    });
    homeCmd.overload<TargetPlayerParam>().text("list").required("player").execute(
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
                    WaypointService::formatWaypointTag(rec.id, rec.name),
                    dimensionLabel(rec.location.dimId, locale),
                    std::to_string(static_cast<int>(std::lround(rec.location.x))),
                    std::to_string(static_cast<int>(std::lround(rec.location.y))),
                    std::to_string(static_cast<int>(std::lround(rec.location.z)))
                ));
            }
            output.success(msg);
        }
    );

    // /warp | /warp <go|del> <target> | /warp set <target> [newName] | /warp list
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
    warpCmd.overload<WarpActionIdParam>().required("action").required("id").execute(
        [](CommandOrigin const& origin, CommandOutput& output, WarpActionIdParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto warpSvc = SksEssentials::getInstance().warpService();
            if (!warpSvc) {
                return;
            }
            if (params.action == WarpAction::go) {
                static_cast<void>(warpSvc->teleportWarpByIdOrName(*player, params.id));
            } else {
                static_cast<void>(warpSvc->deleteWarpById(*player, params.id));
            }
        }
    );
    warpCmd.overload<WarpActionNameParam>().required("action").required("name").execute(
        [](CommandOrigin const& origin, CommandOutput& output, WarpActionNameParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto warpSvc = SksEssentials::getInstance().warpService();
            if (!warpSvc) {
                return;
            }
            if (params.action == WarpAction::go) {
                static_cast<void>(warpSvc->teleportWarp(*player, params.name));
            } else {
                static_cast<void>(warpSvc->deleteWarp(*player, params.name));
            }
        }
    );
    warpCmd.overload<WaypointSetIdParam>().text("set").required("id").execute(
        [](CommandOrigin const& origin, CommandOutput& output, WaypointSetIdParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto warpSvc = SksEssentials::getInstance().warpService(); warpSvc) {
                static_cast<void>(warpSvc->setWarpById(*player, params.id));
            }
        }
    );
    warpCmd.overload<WaypointSetNameParam>().text("set").required("name").execute(
        [](CommandOrigin const& origin, CommandOutput& output, WaypointSetNameParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto warpSvc = SksEssentials::getInstance().warpService(); warpSvc) {
                static_cast<void>(warpSvc->setWarp(*player, params.name));
            }
        }
    );
    warpCmd.overload<WaypointRenameIdParam>().text("set").required("id").required("newName").execute(
        [](CommandOrigin const& origin, CommandOutput& output, WaypointRenameIdParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto warpSvc = SksEssentials::getInstance().warpService(); warpSvc) {
                static_cast<void>(warpSvc->renameWarpById(*player, params.id, params.newName));
            }
        }
    );
    warpCmd.overload<WaypointRenameNameParam>().text("set").required("name").required("newName").execute(
        [](CommandOrigin const& origin, CommandOutput& output, WaypointRenameNameParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto warpSvc = SksEssentials::getInstance().warpService(); warpSvc) {
                static_cast<void>(warpSvc->renameWarp(*player, params.name, params.newName));
            }
        }
    );
    warpCmd.overload().text("list").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto const locale = origin.getLocaleCode();
        auto const cfg    = SksEssentials::getInstance().config().get();
        if (!cfg.warp.enabled) {
            output.error(tr("essentials.common.feature_disabled", locale));
            return;
        }
        if (origin.getOriginType() == CommandOriginType::Player) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (!SksEssentials::getInstance().rankBridge().canListWarps(*player)) {
                output.error(tr("essentials.common.no_permission", player->getLocaleCode()));
                return;
            }
        } else if (origin.getPermissionsLevel() < CommandPermissionLevel::GameDirectors) {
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
                WaypointService::formatWaypointTag(rec.id, rec.name),
                dimensionLabel(rec.location.dimId, locale),
                std::to_string(static_cast<int>(std::lround(rec.location.x))),
                std::to_string(static_cast<int>(std::lround(rec.location.y))),
                std::to_string(static_cast<int>(std::lround(rec.location.z)))
            ));
        }
        output.success(msg);
    });

    // /spawn | /spawn set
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
    spawnCmd.overload().text("set").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        if (auto warpSvc = SksEssentials::getInstance().warpService(); warpSvc) {
            static_cast<void>(warpSvc->setSpawn(*player));
        }
    });

    // /tpa <to|here> <player> | /tpa <accept|deny> [target] | /tpa list
    auto& tpaCmd = registrar.getOrCreateCommand(
        "tpa",
        app.config().translate("essentials.tpa.cmd.desc"),
        CommandPermissionLevel::Any
    );
    tpaCmd.overload<TpaSendParam>().required("action").required("player").execute(
        [](CommandOrigin const& origin, CommandOutput& output, TpaSendParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto tpa = SksEssentials::getInstance().tpaManager(); tpa) {
                auto const kind = (params.action == TpaSendAction::to) ? TpaKind::ToTarget : TpaKind::HereToSender;
                static_cast<void>(tpa->sendRequest(*player, params.player, kind));
            }
        }
    );
    tpaCmd.overload<TpaReplyParam>().required("action").execute(
        [](CommandOrigin const& origin, CommandOutput& output, TpaReplyParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto tpa = SksEssentials::getInstance().tpaManager();
            if (!tpa) {
                return;
            }
            if (params.action == TpaReplyAction::accept) {
                static_cast<void>(tpa->acceptRequest(*player, std::nullopt));
            } else {
                static_cast<void>(tpa->denyRequest(*player, std::nullopt));
            }
        }
    );
    tpaCmd.overload<TpaReplyTargetParam>().required("action").required("target").execute(
        [](CommandOrigin const& origin, CommandOutput& output, TpaReplyTargetParam const& params) {
            auto* player = requirePlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            auto tpa = SksEssentials::getInstance().tpaManager();
            if (!tpa) {
                return;
            }
            if (params.action == TpaReplyAction::accept) {
                static_cast<void>(tpa->acceptRequest(*player, params.target));
            } else {
                static_cast<void>(tpa->denyRequest(*player, params.target));
            }
        }
    );
    tpaCmd.overload().text("list").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requirePlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        auto const locale = player->getLocaleCode();
        auto const cfg    = SksEssentials::getInstance().config().get();
        if (!cfg.tpa.enabled) {
            output.error(tr("essentials.common.feature_disabled", locale));
            return;
        }
        auto const& ranks = SksEssentials::getInstance().rankBridge();
        if (!ranks.canUseTpa(*player) && !ranks.canUseTpAccept(*player)) {
            output.error(tr("essentials.common.no_permission", locale));
            return;
        }
        auto tpa = SksEssentials::getInstance().tpaManager();
        if (!tpa) {
            return;
        }
        auto const list = tpa->listIncomingRequests(player->getXuid());
        if (list.empty()) {
            output.success(tr("essentials.tpa.list.empty", locale));
            return;
        }
        std::string msg = fmt1(tr("essentials.tpa.list.header", locale), std::to_string(list.size()));
        for (auto const& item : list) {
            msg.push_back('\n');
            auto const key = (item.kind == TpaKind::ToTarget) ? "essentials.tpa.list.item_to"
                                                              : "essentials.tpa.list.item_here";
            msg.append(fmt3(
                tr(key, locale),
                std::to_string(item.id),
                item.senderName,
                std::to_string(item.remainingSeconds)
            ));
        }
        output.success(msg);
    });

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

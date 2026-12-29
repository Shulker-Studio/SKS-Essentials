#include "ui/EssentialsForms.h"

#include "back/BackService.h"
#include "bridge/RankBridge.h"
#include "config/EssentialsConfig.h"
#include "home/HomeService.h"
#include "mod/SksEssentials.h"
#include "rtp/RtpService.h"
#include "sks/core/Core.h"
#include "sks/core/UiHubService.h"
#include "sks/ui/FormHelper.hpp"
#include "teleport/TeleportEngine.h"
#include "utility/UtilityCommands.h"
#include "warp/WarpService.h"

#include "ll/api/form/CustomForm.h"

#include "mc/world/actor/player/Player.h"

#include "fmt/format.h"

#include <cctype>
#include <cmath>
#include <string>
#include <string_view>
#include <variant>

namespace sks::essentials {

namespace {

constexpr std::string_view kModName = "SKS-Essentials";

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

std::string formatCoordButton(int64_t id, std::string const& name, Location const& loc, std::string_view locale) {
    return fmt::format(
        "[ID:{}] {}\n§7{} ({}, {}, {})",
        id,
        name,
        dimensionLabel(loc.dimId, locale),
        static_cast<int>(std::lround(loc.x)),
        static_cast<int>(std::lround(loc.y)),
        static_cast<int>(std::lround(loc.z))
    );
}

bool isResetKeyword(std::string_view raw) {
    size_t start = 0;
    while (start < raw.size() && (raw[start] == ' ' || raw[start] == '\t' || raw[start] == '\r' || raw[start] == '\n')) {
        ++start;
    }
    size_t end = raw.size();
    while (end > start && (raw[end - 1] == ' ' || raw[end - 1] == '\t' || raw[end - 1] == '\r' || raw[end - 1] == '\n')) {
        --end;
    }
    auto const trimmed = raw.substr(start, end - start);
    constexpr std::string_view kReset = "reset";
    if (trimmed.size() != kReset.size()) {
        return false;
    }
    for (size_t i = 0; i < kReset.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(trimmed[i])) != kReset[i]) {
            return false;
        }
    }
    return true;
}

void pushMainNav(std::string_view xuid) {
    sks::core::uiHub().pushNav(kModName, xuid, [](std::string_view playerXuid) {
        if (auto* p = TeleportEngine::findOnlinePlayer(playerXuid); p != nullptr) {
            openEssentialsMainMenu(*p);
        }
    });
}

void openSetHomeForm(Player& player) {
    auto const locale = player.getLocaleCode();
    ll::form::CustomForm form{sks::ui::formatTitle("essentials.set_home", tr("essentials.ui.set_home.title", locale))};
    form.appendInput(
        "name",
        tr("essentials.ui.set_home.label", locale),
        tr("essentials.ui.set_home.placeholder", locale)
    );
    form.sendTo(player, [](Player& p, ll::form::CustomFormResult const& result, ll::form::FormCancelReason reason) {
        if (reason.has_value() || !result.has_value()) {
            return;
        }
        auto it = result->find("name");
        if (it == result->end()) {
            return;
        }
        auto const* name = std::get_if<std::string>(&it->second);
        if (name == nullptr) {
            return;
        }
        if (auto homeSvc = SksEssentials::getInstance().homeService(); homeSvc) {
            static_cast<void>(homeSvc->setHome(p, *name));
        }
    });
}

void openSetWarpForm(Player& player) {
    auto const locale = player.getLocaleCode();
    ll::form::CustomForm form{sks::ui::formatTitle("essentials.set_warp", tr("essentials.ui.set_warp.title", locale))};
    form.appendInput(
        "name",
        tr("essentials.ui.set_warp.label", locale),
        tr("essentials.ui.set_warp.placeholder", locale)
    );
    form.sendTo(player, [](Player& p, ll::form::CustomFormResult const& result, ll::form::FormCancelReason reason) {
        if (reason.has_value() || !result.has_value()) {
            return;
        }
        auto it = result->find("name");
        if (it == result->end()) {
            return;
        }
        auto const* name = std::get_if<std::string>(&it->second);
        if (name == nullptr) {
            return;
        }
        if (auto warpSvc = SksEssentials::getInstance().warpService(); warpSvc) {
            static_cast<void>(warpSvc->setWarp(p, *name));
        }
    });
}

void openNickForm(Player& player) {
    auto const locale = player.getLocaleCode();
    ll::form::CustomForm form{sks::ui::formatTitle("essentials.nick", tr("essentials.ui.nick.title", locale))};
    form.appendInput(
        "nick",
        tr("essentials.ui.nick.label", locale),
        tr("essentials.ui.nick.placeholder", locale)
    );
    form.sendTo(player, [](Player& p, ll::form::CustomFormResult const& result, ll::form::FormCancelReason reason) {
        if (reason.has_value() || !result.has_value()) {
            return;
        }
        auto it = result->find("nick");
        if (it == result->end()) {
            return;
        }
        auto const* nick = std::get_if<std::string>(&it->second);
        if (nick == nullptr) {
            return;
        }
        if (auto util = SksEssentials::getInstance().utilityService(); util) {
            if (isResetKeyword(*nick)) {
                static_cast<void>(util->resetOwnNick(p));
            } else {
                static_cast<void>(util->setOwnNick(p, *nick));
            }
        }
    });
}

} // namespace

void openEssentialsMainMenu(Player& player) {
    auto const locale = player.getLocaleCode();
    auto const cfg    = SksEssentials::getInstance().config().get();
    auto const& ranks = SksEssentials::getInstance().rankBridge();

    sks::ui::PagedSimpleForm form{
        "essentials.main",
        tr("essentials.ui.main.title", locale),
        tr("essentials.ui.main.content", locale),
    };
    form.setPrevLabel(tr("essentials.common.prev_page", locale))
        .setNextLabel(tr("essentials.common.next_page", locale))
        .setBackLabel(tr("essentials.common.back", locale))
        .setShowBack(true);

    if (cfg.home.enabled && ranks.canUseHome(player)) {
        form.addItem(tr("essentials.ui.btn.homes", locale), [](Player& p) {
            pushMainNav(p.getXuid());
            openHomesForm(p, true);
        });
    }
    if (cfg.warp.enabled && ranks.canUseWarp(player)) {
        form.addItem(tr("essentials.ui.btn.warps", locale), [](Player& p) {
            pushMainNav(p.getXuid());
            openWarpsForm(p, true);
        });
    }
    if (cfg.spawn.enabled && ranks.canUseSpawn(player)) {
        form.addItem(tr("essentials.ui.btn.spawn", locale), [](Player& p) {
            sks::core::uiHub().clearNav(p.getXuid());
            if (auto warpSvc = SksEssentials::getInstance().warpService(); warpSvc) {
                static_cast<void>(warpSvc->teleportSpawn(p));
            }
        });
    }
    if (cfg.back.enabled && ranks.canUseBack(player)) {
        form.addItem(tr("essentials.ui.btn.back", locale), [](Player& p) {
            sks::core::uiHub().clearNav(p.getXuid());
            if (auto backSvc = SksEssentials::getInstance().backService(); backSvc) {
                static_cast<void>(backSvc->teleportBack(p));
            }
        });
    }
    if (cfg.rtp.enabled && ranks.canUseRtp(player)) {
        form.addItem(tr("essentials.ui.btn.rtp", locale), [](Player& p) {
            sks::core::uiHub().clearNav(p.getXuid());
            if (auto rtpSvc = SksEssentials::getInstance().rtpService(); rtpSvc) {
                static_cast<void>(rtpSvc->randomTeleport(p));
            }
        });
    }
    if (cfg.home.enabled && ranks.canSetHome(player)) {
        form.addItem(tr("essentials.ui.btn.set_home", locale), [](Player& p) { openSetHomeForm(p); });
    }
    if (cfg.warp.enabled && ranks.canSetWarp(player)) {
        form.addItem(tr("essentials.ui.btn.set_warp", locale), [](Player& p) { openSetWarpForm(p); });
    }
    if (cfg.spawn.enabled && ranks.canSetSpawn(player)) {
        form.addItem(tr("essentials.ui.btn.set_spawn", locale), [](Player& p) {
            if (auto warpSvc = SksEssentials::getInstance().warpService(); warpSvc) {
                static_cast<void>(warpSvc->setSpawn(p));
            }
        });
    }
    if (cfg.nick.enabled && ranks.canUseNick(player)) {
        form.addItem(tr("essentials.ui.btn.nick", locale), [](Player& p) { openNickForm(p); });
    }

    form.sendTo(player);
}

void openHomesForm(Player& player, bool showBack) {
    auto homeSvc = SksEssentials::getInstance().homeService();
    if (!homeSvc) {
        return;
    }

    auto const locale = player.getLocaleCode();
    auto const xuid   = player.getXuid();
    auto const homes  = homeSvc->listHomes(xuid);
    int const  maxCnt = homeSvc->getHomeMax(xuid);

    std::string content = fmt2(
        tr("essentials.ui.homes.content", locale),
        std::to_string(homes.size()),
        std::to_string(maxCnt)
    );
    if (homes.empty()) {
        content = tr("essentials.ui.homes.empty", locale);
    }

    sks::ui::PagedSimpleForm form{
        "essentials.homes",
        tr("essentials.ui.homes.title", locale),
        std::move(content),
    };
    form.setPrevLabel(tr("essentials.common.prev_page", locale))
        .setNextLabel(tr("essentials.common.next_page", locale))
        .setBackLabel(tr("essentials.common.back", locale))
        .setShowBack(showBack);

    for (auto const& rec : homes) {
        int64_t const waypointId = rec.id;
        form.addItem(formatCoordButton(rec.id, rec.name, rec.location, locale), [waypointId](Player& p) {
            sks::core::uiHub().clearNav(p.getXuid());
            if (auto svc = SksEssentials::getInstance().homeService(); svc) {
                static_cast<void>(svc->teleportHomeById(p, waypointId));
            }
        });
    }

    form.sendTo(player);
}

void openWarpsForm(Player& player, bool showBack) {
    auto warpSvc = SksEssentials::getInstance().warpService();
    if (!warpSvc) {
        return;
    }

    auto const locale = player.getLocaleCode();
    auto const warps  = warpSvc->listWarps();

    std::string content = fmt1(tr("essentials.ui.warps.content", locale), std::to_string(warps.size()));
    if (warps.empty()) {
        content = tr("essentials.ui.warps.empty", locale);
    }

    sks::ui::PagedSimpleForm form{
        "essentials.warps",
        tr("essentials.ui.warps.title", locale),
        std::move(content),
    };
    form.setPrevLabel(tr("essentials.common.prev_page", locale))
        .setNextLabel(tr("essentials.common.next_page", locale))
        .setBackLabel(tr("essentials.common.back", locale))
        .setShowBack(showBack);

    for (auto const& rec : warps) {
        int64_t const waypointId = rec.id;
        form.addItem(formatCoordButton(rec.id, rec.name, rec.location, locale), [waypointId](Player& p) {
            sks::core::uiHub().clearNav(p.getXuid());
            if (auto svc = SksEssentials::getInstance().warpService(); svc) {
                static_cast<void>(svc->teleportWarpById(p, waypointId));
            }
        });
    }

    form.sendTo(player);
}

} // namespace sks::essentials

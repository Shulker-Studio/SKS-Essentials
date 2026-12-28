#include "utility/UtilityCommands.h"

#include "bridge/RankBridge.h"
#include "config/EssentialsConfig.h"
#include "mod/SksEssentials.h"
#include "service/EssentialsApiProvider.h"
#include "sks/core/Core.h"
#include "sks/core/IdentityService.h"
#include "sks/ui/FormHelper.hpp"
#include "storage/EssentialsRepository.h"
#include "teleport/TeleportEngine.h"

#include "ll/api/command/CommandHandle.h"
#include "ll/api/command/CommandRegistrar.h"
#include "ll/api/form/ModalForm.h"
#include "ll/api/service/Bedrock.h"

#include "mc/deps/nbt/CompoundTag.h"
#include "mc/deps/shared_types/legacy/actor/ArmorSlot.h"
#include "mc/server/commands/CommandOrigin.h"
#include "mc/server/commands/CommandOutput.h"
#include "mc/server/commands/CommandPermissionLevel.h"
#include "mc/server/commands/CommandRawText.h"
#include "mc/world/actor/player/Inventory.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/actor/player/PlayerInventory.h"
#include "mc/world/attribute/Attribute.h"
#include "mc/world/attribute/AttributeInstance.h"
#include "mc/world/attribute/BaseAttributeMap.h"
#include "mc/world/attribute/MutableAttributeWithContext.h"
#include "mc/world/attribute/SharedAttributes.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/item/enchanting/Enchant.h"
#include "mc/world/item/enchanting/EnchantUtils.h"
#include "mc/world/level/Level.h"

#include "fmt/format.h"

#include <cctype>
#include <string>

namespace sks::essentials {

struct NickRawParam {
    CommandRawText name;
};

struct NickOtherParam {
    std::string    player;
    CommandRawText name;
};

struct UtilityTargetParam {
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

ItemFingerprint captureFingerprint(int slot, ItemStack const& item) {
    return ItemFingerprint{
        .slot         = slot,
        .typeName     = item.getTypeName(),
        .aux          = item.getAuxValue(),
        .count        = item.mCount,
        .userDataSnbt = item.mUserData ? item.mUserData->toString() : std::string{},
    };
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

void setAttributeToMax(Player& player, Attribute const& attr, float fallbackMax) {
    auto mut = player.getMutableAttribute(attr);
    if (mut.mContext->mAttributeMap == nullptr) {
        return;
    }
    float targetVal = fallbackMax;
    if (mut.mInstance->mPtr != nullptr && mut.mInstance->mPtr->mCurrentMaxValue > 0.0f) {
        targetVal = mut.mInstance->mPtr->mCurrentMaxValue;
    }
    static_cast<void>(mut.mContext->mAttributeMap->setCurrentValue(attr, targetVal));
}

void setAttributeValue(Player& player, Attribute const& attr, float value) {
    auto mut = player.getMutableAttribute(attr);
    if (mut.mContext->mAttributeMap == nullptr) {
        return;
    }
    static_cast<void>(mut.mContext->mAttributeMap->setCurrentValue(attr, value));
}

void restoreHunger(Player& player) {
    setAttributeToMax(player, Player::HUNGER(), 20.0f);
    setAttributeToMax(player, Player::SATURATION(), 20.0f);
    setAttributeValue(player, Player::EXHAUSTION(), 0.0f);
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

void UtilityService::clear() { mCooldowns.clear(); }

std::string UtilityService::makeCooldownKey(std::string_view xuid, std::string_view key) {
    std::string out;
    out.reserve(xuid.size() + 1 + key.size());
    out.append(xuid);
    out.push_back('|');
    out.append(key);
    return out;
}

int UtilityService::getRemainingCooldown(std::string_view xuid, std::string_view key) const {
    if (xuid.empty() || key.empty()) {
        return 0;
    }
    auto const it = mCooldowns.find(makeCooldownKey(xuid, key));
    if (it == mCooldowns.end()) {
        return 0;
    }
    auto const now = SteadyClock::now();
    if (it->second <= now) {
        return 0;
    }
    auto const remMs = std::chrono::duration_cast<std::chrono::milliseconds>(it->second - now).count();
    return static_cast<int>((remMs + 999) / 1000);
}

void UtilityService::setCooldown(std::string_view xuid, std::string_view key, int seconds) {
    if (xuid.empty() || key.empty() || seconds <= 0) {
        return;
    }
    mCooldowns.insert_or_assign(makeCooldownKey(xuid, key), SteadyClock::now() + std::chrono::seconds{seconds});
}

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

bool UtilityService::setOwnNick(Player& player, std::string_view rawOrReset) {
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

    auto const trimmed = trimAscii(rawOrReset);
    if (equalsIgnoreCaseAscii(trimmed, "reset")) {
        static_cast<void>(mRepository.deleteNick(player.getXuid()));
        player.sendMessage(tr(mConfig, "essentials.nick.reset", locale));
        return true;
    }

    auto const sanitized = EssentialsApiProvider::sanitizeNick(trimmed, cfg.nick);
    if (!sanitized.has_value()) {
        player.sendMessage(
            fmt2(
                tr(mConfig, "essentials.nick.invalid", locale),
                std::to_string(cfg.nick.maxLength),
                std::to_string(cfg.nick.maxBytes)
            )
        );
        return false;
    }

    mRepository.upsertNick(player.getXuid(), *sanitized);
    player.sendMessage(fmt1(tr(mConfig, "essentials.nick.set", locale), *sanitized));
    return true;
}

bool UtilityService::setOtherNick(
    CommandOrigin const& origin,
    CommandOutput&       output,
    std::string_view     targetName,
    std::string_view     rawOrReset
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

    auto const trimmed = trimAscii(rawOrReset);
    if (equalsIgnoreCaseAscii(trimmed, "reset")) {
        static_cast<void>(mRepository.deleteNick(target->xuid));
        output.success(fmt1(tr(mConfig, "essentials.nick.reset_other", locale), target->displayName));
        if (auto* p = TeleportEngine::findOnlinePlayer(target->xuid); p != nullptr) {
            p->sendMessage(tr(mConfig, "essentials.nick.reset", p->getLocaleCode()));
        }
        return true;
    }

    auto const sanitized = EssentialsApiProvider::sanitizeNick(trimmed, cfg.nick);
    if (!sanitized.has_value()) {
        output.error(
            fmt2(
                tr(mConfig, "essentials.nick.invalid", locale),
                std::to_string(cfg.nick.maxLength),
                std::to_string(cfg.nick.maxBytes)
            )
        );
        return false;
    }

    mRepository.upsertNick(target->xuid, *sanitized);
    output.success(fmt2(tr(mConfig, "essentials.nick.set_other", locale), target->displayName, *sanitized));
    if (auto* p = TeleportEngine::findOnlinePlayer(target->xuid); p != nullptr) {
        p->sendMessage(fmt1(tr(mConfig, "essentials.nick.set", p->getLocaleCode()), *sanitized));
    }
    return true;
}

bool UtilityService::hat(Player& player) {
    auto const locale = player.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.hat.enabled) {
        player.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canUseHat(player)) {
        player.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }
    if (player.isDead() || player.isSpectator()) {
        player.sendMessage(tr(mConfig, "essentials.hat.invalid_state", locale));
        return false;
    }

    int const        slot = player.getSelectedItemSlot();
    ItemStack const& held = player.getSelectedItem();
    if (held.isNull() || held.mCount == 0) {
        player.sendMessage(tr(mConfig, "essentials.hat.empty_hand", locale));
        return false;
    }

    ItemStack const& helmet = player.getArmor(SharedTypes::Legacy::ArmorSlot::Head);
    if (!helmet.isNull() && !player.isCreative() && !player.isOperator()
        && EnchantUtils::hasEnchant(Enchant::Type::CurseOfBinding, helmet)) {
        player.sendMessage(tr(mConfig, "essentials.hat.binding_curse", locale));
        return false;
    }

    // Deep-copy both stacks before mutating any inventory/armor slots.
    ItemStack hatItem   = held.clone();
    ItemStack oldHelmet = helmet.isNull() ? ItemStack::EMPTY_ITEM() : helmet.clone();
    auto&     inv       = *player.mInventory->mInventory;

    if (held.mCount == 1) {
        hatItem.set(1);
        player.setArmor(SharedTypes::Legacy::ArmorSlot::Head, hatItem);
        inv.setItem(slot, oldHelmet);
    } else {
        int emptySlot = -1;
        if (!oldHelmet.isNull()) {
            emptySlot = inv.getFirstEmptySlot();
            if (emptySlot < 0) {
                player.sendMessage(tr(mConfig, "essentials.hat.inventory_full", locale));
                return false;
            }
        }
        ItemStack remaining = held.clone();
        remaining.set(static_cast<int>(held.mCount) - 1);
        hatItem.set(1);
        player.setArmor(SharedTypes::Legacy::ArmorSlot::Head, hatItem);
        inv.setItem(slot, remaining);
        if (!oldHelmet.isNull() && emptySlot >= 0) {
            inv.setItem(emptySlot, oldHelmet);
        }
    }

    player.refreshInventory();
    player.sendMessage(tr(mConfig, "essentials.hat.success", locale));
    return true;
}

bool UtilityService::heal(
    CommandOrigin const&            origin,
    CommandOutput&                  output,
    std::optional<std::string_view> targetName
) {
    auto const locale = origin.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.heal.enabled) {
        output.error(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }

    bool const  isSelf = !targetName.has_value() || targetName->empty();
    Player*     caller = nullptr;
    Player*     target = nullptr;
    std::string callerXuid;
    int         cooldownSec = 0;

    if (origin.getOriginType() == CommandOriginType::Player) {
        caller = requireOriginPlayer(origin, output);
        if (caller == nullptr) {
            return false;
        }
        callerXuid = caller->getXuid();
        bool const allowed = isSelf ? mRankBridge.canUseHeal(*caller) : mRankBridge.canUseHealOthers(*caller);
        if (!allowed) {
            output.error(tr(mConfig, "essentials.common.no_permission", caller->getLocaleCode()));
            return false;
        }
        cooldownSec = mRankBridge.canBypassCooldown(*caller) ? 0 : mRankBridge.getHealCooldown(callerXuid);
        if (cooldownSec > 0) {
            if (int const rem = getRemainingCooldown(callerXuid, "heal"); rem > 0) {
                output.error(
                    fmt1(tr(mConfig, "essentials.utility.cooldown", caller->getLocaleCode()), std::to_string(rem))
                );
                return false;
            }
        }
        target = isSelf ? caller : findOnlinePlayerByName(*targetName);
    } else {
        if (isSelf) {
            output.error(tr(mConfig, "essentials.common.player_only", locale));
            return false;
        }
        if (origin.getPermissionsLevel() < CommandPermissionLevel::GameDirectors) {
            output.error(tr(mConfig, "essentials.common.no_permission", locale));
            return false;
        }
        target = findOnlinePlayerByName(*targetName);
    }

    if (target == nullptr) {
        output.error(fmt1(tr(mConfig, "essentials.common.player_not_found", locale), std::string{*targetName}));
        return false;
    }
    if (target->isDead()) {
        output.error(tr(mConfig, "essentials.common.player_dead", locale));
        return false;
    }

    setAttributeToMax(*target, SharedAttributes::HEALTH(), 20.0f);
    restoreHunger(*target);
    target->stopFire();

    if (cooldownSec > 0 && !callerXuid.empty()) {
        setCooldown(callerXuid, "heal", cooldownSec);
    }

    if (caller == target) {
        output.success(tr(mConfig, "essentials.heal.self", target->getLocaleCode()));
    } else {
        output.success(fmt1(tr(mConfig, "essentials.heal.other", locale), target->getRealName()));
        target->sendMessage(tr(mConfig, "essentials.heal.self", target->getLocaleCode()));
    }
    return true;
}

bool UtilityService::feed(
    CommandOrigin const&            origin,
    CommandOutput&                  output,
    std::optional<std::string_view> targetName
) {
    auto const locale = origin.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.feed.enabled) {
        output.error(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }

    bool const  isSelf = !targetName.has_value() || targetName->empty();
    Player*     caller = nullptr;
    Player*     target = nullptr;
    std::string callerXuid;
    int         cooldownSec = 0;

    if (origin.getOriginType() == CommandOriginType::Player) {
        caller = requireOriginPlayer(origin, output);
        if (caller == nullptr) {
            return false;
        }
        callerXuid = caller->getXuid();
        bool const allowed = isSelf ? mRankBridge.canUseFeed(*caller) : mRankBridge.canUseFeedOthers(*caller);
        if (!allowed) {
            output.error(tr(mConfig, "essentials.common.no_permission", caller->getLocaleCode()));
            return false;
        }
        cooldownSec = mRankBridge.canBypassCooldown(*caller) ? 0 : mRankBridge.getFeedCooldown(callerXuid);
        if (cooldownSec > 0) {
            if (int const rem = getRemainingCooldown(callerXuid, "feed"); rem > 0) {
                output.error(
                    fmt1(tr(mConfig, "essentials.utility.cooldown", caller->getLocaleCode()), std::to_string(rem))
                );
                return false;
            }
        }
        target = isSelf ? caller : findOnlinePlayerByName(*targetName);
    } else {
        if (isSelf) {
            output.error(tr(mConfig, "essentials.common.player_only", locale));
            return false;
        }
        if (origin.getPermissionsLevel() < CommandPermissionLevel::GameDirectors) {
            output.error(tr(mConfig, "essentials.common.no_permission", locale));
            return false;
        }
        target = findOnlinePlayerByName(*targetName);
    }

    if (target == nullptr) {
        output.error(fmt1(tr(mConfig, "essentials.common.player_not_found", locale), std::string{*targetName}));
        return false;
    }
    if (target->isDead()) {
        output.error(tr(mConfig, "essentials.common.player_dead", locale));
        return false;
    }

    restoreHunger(*target);

    if (cooldownSec > 0 && !callerXuid.empty()) {
        setCooldown(callerXuid, "feed", cooldownSec);
    }

    if (caller == target) {
        output.success(tr(mConfig, "essentials.feed.self", target->getLocaleCode()));
    } else {
        output.success(fmt1(tr(mConfig, "essentials.feed.other", locale), target->getRealName()));
        target->sendMessage(tr(mConfig, "essentials.feed.self", target->getLocaleCode()));
    }
    return true;
}

bool UtilityService::openTrashConfirm(Player& player) {
    auto const locale = player.getLocaleCode();
    auto const cfg    = mConfig.get();
    if (!cfg.trash.enabled) {
        player.sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canUseTrash(player)) {
        player.sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }
    if (player.isDead() || player.isSpectator()) {
        player.sendMessage(tr(mConfig, "essentials.trash.invalid_state", locale));
        return false;
    }

    int const        slot = player.getSelectedItemSlot();
    ItemStack const& held = player.getSelectedItem();
    if (held.isNull() || held.mCount == 0) {
        player.sendMessage(tr(mConfig, "essentials.trash.empty_hand", locale));
        return false;
    }

    ItemFingerprint const fingerprint = captureFingerprint(slot, held);
    std::string const     itemLabel   = held.getDescriptionName();
    std::string const     xuid        = player.getXuid();

    ll::form::ModalForm form{
        sks::ui::formatTitle("essentials.trash.confirm", tr(mConfig, "essentials.trash.form.title", locale)),
        fmt2(tr(mConfig, "essentials.trash.form.content", locale), itemLabel, std::to_string(fingerprint.count)),
        tr(mConfig, "essentials.trash.form.confirm", locale),
        tr(mConfig, "essentials.trash.form.cancel", locale),
    };
    form.sendTo(
        player,
        [expectedXuid = xuid, expected = fingerprint](
            Player&,
            ll::form::ModalFormResult  result,
            ll::form::FormCancelReason reason
        ) {
            if (reason.has_value() || !result.has_value()) {
                return;
            }
            if (*result != ll::form::ModalFormSelectedButton::Upper) {
                return;
            }
            if (auto util = SksEssentials::getInstance().utilityService(); util) {
                static_cast<void>(util->confirmTrash(expectedXuid, expected));
            }
        }
    );
    return true;
}

bool UtilityService::confirmTrash(std::string_view playerXuid, ItemFingerprint const& expected) {
    auto* player = TeleportEngine::findOnlinePlayer(playerXuid);
    if (player == nullptr) {
        return false;
    }
    auto const locale = player->getLocaleCode();
    if (!mConfig.get().trash.enabled) {
        player->sendMessage(tr(mConfig, "essentials.common.feature_disabled", locale));
        return false;
    }
    if (!mRankBridge.canUseTrash(*player)) {
        player->sendMessage(tr(mConfig, "essentials.common.no_permission", locale));
        return false;
    }
    if (player->isDead() || player->isSpectator()) {
        player->sendMessage(tr(mConfig, "essentials.trash.invalid_state", locale));
        return false;
    }

    int const        nowSlot = player->getSelectedItemSlot();
    ItemStack const& nowItem = player->getSelectedItem();
    if (nowSlot != expected.slot || nowItem.isNull() || captureFingerprint(nowSlot, nowItem) != expected) {
        player->sendMessage(tr(mConfig, "essentials.trash.changed", locale));
        return false;
    }

    player->mInventory->mInventory->setItem(expected.slot, ItemStack::EMPTY_ITEM());
    player->refreshInventory();
    player->sendMessage(tr(mConfig, "essentials.trash.success", locale));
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

    // /nick | /nick reset | /nick set <player> <name> | /nick <name>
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
    nickCmd.overload().text("reset").execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requireOriginPlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        if (auto util = SksEssentials::getInstance().utilityService(); util) {
            static_cast<void>(util->setOwnNick(*player, "reset"));
        }
    });
    nickCmd.overload<NickOtherParam>().text("set").required("player").required("name").execute(
        [](CommandOrigin const& origin, CommandOutput& output, NickOtherParam const& params) {
            if (auto util = SksEssentials::getInstance().utilityService(); util) {
                static_cast<void>(util->setOtherNick(origin, output, params.player, params.name.mText));
            }
        }
    );
    nickCmd.overload<NickRawParam>().required("name").execute(
        [](CommandOrigin const& origin, CommandOutput& output, NickRawParam const& params) {
            auto* player = requireOriginPlayer(origin, output);
            if (player == nullptr) {
                return;
            }
            if (auto util = SksEssentials::getInstance().utilityService(); util) {
                static_cast<void>(util->setOwnNick(*player, params.name.mText));
            }
        }
    );

    // /hat
    auto& hatCmd = registrar.getOrCreateCommand(
        "hat",
        app.config().translate("essentials.hat.cmd.desc"),
        CommandPermissionLevel::Any
    );
    hatCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requireOriginPlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        if (auto util = SksEssentials::getInstance().utilityService(); util) {
            static_cast<void>(util->hat(*player));
        }
    });

    // /heal [player]
    auto& healCmd = registrar.getOrCreateCommand(
        "heal",
        app.config().translate("essentials.heal.cmd.desc"),
        CommandPermissionLevel::Any
    );
    healCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        if (auto util = SksEssentials::getInstance().utilityService(); util) {
            static_cast<void>(util->heal(origin, output, std::nullopt));
        }
    });
    healCmd.overload<UtilityTargetParam>().required("player").execute(
        [](CommandOrigin const& origin, CommandOutput& output, UtilityTargetParam const& params) {
            if (auto util = SksEssentials::getInstance().utilityService(); util) {
                static_cast<void>(util->heal(origin, output, params.player));
            }
        }
    );

    // /feed [player]
    auto& feedCmd = registrar.getOrCreateCommand(
        "feed",
        app.config().translate("essentials.feed.cmd.desc"),
        CommandPermissionLevel::Any
    );
    feedCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        if (auto util = SksEssentials::getInstance().utilityService(); util) {
            static_cast<void>(util->feed(origin, output, std::nullopt));
        }
    });
    feedCmd.overload<UtilityTargetParam>().required("player").execute(
        [](CommandOrigin const& origin, CommandOutput& output, UtilityTargetParam const& params) {
            if (auto util = SksEssentials::getInstance().utilityService(); util) {
                static_cast<void>(util->feed(origin, output, params.player));
            }
        }
    );

    // /trash
    auto& trashCmd = registrar.getOrCreateCommand(
        "trash",
        app.config().translate("essentials.trash.cmd.desc"),
        CommandPermissionLevel::Any
    );
    trashCmd.overload().execute([](CommandOrigin const& origin, CommandOutput& output) {
        auto* player = requireOriginPlayer(origin, output);
        if (player == nullptr) {
            return;
        }
        if (auto util = SksEssentials::getInstance().utilityService(); util) {
            static_cast<void>(util->openTrashConfirm(*player));
        }
    });

    // /suicide
    auto& suicideCmd = registrar.getOrCreateCommand(
        "suicide",
        app.config().translate("essentials.suicide.cmd.desc"),
        CommandPermissionLevel::Any
    );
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

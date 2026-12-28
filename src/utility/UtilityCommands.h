#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

class CommandOrigin;
class CommandOutput;
class Player;

namespace sks::essentials {

class EssentialsConfigManager;
class EssentialsRepository;
class RankBridge;

struct ItemFingerprint {
    int         slot   = -1;
    std::string typeName;
    short       aux    = 0;
    uint8_t     count  = 0;
    std::string userDataSnbt;

    [[nodiscard]] bool operator==(ItemFingerprint const&) const = default;
};

class UtilityService {
public:
    UtilityService(
        EssentialsConfigManager const& config,
        EssentialsRepository&          repository,
        RankBridge const&              rankBridge
    );

    void clear();

    // /nick
    bool showOwnNick(Player& player) const;
    bool setOwnNick(Player& player, std::string_view rawOrReset);
    bool setOtherNick(
        CommandOrigin const& origin,
        CommandOutput&       output,
        std::string_view     targetName,
        std::string_view     rawOrReset
    );

    // /hat
    bool hat(Player& player);

    // /heal & /feed
    bool heal(CommandOrigin const& origin, CommandOutput& output, std::optional<std::string_view> targetName);
    bool feed(CommandOrigin const& origin, CommandOutput& output, std::optional<std::string_view> targetName);

    // /trash
    bool openTrashConfirm(Player& player);
    bool confirmTrash(std::string_view playerXuid, ItemFingerprint const& expected);

    // /suicide
    bool suicide(Player& player);

private:
    using SteadyClock = std::chrono::steady_clock;

    [[nodiscard]] int  getRemainingCooldown(std::string_view xuid, std::string_view key) const;
    void               setCooldown(std::string_view xuid, std::string_view key, int seconds);
    static std::string makeCooldownKey(std::string_view xuid, std::string_view key);

    EssentialsConfigManager const&                         mConfig;
    EssentialsRepository&                                  mRepository;
    RankBridge const&                                      mRankBridge;
    std::unordered_map<std::string, SteadyClock::time_point> mCooldowns;
};

void registerUtilityCommands();

} // namespace sks::essentials

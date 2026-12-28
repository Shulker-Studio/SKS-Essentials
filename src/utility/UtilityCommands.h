#pragma once

#include <string_view>

class CommandOrigin;
class CommandOutput;
class Player;

namespace sks::essentials {

class EssentialsConfigManager;
class EssentialsRepository;
class RankBridge;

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
    bool setOwnNick(Player& player, std::string_view rawNick);
    bool resetOwnNick(Player& player);
    bool setOtherNick(
        CommandOrigin const& origin,
        CommandOutput&       output,
        std::string_view     targetName,
        std::string_view     rawNick
    );
    bool resetOtherNick(CommandOrigin const& origin, CommandOutput& output, std::string_view targetName);

    // /suicide (/die)
    bool suicide(Player& player);

private:
    EssentialsConfigManager const& mConfig;
    EssentialsRepository&          mRepository;
    RankBridge const&              mRankBridge;
};

void registerUtilityCommands();

} // namespace sks::essentials

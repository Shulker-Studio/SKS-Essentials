#pragma once

#include "storage/EssentialsRepository.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

class Player;

namespace sks::essentials {

class EssentialsConfigManager;
class RankBridge;
class TeleportEngine;

class HomeService {
public:
    HomeService(
        EssentialsConfigManager const& config,
        EssentialsRepository&          repository,
        RankBridge const&              rankBridge,
        TeleportEngine&                teleportEngine
    );

    [[nodiscard]] static bool validateName(std::string_view name);

    [[nodiscard]] std::vector<HomeRecord>   listHomes(std::string_view xuid) const;
    [[nodiscard]] std::optional<HomeRecord> getHome(std::string_view xuid, std::string_view name) const;
    [[nodiscard]] int                       getHomeCount(std::string_view xuid) const;
    [[nodiscard]] int                       getHomeMax(std::string_view xuid) const;

    bool setHome(Player& player, std::string_view name);
    bool deleteHome(Player& player, std::string_view name);
    bool teleportHome(Player& player, std::string_view name);

private:
    EssentialsConfigManager const& mConfig;
    EssentialsRepository&          mRepository;
    RankBridge const&              mRankBridge;
    TeleportEngine&                mTeleportEngine;
};

} // namespace sks::essentials

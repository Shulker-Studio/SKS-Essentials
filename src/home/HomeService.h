#pragma once

#include "storage/EssentialsRepository.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

class Player;

namespace sks::essentials {

class WaypointService;

class HomeService {
public:
    explicit HomeService(WaypointService& waypoints);

    [[nodiscard]] static bool validateName(std::string_view name);

    [[nodiscard]] std::vector<WaypointRecord>   listHomes(std::string_view xuid) const;
    [[nodiscard]] std::optional<WaypointRecord> getHome(std::string_view xuid, std::string_view target) const;
    [[nodiscard]] int                           getHomeCount(std::string_view xuid) const;
    [[nodiscard]] int                           getHomeMax(std::string_view xuid) const;

    bool setHome(Player& player, std::string_view target);
    bool renameHome(Player& player, std::string_view target, std::string_view newName);
    bool deleteHome(Player& player, std::string_view target);
    bool teleportHome(Player& player, std::string_view target);
    bool teleportHomeById(Player& player, int64_t id);

private:
    WaypointService& mWaypoints;
};

} // namespace sks::essentials

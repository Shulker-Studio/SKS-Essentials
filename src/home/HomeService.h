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
    [[nodiscard]] std::optional<WaypointRecord> getHome(std::string_view xuid, std::string_view name) const;
    [[nodiscard]] int                           getHomeCount(std::string_view xuid) const;
    [[nodiscard]] int                           getHomeMax(std::string_view xuid) const;

    bool setHome(Player& player, std::string_view name);
    bool setHomeById(Player& player, int32_t id);
    bool renameHome(Player& player, std::string_view name, std::string_view newName);
    bool renameHomeById(Player& player, int32_t id, std::string_view newName);
    bool deleteHome(Player& player, std::string_view name);
    bool deleteHomeById(Player& player, int32_t id);
    bool teleportHome(Player& player, std::string_view name);
    bool teleportHomeByIdOrName(Player& player, int32_t id);
    bool teleportHomeById(Player& player, int64_t id);

private:
    WaypointService& mWaypoints;
};

} // namespace sks::essentials

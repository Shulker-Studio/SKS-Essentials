#pragma once

#include "storage/EssentialsRepository.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

class Player;

namespace sks::essentials {

class WaypointService;

class WarpService {
public:
    explicit WarpService(WaypointService& waypoints);

    // Warps
    [[nodiscard]] std::vector<WaypointRecord>   listWarps() const;
    [[nodiscard]] std::optional<WaypointRecord> getWarp(std::string_view name) const;
    bool                                        setWarp(Player& player, std::string_view name);
    bool                                        setWarpById(Player& player, int32_t id);
    bool                                        renameWarp(Player& player, std::string_view name, std::string_view newName);
    bool                                        renameWarpById(Player& player, int32_t id, std::string_view newName);
    bool                                        deleteWarp(Player& player, std::string_view name);
    bool                                        deleteWarpById(Player& player, int32_t id);
    bool                                        teleportWarp(Player& player, std::string_view name);
    bool                                        teleportWarpByIdOrName(Player& player, int32_t id);
    bool                                        teleportWarpById(Player& player, int64_t id);

    // Spawn
    [[nodiscard]] std::optional<WaypointRecord> getSpawn() const;
    bool                                        setSpawn(Player& player);
    bool                                        teleportSpawn(Player& player);

private:
    WaypointService& mWaypoints;
};

} // namespace sks::essentials

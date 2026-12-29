#include "warp/WarpService.h"

#include "waypoint/WaypointService.h"

namespace sks::essentials {

WarpService::WarpService(WaypointService& waypoints) : mWaypoints(waypoints) {}

std::vector<WaypointRecord> WarpService::listWarps() const { return mWaypoints.listWarps(); }

std::optional<WaypointRecord> WarpService::getWarp(std::string_view name) const { return mWaypoints.getWarp(name); }

bool WarpService::setWarp(Player& player, std::string_view name) { return mWaypoints.setWarp(player, name); }

bool WarpService::setWarpById(Player& player, int32_t id) { return mWaypoints.setWarpById(player, id); }

bool WarpService::renameWarp(Player& player, std::string_view name, std::string_view newName) {
    return mWaypoints.renameWarp(player, name, newName);
}

bool WarpService::renameWarpById(Player& player, int32_t id, std::string_view newName) {
    return mWaypoints.renameWarpById(player, id, newName);
}

bool WarpService::deleteWarp(Player& player, std::string_view name) { return mWaypoints.deleteWarp(player, name); }

bool WarpService::deleteWarpById(Player& player, int32_t id) { return mWaypoints.deleteWarpById(player, id); }

bool WarpService::teleportWarp(Player& player, std::string_view name) { return mWaypoints.teleportWarp(player, name); }

bool WarpService::teleportWarpByIdOrName(Player& player, int32_t id) {
    return mWaypoints.teleportWarpByIdOrName(player, id);
}

bool WarpService::teleportWarpById(Player& player, int64_t id) { return mWaypoints.teleportWarpById(player, id); }

std::optional<WaypointRecord> WarpService::getSpawn() const { return mWaypoints.getSpawn(); }

bool WarpService::setSpawn(Player& player) { return mWaypoints.setSpawn(player); }

bool WarpService::teleportSpawn(Player& player) { return mWaypoints.teleportSpawn(player); }

} // namespace sks::essentials

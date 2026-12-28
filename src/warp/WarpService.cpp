#include "warp/WarpService.h"

#include "waypoint/WaypointService.h"

namespace sks::essentials {

WarpService::WarpService(WaypointService& waypoints) : mWaypoints(waypoints) {}

std::vector<WaypointRecord> WarpService::listWarps() const { return mWaypoints.listWarps(); }

std::optional<WaypointRecord> WarpService::getWarp(std::string_view target) const {
    return mWaypoints.getWarp(target);
}

bool WarpService::setWarp(Player& player, std::string_view target) { return mWaypoints.setWarp(player, target); }

bool WarpService::renameWarp(Player& player, std::string_view target, std::string_view newName) {
    return mWaypoints.renameWarp(player, target, newName);
}

bool WarpService::deleteWarp(Player& player, std::string_view target) { return mWaypoints.deleteWarp(player, target); }

bool WarpService::teleportWarp(Player& player, std::string_view target) {
    return mWaypoints.teleportWarp(player, target);
}

bool WarpService::teleportWarpById(Player& player, int64_t id) { return mWaypoints.teleportWarpById(player, id); }

std::optional<WaypointRecord> WarpService::getSpawn() const { return mWaypoints.getSpawn(); }

bool WarpService::setSpawn(Player& player) { return mWaypoints.setSpawn(player); }

bool WarpService::teleportSpawn(Player& player) { return mWaypoints.teleportSpawn(player); }

} // namespace sks::essentials

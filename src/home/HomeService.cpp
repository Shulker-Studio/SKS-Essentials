#include "home/HomeService.h"

#include "waypoint/WaypointService.h"

namespace sks::essentials {

HomeService::HomeService(WaypointService& waypoints) : mWaypoints(waypoints) {}

bool HomeService::validateName(std::string_view name) { return WaypointService::validateName(name); }

std::vector<WaypointRecord> HomeService::listHomes(std::string_view xuid) const {
    return mWaypoints.listHomes(xuid);
}

std::optional<WaypointRecord> HomeService::getHome(std::string_view xuid, std::string_view target) const {
    return mWaypoints.getHome(xuid, target);
}

int HomeService::getHomeCount(std::string_view xuid) const { return mWaypoints.getHomeCount(xuid); }

int HomeService::getHomeMax(std::string_view xuid) const { return mWaypoints.getHomeMax(xuid); }

bool HomeService::setHome(Player& player, std::string_view target) { return mWaypoints.setHome(player, target); }

bool HomeService::renameHome(Player& player, std::string_view target, std::string_view newName) {
    return mWaypoints.renameHome(player, target, newName);
}

bool HomeService::deleteHome(Player& player, std::string_view target) { return mWaypoints.deleteHome(player, target); }

bool HomeService::teleportHome(Player& player, std::string_view target) {
    return mWaypoints.teleportHome(player, target);
}

bool HomeService::teleportHomeById(Player& player, int64_t id) { return mWaypoints.teleportHomeById(player, id); }

} // namespace sks::essentials

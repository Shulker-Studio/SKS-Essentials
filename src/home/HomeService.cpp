#include "home/HomeService.h"

#include "waypoint/WaypointService.h"

namespace sks::essentials {

HomeService::HomeService(WaypointService& waypoints) : mWaypoints(waypoints) {}

bool HomeService::validateName(std::string_view name) { return WaypointService::validateName(name); }

std::vector<WaypointRecord> HomeService::listHomes(std::string_view xuid) const {
    return mWaypoints.listHomes(xuid);
}

std::optional<WaypointRecord> HomeService::getHome(std::string_view xuid, std::string_view name) const {
    return mWaypoints.getHome(xuid, name);
}

int HomeService::getHomeCount(std::string_view xuid) const { return mWaypoints.getHomeCount(xuid); }

int HomeService::getHomeMax(std::string_view xuid) const { return mWaypoints.getHomeMax(xuid); }

bool HomeService::setHome(Player& player, std::string_view name) { return mWaypoints.setHome(player, name); }

bool HomeService::setHomeById(Player& player, int32_t id) { return mWaypoints.setHomeById(player, id); }

bool HomeService::renameHome(Player& player, std::string_view name, std::string_view newName) {
    return mWaypoints.renameHome(player, name, newName);
}

bool HomeService::renameHomeById(Player& player, int32_t id, std::string_view newName) {
    return mWaypoints.renameHomeById(player, id, newName);
}

bool HomeService::deleteHome(Player& player, std::string_view name) { return mWaypoints.deleteHome(player, name); }

bool HomeService::deleteHomeById(Player& player, int32_t id) { return mWaypoints.deleteHomeById(player, id); }

bool HomeService::teleportHome(Player& player, std::string_view name) { return mWaypoints.teleportHome(player, name); }

bool HomeService::teleportHomeByIdOrName(Player& player, int32_t id) {
    return mWaypoints.teleportHomeByIdOrName(player, id);
}

bool HomeService::teleportHomeById(Player& player, int64_t id) { return mWaypoints.teleportHomeById(player, id); }

} // namespace sks::essentials

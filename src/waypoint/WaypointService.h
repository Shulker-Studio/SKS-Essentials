#pragma once

#include "storage/EssentialsRepository.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class Player;

namespace sks::essentials {

class EssentialsConfigManager;
class RankBridge;
class TeleportEngine;

class WaypointService {
public:
    WaypointService(
        EssentialsConfigManager const& config,
        EssentialsRepository&          repository,
        RankBridge const&              rankBridge,
        TeleportEngine&                teleportEngine
    );

    [[nodiscard]] static bool        validateName(std::string_view name);
    [[nodiscard]] static std::string formatWaypointTag(int64_t id, std::string_view name);

    // Personal (Home)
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
    bool teleportHomeById(Player& player, int64_t id); // strict ID only (GUI)

    // Server (Warp / Spawn)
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
    bool                                        teleportWarpById(Player& player, int64_t id); // strict ID only (GUI)

    [[nodiscard]] std::optional<WaypointRecord> getSpawn() const;
    bool                                        setSpawn(Player& player);
    bool                                        teleportSpawn(Player& player);

private:
    EssentialsConfigManager const& mConfig;
    EssentialsRepository&          mRepository;
    RankBridge const&              mRankBridge;
    TeleportEngine&                mTeleportEngine;
};

} // namespace sks::essentials

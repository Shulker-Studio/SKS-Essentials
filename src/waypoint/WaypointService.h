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

enum class TargetParseKind : uint8_t {
    Name = 0,
    Id,
    InvalidIdFormat,
};

struct ParsedWaypointTarget {
    TargetParseKind  kind = TargetParseKind::Name;
    int64_t          id   = 0;
    std::string_view name;
};

class WaypointService {
public:
    WaypointService(
        EssentialsConfigManager const& config,
        EssentialsRepository&          repository,
        RankBridge const&              rankBridge,
        TeleportEngine&                teleportEngine
    );

    [[nodiscard]] static bool                 validateName(std::string_view name);
    [[nodiscard]] static ParsedWaypointTarget parseTarget(std::string_view target);
    [[nodiscard]] static std::string          formatWaypointTag(int64_t id, std::string_view name);

    // Personal (Home)
    [[nodiscard]] std::vector<WaypointRecord>   listHomes(std::string_view xuid) const;
    [[nodiscard]] std::optional<WaypointRecord> getHome(std::string_view xuid, std::string_view target) const;
    [[nodiscard]] int                           getHomeCount(std::string_view xuid) const;
    [[nodiscard]] int                           getHomeMax(std::string_view xuid) const;

    bool setHome(Player& player, std::string_view target);
    bool renameHome(Player& player, std::string_view target, std::string_view newName);
    bool deleteHome(Player& player, std::string_view target);
    bool teleportHome(Player& player, std::string_view target);
    bool teleportHomeById(Player& player, int64_t id);

    // Server (Warp / Spawn)
    [[nodiscard]] std::vector<WaypointRecord>   listWarps() const;
    [[nodiscard]] std::optional<WaypointRecord> getWarp(std::string_view target) const;
    bool                                        setWarp(Player& player, std::string_view target);
    bool                                        renameWarp(Player& player, std::string_view target, std::string_view newName);
    bool                                        deleteWarp(Player& player, std::string_view target);
    bool                                        teleportWarp(Player& player, std::string_view target);
    bool                                        teleportWarpById(Player& player, int64_t id);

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

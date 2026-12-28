#pragma once

#include "storage/EssentialsRepository.h"

#include <optional>
#include <string_view>
#include <vector>

class Player;

namespace sks::essentials {

class EssentialsConfigManager;
class RankBridge;
class TeleportEngine;

class WarpService {
public:
    WarpService(
        EssentialsConfigManager const& config,
        EssentialsRepository&          repository,
        RankBridge const&              rankBridge,
        TeleportEngine&                teleportEngine
    );

    // Warps
    [[nodiscard]] std::vector<WarpRecord>   listWarps() const;
    [[nodiscard]] std::optional<WarpRecord> getWarp(std::string_view name) const;
    bool                                    setWarp(Player& player, std::string_view name);
    bool                                    deleteWarp(Player& player, std::string_view name);
    bool                                    teleportWarp(Player& player, std::string_view name);

    // Spawn
    [[nodiscard]] std::optional<Location> getSpawn() const;
    bool                                  setSpawn(Player& player);
    bool                                  teleportSpawn(Player& player);

private:
    EssentialsConfigManager const& mConfig;
    EssentialsRepository&          mRepository;
    RankBridge const&              mRankBridge;
    TeleportEngine&                mTeleportEngine;
};

} // namespace sks::essentials

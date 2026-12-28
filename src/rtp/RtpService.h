#pragma once

class Player;

namespace sks::essentials {

class EssentialsConfigManager;
class RankBridge;
class TeleportEngine;

class RtpService {
public:
    RtpService(EssentialsConfigManager const& config, RankBridge const& rankBridge, TeleportEngine& teleportEngine);

    bool randomTeleport(Player& player);

private:
    EssentialsConfigManager const& mConfig;
    RankBridge const&              mRankBridge;
    TeleportEngine&                mTeleportEngine;
};

} // namespace sks::essentials

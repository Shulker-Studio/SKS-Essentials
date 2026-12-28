#pragma once

#include "ll/api/event/ListenerBase.h"

class Player;

namespace sks::essentials {

class EssentialsConfigManager;
class EssentialsRepository;
class RankBridge;
class TeleportEngine;

class BackService {
public:
    BackService(
        EssentialsConfigManager const& config,
        EssentialsRepository&          repository,
        RankBridge const&              rankBridge,
        TeleportEngine&                teleportEngine
    );
    ~BackService();

    BackService(BackService const&)            = delete;
    BackService(BackService&&)                 = delete;
    BackService& operator=(BackService const&) = delete;
    BackService& operator=(BackService&&)      = delete;

    void start();
    void stop();

    bool teleportBack(Player& player);

private:
    EssentialsConfigManager const& mConfig;
    EssentialsRepository&          mRepository;
    RankBridge const&              mRankBridge;
    TeleportEngine&                mTeleportEngine;
    ll::event::ListenerPtr         mDieListener;
    ll::event::ListenerPtr         mPreTeleportListener;
};

} // namespace sks::essentials

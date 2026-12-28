#pragma once

#include "bridge/RankBridge.h"
#include "config/EssentialsConfig.h"

#include "ll/api/event/ListenerBase.h"
#include "ll/api/mod/NativeMod.h"

#include <memory>

namespace sks::essentials {

class BackService;
class EssentialsApiProvider;
class EssentialsRepository;
class HomeService;
class RtpService;
class TeleportEngine;
class TpaManager;
class UtilityService;
class WarpService;
class WaypointService;

class SksEssentials {
public:
    static SksEssentials& getInstance();

    SksEssentials();
    ~SksEssentials();

    SksEssentials(SksEssentials const&)            = delete;
    SksEssentials(SksEssentials&&)                 = delete;
    SksEssentials& operator=(SksEssentials const&) = delete;
    SksEssentials& operator=(SksEssentials&&)      = delete;

    [[nodiscard]] ll::mod::NativeMod&            getSelf() const { return mSelf; }
    [[nodiscard]] EssentialsConfigManager const& config() const { return mConfig; }
    [[nodiscard]] RankBridge const&              rankBridge() const { return mRankBridge; }

    [[nodiscard]] std::shared_ptr<EssentialsRepository> repository() const { return mRepository; }
    [[nodiscard]] std::shared_ptr<TeleportEngine>       teleportEngine() const { return mTeleportEngine; }
    [[nodiscard]] std::shared_ptr<WaypointService>      waypointService() const { return mWaypointService; }
    [[nodiscard]] std::shared_ptr<HomeService>          homeService() const { return mHomeService; }
    [[nodiscard]] std::shared_ptr<WarpService>          warpService() const { return mWarpService; }
    [[nodiscard]] std::shared_ptr<TpaManager>           tpaManager() const { return mTpaManager; }
    [[nodiscard]] std::shared_ptr<BackService>          backService() const { return mBackService; }
    [[nodiscard]] std::shared_ptr<RtpService>           rtpService() const { return mRtpService; }
    [[nodiscard]] std::shared_ptr<UtilityService>       utilityService() const { return mUtilityService; }

    bool load();
    bool enable();
    bool disable();

private:
    void registerHubEntry();
    void registerPlaceholders();

    ll::mod::NativeMod&                   mSelf;
    EssentialsConfigManager               mConfig;
    RankBridge                            mRankBridge;
    std::shared_ptr<EssentialsRepository> mRepository;
    std::shared_ptr<TeleportEngine>       mTeleportEngine;
    std::shared_ptr<WaypointService>      mWaypointService;
    std::shared_ptr<HomeService>          mHomeService;
    std::shared_ptr<WarpService>          mWarpService;
    std::shared_ptr<TpaManager>            mTpaManager;
    std::shared_ptr<BackService>           mBackService;
    std::shared_ptr<RtpService>            mRtpService;
    std::shared_ptr<UtilityService>        mUtilityService;
    std::shared_ptr<EssentialsApiProvider> mApiProvider;
    ll::event::ListenerPtr                 mCoreReloadListener;
};

} // namespace sks::essentials

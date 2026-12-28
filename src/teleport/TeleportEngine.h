#pragma once

#include "sks/essentials/PreTeleportEvent.h"

#include "ll/api/coro/ConditionVariable.h"
#include "ll/api/coro/CoroTask.h"
#include "ll/api/event/ListenerBase.h"

#include "mc/deps/core/math/Vec3.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

class Player;

namespace sks::essentials {

class EssentialsConfigManager;

enum class TeleportOutcome : uint8_t {
    Success = 0,
    Busy,
    OnCooldown,
    CanceledMove,
    CanceledDamage,
    PlayerOffline,
    PlayerDead,
    Aborted,
    InvalidTarget,
};

struct TeleportRequest {
    std::string                                        playerXuid;
    std::string                                        cooldownOwnerXuid; // empty => defaults to playerXuid
    std::string                                        cooldownKey;
    std::string                                        reason;
    Location                                           target;
    int                                                warmupSeconds   = 0;
    int                                                cooldownSeconds = 0;
    bool                                               cancelOnMove    = true;
    bool                                               cancelOnDamage  = true;
    std::function<void(TeleportOutcome, int)>          onFinish;
};

class TeleportEngine {
public:
    explicit TeleportEngine(EssentialsConfigManager const& config);
    ~TeleportEngine();

    TeleportEngine(TeleportEngine const&)            = delete;
    TeleportEngine(TeleportEngine&&)                 = delete;
    TeleportEngine& operator=(TeleportEngine const&) = delete;
    TeleportEngine& operator=(TeleportEngine&&)      = delete;

    void start();
    void shutdown();

    bool requestTeleport(TeleportRequest req);

    [[nodiscard]] bool            isBusy(std::string_view xuid) const;
    [[nodiscard]] int             getRemainingCooldown(std::string_view ownerXuid, std::string_view key) const;
    [[nodiscard]] static Location captureLocation(Player const& player);
    [[nodiscard]] static Player*  findOnlinePlayer(std::string_view xuid);

private:
    struct SharedState {
        std::atomic_bool             aborted{false};
        ll::coro::ConditionVariable  cv;
    };

    struct WarmupEntry {
        Vec3        startPos{};
        int32_t     startDimId     = 0;
        bool        cancelOnMove   = true;
        bool        cancelOnDamage = true;
        bool        damaged        = false;
    };

    using SteadyClock = std::chrono::steady_clock;

    static ll::coro::CoroTask<void> runWarmupCoro(
        TeleportEngine*              engine,
        std::shared_ptr<SharedState> state,
        TeleportRequest              req
    );

    TeleportOutcome commitTeleport(TeleportRequest const& req, std::string_view cooldownOwner);
    void            setCooldown(std::string_view ownerXuid, std::string_view key, int seconds);
    static void     invokeFinish(
        std::function<void(TeleportOutcome, int)> const& cb,
        TeleportOutcome                                  outcome,
        int                                              remainingSec = 0
    );

    [[nodiscard]] static std::string makeCooldownMapKey(std::string_view ownerXuid, std::string_view key);

    EssentialsConfigManager const&                         mConfig;
    std::shared_ptr<SharedState>                           mSharedState;
    ll::event::ListenerPtr                                 mHurtListener;
    mutable std::mutex                                     mMutex;
    std::unordered_map<std::string, WarmupEntry>           mActiveWarmups;
    std::unordered_map<std::string, SteadyClock::time_point> mCooldowns;
};

} // namespace sks::essentials

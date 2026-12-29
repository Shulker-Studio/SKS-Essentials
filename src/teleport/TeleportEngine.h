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
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

class BlockSource;
class Player;

namespace sks::essentials {

class EssentialsConfigManager;
class EssentialsRepository;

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
    NoSafePos,
    Timeout,
};

struct TeleportRequest {
    std::string                               playerXuid;
    std::string                               cooldownOwnerXuid; // empty => defaults to playerXuid
    std::string                               cooldownKey;
    std::string                               reason;
    Location                                  target;
    int                                       warmupSeconds   = 0;
    int                                       cooldownSeconds = 0;
    bool                                      cancelOnMove    = true;
    bool                                      cancelOnDamage  = true;
    std::function<void(TeleportOutcome, int)> onFinish;
};

struct SafeTeleportRequest {
    std::string                                       playerXuid;
    std::string                                       cooldownOwnerXuid; // empty => defaults to playerXuid
    std::string                                       cooldownKey;
    std::string                                       reason;
    int32_t                                           targetDimId     = 0;
    int                                               initialX        = 0;
    int                                               initialZ        = 0;
    int                                               warmupSeconds   = 0;
    int                                               cooldownSeconds = 0;
    bool                                              cancelOnMove    = true;
    bool                                              cancelOnDamage  = true;
    int                                               maxAttempts     = 1;
    int                                               maxPollCount    = 16;
    std::function<std::optional<std::pair<int, int>>()> sampleNextXZ;
    std::function<void(TeleportOutcome, int)>         onFinish;
    std::function<void()>                             onHoverStart;
};

class TeleportEngine {
public:
    TeleportEngine(EssentialsConfigManager const& config, EssentialsRepository& repository);
    ~TeleportEngine();

    TeleportEngine(TeleportEngine const&)            = delete;
    TeleportEngine(TeleportEngine&&)                 = delete;
    TeleportEngine& operator=(TeleportEngine const&) = delete;
    TeleportEngine& operator=(TeleportEngine&&)      = delete;

    void start();
    void shutdown();

    bool requestTeleport(TeleportRequest req);
    bool startSafeTeleport(SafeTeleportRequest req);

    [[nodiscard]] bool            isBusy(std::string_view xuid) const;
    [[nodiscard]] int             getRemainingCooldown(std::string_view ownerXuid, std::string_view key) const;
    [[nodiscard]] static Location captureLocation(Player const& player);
    [[nodiscard]] static Player*  findOnlinePlayer(std::string_view xuid);

    [[nodiscard]] static std::optional<Location> findSafeY(
        BlockSource const& region,
        int32_t            dimId,
        int                x,
        int                z,
        float              yaw   = 0.0f,
        float              pitch = 0.0f
    );

private:
    using SteadyClock = std::chrono::steady_clock;

    struct SharedState {
        std::atomic_bool            aborted{false};
        ll::coro::ConditionVariable cv;
    };

    struct WarmupEntry {
        Vec3    startPos{};
        int32_t startDimId     = 0;
        bool    cancelOnMove   = true;
        bool    cancelOnDamage = true;
        bool    damaged        = false;
    };

    enum class SafePhase : uint8_t {
        Warmup = 0,
        Hovering,
        ReadyDelay,
    };

    struct SafeTask {
        uint64_t                                            taskId          = 0;
        std::string                                         playerXuid;
        std::string                                         cooldownOwnerXuid;
        std::string                                         cooldownKey;
        std::string                                         reason;
        int32_t                                             targetDimId     = 0;
        int                                                 hoverX          = 0;
        int                                                 hoverZ          = 0;
        float                                               hoverY          = 336.0f;
        Location                                            sourcePos{};
        Vec3                                                startPos{};
        int32_t                                             startDimId      = 0;
        bool                                                cancelOnMove    = true;
        bool                                                cancelOnDamage  = true;
        bool                                                damaged         = false;
        int                                                 cooldownSeconds = 0;
        int                                                 attemptsLeft    = 0;
        int                                                 pollCount       = 0;
        int                                                 maxPollCount    = 16;
        SteadyClock::time_point                             warmupDeadline{};
        SteadyClock::time_point                             hoverDeadline{};
        SafePhase                                           phase = SafePhase::Warmup;
        std::function<std::optional<std::pair<int, int>>()> sampleNextXZ;
        std::function<void(TeleportOutcome, int)>           onFinish;
        std::function<void()>                               onHoverStart;
    };

    static ll::coro::CoroTask<void>
    runWarmupCoro(TeleportEngine* engine, std::shared_ptr<SharedState> state, TeleportRequest req);
    static ll::coro::CoroTask<void> runSafeTaskLoop(TeleportEngine* engine, std::shared_ptr<SharedState> state);
    static ll::coro::CoroTask<void> runRejoinRollbackCoro(
        TeleportEngine*              engine,
        std::shared_ptr<SharedState> state,
        std::string                  xuid,
        Location                     rollbackLoc
    );

    void            ensureSafeLoopRunning();
    TeleportOutcome commitTeleport(TeleportRequest const& req, std::string_view cooldownOwner);
    bool            enterHoverUnlocked(
        std::string_view playerXuid,
        int32_t          targetDimId,
        int              hoverX,
        int              hoverZ,
        Player&          player,
        Location&        outSourcePos,
        float&           outHoverY
    );
    void            setCooldown(std::string_view ownerXuid, std::string_view key, int seconds);
    void            grantFallGraceLocked(std::string_view xuid);

    static void zeroPlayerMotion(Player& player);
    static void invokeFinish(
        std::function<void(TeleportOutcome, int)> const& cb,
        TeleportOutcome                                  outcome,
        int                                              remainingSec = 0
    );

    [[nodiscard]] static std::string makeCooldownMapKey(std::string_view ownerXuid, std::string_view key);

    EssentialsConfigManager const&                           mConfig;
    EssentialsRepository&                                    mRepository;
    std::shared_ptr<SharedState>                             mSharedState;
    std::atomic_bool                                         mSafeLoopRunning{false};
    ll::event::ListenerPtr                                   mHurtHighestListener;
    ll::event::ListenerPtr                                   mHurtLowestListener;
    ll::event::ListenerPtr                                   mUseItemListener;
    ll::event::ListenerPtr                                   mDisconnectListener;
    ll::event::ListenerPtr                                   mJoinListener;
    mutable std::mutex                                       mMutex;
    uint64_t                                                 mNextTaskId = 0;
    std::unordered_map<std::string, WarmupEntry>             mActiveWarmups;
    std::unordered_map<std::string, SafeTask>                mSafeTasks;
    std::unordered_map<std::string, SteadyClock::time_point> mFallGraceUntil;
    std::unordered_map<std::string, SteadyClock::time_point> mCooldowns;
};

} // namespace sks::essentials

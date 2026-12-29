#include "teleport/TeleportEngine.h"

#include "config/EssentialsConfig.h"
#include "mod/SksEssentials.h"
#include "sks/essentials/PreTeleportEvent.h"
#include "storage/EssentialsRepository.h"

#include "ll/api/chrono/GameChrono.h"
#include "ll/api/coro/CoroTask.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/entity/ActorHurtEvent.h"
#include "ll/api/event/player/PlayerDisconnectEvent.h"
#include "ll/api/event/player/PlayerJoinEvent.h"
#include "ll/api/event/player/PlayerUseItemEvent.h"
#include "ll/api/service/Bedrock.h"
#include "ll/api/thread/ServerThreadExecutor.h"

#include "mc/deps/core/math/Vec2.h"
#include "mc/deps/vanilla_components/StateVectorComponent.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/ActorDamageSource.h"
#include "mc/world/actor/BuiltInActorComponents.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/ChunkPos.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/chunk/ChunkSource.h"
#include "mc/world/level/chunk/ChunkState.h"
#include "mc/world/level/chunk/ChunkTerrainDataState.h"
#include "mc/world/level/chunk/LevelChunk.h"
#include "mc/world/level/dimension/Dimension.h"
#include "mc/world/level/dimension/DimensionType.h"
#include "mc/world/level/material/Material.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_set>
#include <utility>
#include <vector>

namespace sks::essentials {

namespace {

constexpr float kHoverHeightMargin = 16.0f;
constexpr float kHoverDropLimit    = 4.0f;
constexpr float kHoverHorizLimitSq = 4.0f; // 2 blocks squared
constexpr auto  kMaxTotalHoverDur  = std::chrono::seconds{20};
constexpr auto  kFallGraceDur      = std::chrono::milliseconds{1500}; // 30 ticks
constexpr int   kNetherMaxFloorY   = 120;                             // headY <= 122

bool isFiniteLocation(Location const& loc) {
    return std::isfinite(loc.x) && std::isfinite(loc.y) && std::isfinite(loc.z) && std::isfinite(loc.yaw)
        && std::isfinite(loc.pitch);
}

bool isHazardBlock(std::string_view typeName) {
    static std::unordered_set<std::string_view> const kHazards{
        "minecraft:lava",
        "minecraft:flowing_lava",
        "minecraft:water",
        "minecraft:flowing_water",
        "minecraft:magma",
        "minecraft:fire",
        "minecraft:soul_fire",
        "minecraft:campfire",
        "minecraft:soul_campfire",
        "minecraft:cactus",
        "minecraft:powder_snow",
        "minecraft:sweet_berry_bush",
        "minecraft:wither_rose",
        "minecraft:pointed_dripstone",
        "minecraft:portal",
        "minecraft:end_portal",
        "minecraft:end_gateway",
        "minecraft:web",
        "minecraft:bubble_column",
    };
    return kHazards.contains(typeName);
}

bool isBlockedHoverItem(std::string_view typeName) {
    return typeName == "minecraft:ender_pearl" || typeName == "minecraft:chorus_fruit"
        || typeName == "minecraft:firework_rocket";
}

bool isPassableSafe(BlockSource const& region, BlockPos const& pos) {
    if (!region.getLiquidBlock(pos).isAir()) {
        return false;
    }
    Block const& block = region.getBlock(pos);
    if (block.isAir()) {
        return true;
    }
    return !region.isSolidBlockingBlock(pos) && !block.getMaterial().mBlocksMotion && !block.getMaterial().mLiquid
        && !isHazardBlock(block.getTypeName());
}

bool isSolidSafeFloor(BlockSource const& region, BlockPos const& pos) {
    Block const& block = region.getBlock(pos);
    return region.isSolidBlockingBlock(pos) && !block.isAir() && !block.getMaterial().mLiquid
        && region.getLiquidBlock(pos).isAir() && !isHazardBlock(block.getTypeName());
}

float computeHoverY(Dimension& dim) {
    return static_cast<float>(dim.getBlockSourceFromMainChunkSource().getMaxHeight()) + kHoverHeightMargin;
}

void triggerChunkLoad(Dimension& dim, int x, int z) {
    if (!dim.mChunkSource) {
        return;
    }
    static_cast<void>(dim.mChunkSource->getOrLoadChunk(
        ChunkPos{BlockPos{x, 0, z}},
        ChunkSource::LoadMode::Deferred,
        true
    ));
}

std::optional<Location> findSafeInChunk(
    BlockSource const& region,
    int32_t            dimId,
    int                centerX,
    int                centerZ,
    float              yaw,
    float              pitch
) {
    constexpr std::array<std::pair<int, int>, 9> kOffsets{{
        {0, 0},
        {4, 0},
        {-4, 0},
        {0, 4},
        {0, -4},
        {4, 4},
        {-4, 4},
        {4, -4},
        {-4, -4},
    }};

    ChunkPos const cp{BlockPos{centerX, 0, centerZ}};
    int const      minX   = cp.x * 16;
    int const      minZ   = cp.z * 16;
    int const      localX = centerX - minX;
    int const      localZ = centerZ - minZ;

    for (auto const [ox, oz] : kOffsets) {
        int const x = minX + ((localX + ox) & 15);
        int const z = minZ + ((localZ + oz) & 15);
        if (auto loc = TeleportEngine::findSafeY(region, dimId, x, z, yaw, pitch); loc.has_value()) {
            return loc;
        }
    }
    return std::nullopt;
}

void logSafeTeleportDiagnostic(
    bool             finalFailure,
    std::string_view reasonTag,
    int32_t          dimId,
    int              x,
    int              z,
    int              pollCount,
    int              maxPollCount,
    int              attemptsLeft,
    Level*           level
) {
    auto& logger = SksEssentials::getInstance().getSelf().getLogger();

    bool        hasAvail     = false;
    bool        hasBsChunk   = false;
    int         loadState    = -1;
    int         terrainState = -1;
    std::string topBlock     = "<none>";
    int         topY         = 0;
    bool        topSolid     = false;

    if (level != nullptr) {
        auto dim = level->getOrCreateDimension(DimensionType{dimId}).lock();
        if (dim && dim->mChunkSource) {
            ChunkPos const cp{BlockPos{x, 0, z}};
            auto const     avail    = dim->mChunkSource->getAvailableChunk(cp);
            auto const     existing = avail ? avail : dim->mChunkSource->getExistingChunk(cp);
            hasAvail                = (avail != nullptr);
            if (existing) {
                loadState    = static_cast<int>(existing->mLoadState->load());
                terrainState = static_cast<int>(existing->mTerrainDataState);
            }
            auto const& region = dim->getBlockSourceFromMainChunkSource();
            hasBsChunk         = (region.getChunk(cp) != nullptr);
            if (hasBsChunk) {
                int const minY = static_cast<int>(region.getMinHeight());
                int const maxY =
                    (dimId == 1) ? std::min(kNetherMaxFloorY + 2, static_cast<int>(region.getMaxHeight()) - 1)
                                 : (static_cast<int>(region.getMaxHeight()) - 1);
                for (int y = maxY; y >= minY; --y) {
                    BlockPos const pos{x, y, z};
                    Block const&   b = region.getBlock(pos);
                    if (!b.isAir()) {
                        topBlock = b.getTypeName();
                        topY     = y;
                        topSolid = region.isSolidBlockingBlock(pos);
                        break;
                    }
                }
            }
        }
    }

    if (finalFailure) {
        logger.warn(
            "SafeTeleport {} at dim={} ({}, {}), poll={}/{}, attemptsLeft={}, chunk(avail={}, bs={}, loadState={}, "
            "terrainState={}), topBlock={}@{}(solid={})",
            reasonTag,
            dimId,
            x,
            z,
            pollCount,
            maxPollCount,
            attemptsLeft,
            hasAvail,
            hasBsChunk,
            loadState,
            terrainState,
            topBlock,
            topY,
            topSolid
        );
    } else {
        logger.debug(
            "SafeTeleport retry ({}) at dim={} ({}, {}), poll={}/{}, attemptsLeft={}, chunk(avail={}, bs={}, "
            "loadState={}, terrainState={}), topBlock={}@{}(solid={})",
            reasonTag,
            dimId,
            x,
            z,
            pollCount,
            maxPollCount,
            attemptsLeft,
            hasAvail,
            hasBsChunk,
            loadState,
            terrainState,
            topBlock,
            topY,
            topSolid
        );
    }
}

void removeListenerSafe(ll::event::ListenerPtr& listener) {
    if (!listener) {
        return;
    }
    try {
        ll::event::EventBus::getInstance().removeListener(listener);
    } catch (...) {}
    listener.reset();
}

} // namespace

TeleportEngine::TeleportEngine(EssentialsConfigManager const& config, EssentialsRepository& repository)
: mConfig(config),
  mRepository(repository),
  mSharedState(std::make_shared<SharedState>()) {}

TeleportEngine::~TeleportEngine() { shutdown(); }

void TeleportEngine::zeroPlayerMotion(Player& player) {
    player.mBuiltInComponents->mStateVectorComponent->mPosDelta = Vec3{0.0f, 0.0f, 0.0f};
    player.lerpMotion(Vec3{0.0f, 0.0f, 0.0f});
    player.setFallDistance(0.0f);
    if (player.isGliding()) {
        player.stopGliding();
    }
}

void TeleportEngine::grantFallGraceLocked(std::string_view xuid) {
    if (xuid.empty()) {
        return;
    }
    auto const expiry = SteadyClock::now() + kFallGraceDur;
    mFallGraceUntil.insert_or_assign(std::string{xuid}, expiry);
}

void TeleportEngine::start() {
    if (mSharedState) {
        mSharedState->aborted.store(true);
        mSharedState->cv.notifyAll(true);
    }
    mSafeLoopRunning.store(false);
    mSharedState = std::make_shared<SharedState>();

    auto& bus = ll::event::EventBus::getInstance();

    if (!mHurtHighestListener) {
        mHurtHighestListener = bus.emplaceListener<ll::event::entity::ActorHurtEvent>(
            [this](ll::event::entity::ActorHurtEvent& ev) {
                auto& actor = ev.self();
                if (!actor.isPlayer()) {
                    return;
                }
                auto const xuid = static_cast<Player&>(actor).getXuid();
                if (xuid.empty()) {
                    return;
                }
                auto const now = SteadyClock::now();
                std::lock_guard lock{mMutex};
                if (auto it = mSafeTasks.find(xuid); it != mSafeTasks.end()) {
                    if (it->second.phase == SafePhase::Hovering || it->second.phase == SafePhase::ReadyDelay) {
                        ev.cancel();
                        return;
                    }
                }
                if (ev.source().isFallDamage()) {
                    if (auto git = mFallGraceUntil.find(xuid); git != mFallGraceUntil.end() && now < git->second) {
                        ev.cancel();
                    }
                }
            },
            ll::event::EventPriority::Highest
        );
    }

    if (!mHurtLowestListener) {
        mHurtLowestListener = bus.emplaceListener<ll::event::entity::ActorHurtEvent>(
            [this](ll::event::entity::ActorHurtEvent& ev) {
                if (ev.isCancelled() || ev.damage() <= 0.0f) {
                    return;
                }
                auto& actor = ev.self();
                if (!actor.isPlayer()) {
                    return;
                }
                auto const xuid = static_cast<Player&>(actor).getXuid();
                if (xuid.empty()) {
                    return;
                }
                std::lock_guard lock{mMutex};
                if (auto it = mActiveWarmups.find(xuid); it != mActiveWarmups.end() && it->second.cancelOnDamage) {
                    it->second.damaged = true;
                }
                if (auto it = mSafeTasks.find(xuid); it != mSafeTasks.end() && it->second.phase == SafePhase::Warmup
                                                     && it->second.cancelOnDamage) {
                    it->second.damaged = true;
                }
            },
            ll::event::EventPriority::Lowest
        );
    }

    if (!mUseItemListener) {
        mUseItemListener = bus.emplaceListener<ll::event::player::PlayerUseItemEvent>(
            [this](ll::event::player::PlayerUseItemEvent& ev) {
                auto const xuid = ev.self().getXuid();
                if (xuid.empty()) {
                    return;
                }
                bool hovering = false;
                {
                    std::lock_guard lock{mMutex};
                    auto            it = mSafeTasks.find(xuid);
                    hovering = it != mSafeTasks.end()
                            && (it->second.phase == SafePhase::Hovering || it->second.phase == SafePhase::ReadyDelay);
                }
                if (hovering && isBlockedHoverItem(ev.item().getTypeName())) {
                    ev.cancel();
                }
            },
            ll::event::EventPriority::Highest
        );
    }

    if (!mDisconnectListener) {
        mDisconnectListener = bus.emplaceListener<ll::event::player::PlayerDisconnectEvent>(
            [this](ll::event::player::PlayerDisconnectEvent& ev) {
                auto const xuid = ev.self().getXuid();
                if (xuid.empty()) {
                    return;
                }
                // Intentionally keep sks_ess_tp_rollbacks record if hovering so PlayerJoinEvent rolls back.
                std::lock_guard lock{mMutex};
                mSafeTasks.erase(xuid);
            },
            ll::event::EventPriority::Normal
        );
    }

    if (!mJoinListener) {
        mJoinListener = bus.emplaceListener<ll::event::player::PlayerJoinEvent>(
            [this](ll::event::player::PlayerJoinEvent& ev) {
                auto& player = ev.self();
                if (player.isSimulated()) {
                    return;
                }
                auto const xuid = player.getXuid();
                if (xuid.empty()) {
                    return;
                }
                auto const rollback = mRepository.getRollback(xuid);
                if (!rollback.has_value()) {
                    return;
                }
                {
                    std::lock_guard lock{mMutex};
                    if (auto it = mSafeTasks.find(xuid);
                        it != mSafeTasks.end()
                        && (it->second.phase == SafePhase::Hovering || it->second.phase == SafePhase::ReadyDelay)) {
                        return;
                    }
                }
                auto state = mSharedState;
                if (!state || state->aborted.load()) {
                    return;
                }
                runRejoinRollbackCoro(this, std::move(state), xuid, rollback->location)
                    .launch(ll::thread::ServerThreadExecutor::getDefault());
            },
            ll::event::EventPriority::Normal
        );
    }

    ensureSafeLoopRunning();
}

void TeleportEngine::shutdown() {
    if (mSharedState) {
        mSharedState->aborted.store(true);
        mSharedState->cv.notifyAll(true);
    }
    mSafeLoopRunning.store(false);

    removeListenerSafe(mHurtHighestListener);
    removeListenerSafe(mHurtLowestListener);
    removeListenerSafe(mUseItemListener);
    removeListenerSafe(mDisconnectListener);
    removeListenerSafe(mJoinListener);

    std::vector<SafeTask> tasksToRollback;
    {
        std::lock_guard lock{mMutex};
        tasksToRollback.reserve(mSafeTasks.size());
        for (auto& [_, task] : mSafeTasks) {
            tasksToRollback.push_back(std::move(task));
        }
        mSafeTasks.clear();
        mActiveWarmups.clear();
        mFallGraceUntil.clear();
        mCooldowns.clear();
    }

    for (auto const& task : tasksToRollback) {
        if (task.phase == SafePhase::Hovering || task.phase == SafePhase::ReadyDelay) {
            if (auto* player = findOnlinePlayer(task.playerXuid); player != nullptr) {
                zeroPlayerMotion(*player);
                player->teleport(
                    Vec3{task.sourcePos.x, task.sourcePos.y, task.sourcePos.z},
                    DimensionType{task.sourcePos.dimId},
                    Vec2{task.sourcePos.pitch, task.sourcePos.yaw}
                );
                mRepository.deleteRollback(task.playerXuid);
            }
            // If offline, keep DB rollback record for next join.
        }
        invokeFinish(task.onFinish, TeleportOutcome::Aborted);
    }
}

void TeleportEngine::ensureSafeLoopRunning() {
    auto state = mSharedState;
    if (!state || state->aborted.load()) {
        return;
    }
    bool expected = false;
    if (mSafeLoopRunning.compare_exchange_strong(expected, true)) {
        runSafeTaskLoop(this, std::move(state)).launch(ll::thread::ServerThreadExecutor::getDefault());
    }
}

Location TeleportEngine::captureLocation(Player const& player) {
    Vec3 const feetPos = player.getFeetPos();
    Vec2 const rot     = player.getRotation(); // x = pitch, y = yaw in BDS
    return Location{
        .dimId = static_cast<int32_t>(player.getDimensionId()),
        .x     = feetPos.x,
        .y     = feetPos.y,
        .z     = feetPos.z,
        .yaw   = rot.y,
        .pitch = rot.x,
    };
}

Player* TeleportEngine::findOnlinePlayer(std::string_view xuid) {
    if (xuid.empty()) {
        return nullptr;
    }
    auto level = ll::service::getLevel();
    if (!level) {
        return nullptr;
    }
    return level->findPlayer([xuid](Player const& candidate) { return candidate.getXuid() == xuid; });
}

std::optional<Location> TeleportEngine::findSafeY(
    BlockSource const& region,
    int32_t            dimId,
    int                x,
    int                z,
    float              yaw,
    float              pitch
) {
    int const minY      = static_cast<int>(region.getMinHeight());
    int const maxY      = static_cast<int>(region.getMaxHeight()) - 1;
    int const maxFloorY = (dimId == 1) ? std::min(kNetherMaxFloorY, maxY - 2) : (maxY - 2);

    for (int floorY = maxFloorY; floorY >= minY; --floorY) {
        BlockPos const floorPos{x, floorY, z};
        BlockPos const feetPos{x, floorY + 1, z};
        BlockPos const headPos{x, floorY + 2, z};
        if (isSolidSafeFloor(region, floorPos) && isPassableSafe(region, feetPos) && isPassableSafe(region, headPos)) {
            return Location{
                .dimId = dimId,
                .x     = static_cast<float>(x) + 0.5f,
                .y     = static_cast<float>(floorY + 1),
                .z     = static_cast<float>(z) + 0.5f,
                .yaw   = yaw,
                .pitch = pitch,
            };
        }
    }
    return std::nullopt;
}

bool TeleportEngine::isBusy(std::string_view xuid) const {
    std::string const key{xuid};
    std::lock_guard   lock{mMutex};
    return mActiveWarmups.contains(key) || mSafeTasks.contains(key);
}

std::string TeleportEngine::makeCooldownMapKey(std::string_view ownerXuid, std::string_view key) {
    std::string out;
    out.reserve(ownerXuid.size() + 1 + key.size());
    out.append(ownerXuid);
    out.push_back('|');
    out.append(key);
    return out;
}

int TeleportEngine::getRemainingCooldown(std::string_view ownerXuid, std::string_view key) const {
    if (ownerXuid.empty() || key.empty()) {
        return 0;
    }
    auto const mapKey = makeCooldownMapKey(ownerXuid, key);
    auto const now    = SteadyClock::now();

    std::lock_guard lock{mMutex};
    auto            it = mCooldowns.find(mapKey);
    if (it == mCooldowns.end() || it->second <= now) {
        return 0;
    }
    auto const remainingMs = std::chrono::duration_cast<std::chrono::milliseconds>(it->second - now).count();
    return static_cast<int>((remainingMs + 999) / 1000);
}

void TeleportEngine::setCooldown(std::string_view ownerXuid, std::string_view key, int seconds) {
    if (ownerXuid.empty() || key.empty() || seconds <= 0) {
        return;
    }
    auto const      mapKey = makeCooldownMapKey(ownerXuid, key);
    auto const      expire = SteadyClock::now() + std::chrono::seconds{seconds};
    std::lock_guard lock{mMutex};
    mCooldowns.insert_or_assign(mapKey, expire);
}

void TeleportEngine::invokeFinish(
    std::function<void(TeleportOutcome, int)> const& cb,
    TeleportOutcome                                  outcome,
    int                                              remainingSec
) {
    if (!cb) {
        return;
    }
    try {
        cb(outcome, remainingSec);
    } catch (...) {}
}

TeleportOutcome TeleportEngine::commitTeleport(TeleportRequest const& req, std::string_view cooldownOwner) {
    auto* player = findOnlinePlayer(req.playerXuid);
    if (player == nullptr) {
        return TeleportOutcome::PlayerOffline;
    }
    if (player->isDead()) {
        return TeleportOutcome::PlayerDead;
    }
    if (!isFiniteLocation(req.target)) {
        return TeleportOutcome::InvalidTarget;
    }

    Location const origin = captureLocation(*player);
    try {
        PreTeleportEvent ev{req.playerXuid, origin, req.target, req.reason};
        ll::event::EventBus::getInstance().publish(ev);
    } catch (...) {}

    // BDS teleport rotation order is Vec2{pitch, yaw}.
    player->teleport(
        Vec3{req.target.x, req.target.y, req.target.z},
        DimensionType{req.target.dimId},
        Vec2{req.target.pitch, req.target.yaw}
    );

    setCooldown(cooldownOwner, req.cooldownKey, req.cooldownSeconds);
    return TeleportOutcome::Success;
}

bool TeleportEngine::enterHoverUnlocked(
    std::string_view playerXuid,
    int32_t          targetDimId,
    int              hoverX,
    int              hoverZ,
    Player&          player,
    Location&        outSourcePos,
    float&           outHoverY
) {
    auto level = ll::service::getLevel();
    if (!level) {
        return false;
    }
    auto dim = level->getOrCreateDimension(DimensionType{targetDimId}).lock();
    if (!dim || !dim->mChunkSource) {
        return false;
    }

    Location const sourcePos = captureLocation(player);
    auto const     res       = mRepository.upsertRollbackSync(
        RollbackRecord{
            .xuid      = std::string{playerXuid},
            .location  = sourcePos,
            .createdAt = EssentialsRepository::nowUnixSeconds(),
        }
    );
    if (!res) {
        return false;
    }

    float const hoverY = computeHoverY(*dim);
    outSourcePos       = sourcePos;
    outHoverY          = hoverY;
    player.stopRiding(true, false, false, true);
    zeroPlayerMotion(player);
    player.teleport(
        Vec3{static_cast<float>(hoverX) + 0.5f, hoverY, static_cast<float>(hoverZ) + 0.5f},
        DimensionType{targetDimId},
        Vec2{sourcePos.pitch, sourcePos.yaw}
    );
    triggerChunkLoad(*dim, hoverX, hoverZ);
    return true;
}

bool TeleportEngine::requestTeleport(TeleportRequest req) {
    if (req.playerXuid.empty()) {
        invokeFinish(req.onFinish, TeleportOutcome::PlayerOffline);
        return false;
    }
    if (!isFiniteLocation(req.target)) {
        invokeFinish(req.onFinish, TeleportOutcome::InvalidTarget);
        return false;
    }

    std::string const cooldownOwner = req.cooldownOwnerXuid.empty() ? req.playerXuid : req.cooldownOwnerXuid;
    if (req.cooldownSeconds > 0) {
        int const remainingCd = getRemainingCooldown(cooldownOwner, req.cooldownKey);
        if (remainingCd > 0) {
            invokeFinish(req.onFinish, TeleportOutcome::OnCooldown, remainingCd);
            return false;
        }
    }

    auto* player = findOnlinePlayer(req.playerXuid);
    if (player == nullptr) {
        invokeFinish(req.onFinish, TeleportOutcome::PlayerOffline);
        return false;
    }
    if (player->isDead()) {
        invokeFinish(req.onFinish, TeleportOutcome::PlayerDead);
        return false;
    }

    {
        std::lock_guard lock{mMutex};
        if (mActiveWarmups.contains(req.playerXuid) || mSafeTasks.contains(req.playerXuid)) {
            invokeFinish(req.onFinish, TeleportOutcome::Busy);
            return false;
        }
        if (req.warmupSeconds > 0) {
            mActiveWarmups.insert_or_assign(
                req.playerXuid,
                WarmupEntry{
                    .startPos       = player->getFeetPos(),
                    .startDimId     = static_cast<int32_t>(player->getDimensionId()),
                    .cancelOnMove   = req.cancelOnMove,
                    .cancelOnDamage = req.cancelOnDamage,
                    .damaged        = false,
                }
            );
        }
    }

    if (req.warmupSeconds <= 0) {
        auto const outcome = commitTeleport(req, cooldownOwner);
        invokeFinish(req.onFinish, outcome);
        return outcome == TeleportOutcome::Success;
    }

    auto state = mSharedState;
    if (!state || state->aborted.load()) {
        {
            std::lock_guard lock{mMutex};
            mActiveWarmups.erase(req.playerXuid);
        }
        invokeFinish(req.onFinish, TeleportOutcome::Aborted);
        return false;
    }

    runWarmupCoro(this, std::move(state), std::move(req)).launch(ll::thread::ServerThreadExecutor::getDefault());
    return true;
}

bool TeleportEngine::startSafeTeleport(SafeTeleportRequest req) {
    if (req.playerXuid.empty()) {
        invokeFinish(req.onFinish, TeleportOutcome::PlayerOffline);
        return false;
    }

    std::string const cooldownOwner = req.cooldownOwnerXuid.empty() ? req.playerXuid : req.cooldownOwnerXuid;
    if (req.cooldownSeconds > 0) {
        int const remainingCd = getRemainingCooldown(cooldownOwner, req.cooldownKey);
        if (remainingCd > 0) {
            invokeFinish(req.onFinish, TeleportOutcome::OnCooldown, remainingCd);
            return false;
        }
    }

    auto* player = findOnlinePlayer(req.playerXuid);
    if (player == nullptr) {
        invokeFinish(req.onFinish, TeleportOutcome::PlayerOffline);
        return false;
    }
    if (player->isDead()) {
        invokeFinish(req.onFinish, TeleportOutcome::PlayerDead);
        return false;
    }

    auto level = ll::service::getLevel();
    if (!level) {
        invokeFinish(req.onFinish, TeleportOutcome::InvalidTarget);
        return false;
    }
    auto dim = level->getOrCreateDimension(DimensionType{req.targetDimId}).lock();
    if (!dim || !dim->mChunkSource) {
        invokeFinish(req.onFinish, TeleportOutcome::InvalidTarget);
        return false;
    }

    bool const        immediateHover = (req.warmupSeconds <= 0);
    std::string const taskXuid       = req.playerXuid;
    int32_t const     targetDimId    = req.targetDimId;
    int const         initialX       = req.initialX;
    int const         initialZ       = req.initialZ;
    uint64_t          assignedTaskId = 0;

    SafeTask task{
        .taskId            = 0,
        .playerXuid        = req.playerXuid,
        .cooldownOwnerXuid = cooldownOwner,
        .cooldownKey       = std::move(req.cooldownKey),
        .reason            = std::move(req.reason),
        .targetDimId       = req.targetDimId,
        .hoverX            = req.initialX,
        .hoverZ            = req.initialZ,
        .sourcePos         = captureLocation(*player),
        .startPos          = player->getFeetPos(),
        .startDimId        = static_cast<int32_t>(player->getDimensionId()),
        .cancelOnMove      = req.cancelOnMove,
        .cancelOnDamage    = req.cancelOnDamage,
        .damaged           = false,
        .cooldownSeconds   = req.cooldownSeconds,
        .attemptsLeft      = std::max(0, req.maxAttempts - 1),
        .pollCount         = 0,
        .maxPollCount      = std::max(1, req.maxPollCount),
        .warmupDeadline    = SteadyClock::now() + std::chrono::seconds{std::max(0, req.warmupSeconds)},
        .phase             = immediateHover ? SafePhase::Hovering : SafePhase::Warmup,
        .sampleNextXZ      = std::move(req.sampleNextXZ),
        .onFinish          = std::move(req.onFinish),
        .onHoverStart      = std::move(req.onHoverStart),
    };

    {
        std::lock_guard lock{mMutex};
        if (mActiveWarmups.contains(taskXuid) || mSafeTasks.contains(taskXuid)) {
            invokeFinish(task.onFinish, TeleportOutcome::Busy);
            return false;
        }
        assignedTaskId = ++mNextTaskId;
        task.taskId    = assignedTaskId;
        mSafeTasks.insert_or_assign(taskXuid, std::move(task));
    }

    if (immediateHover) {
        Location freshSourcePos{};
        float    freshHoverY = 0.0f;
        if (!enterHoverUnlocked(taskXuid, targetDimId, initialX, initialZ, *player, freshSourcePos, freshHoverY)) {
            std::function<void(TeleportOutcome, int)> finishCb;
            {
                std::lock_guard lock{mMutex};
                if (auto it = mSafeTasks.find(taskXuid);
                    it != mSafeTasks.end() && it->second.taskId == assignedTaskId) {
                    finishCb = std::move(it->second.onFinish);
                    mSafeTasks.erase(it);
                }
            }
            invokeFinish(finishCb, TeleportOutcome::Aborted);
            return false;
        }

        std::function<void()> hoverNotify;
        {
            std::lock_guard lock{mMutex};
            if (auto it = mSafeTasks.find(taskXuid); it != mSafeTasks.end() && it->second.taskId == assignedTaskId) {
                it->second.sourcePos     = freshSourcePos;
                it->second.hoverY        = freshHoverY;
                it->second.pollCount     = 0;
                it->second.hoverDeadline = SteadyClock::now() + kMaxTotalHoverDur;
                hoverNotify              = it->second.onHoverStart;
            }
        }
        if (hoverNotify) {
            try {
                hoverNotify();
            } catch (...) {}
        }
    }

    ensureSafeLoopRunning();
    return true;
}

ll::coro::CoroTask<void> TeleportEngine::runWarmupCoro(
    TeleportEngine*              engine,
    std::shared_ptr<SharedState> state,
    TeleportRequest              req
) {
    auto const  deadline    = SteadyClock::now() + std::chrono::seconds{req.warmupSeconds};
    double      tolerance   = engine->mConfig.get().teleport.moveToleranceBlocks;
    double      tolSq       = tolerance * tolerance;
    std::string cooldownOwn = req.cooldownOwnerXuid.empty() ? req.playerXuid : req.cooldownOwnerXuid;

    auto finishAndCleanup = [&](TeleportOutcome outcome) {
        {
            std::lock_guard lock{engine->mMutex};
            engine->mActiveWarmups.erase(req.playerXuid);
        }
        invokeFinish(req.onFinish, outcome);
    };

    while (true) {
        co_await state->cv.waitFor(ll::chrono::ticks{4}, [&state] { return state->aborted.load(); });
        if (state->aborted.load()) {
            co_return;
        }

        auto* player = findOnlinePlayer(req.playerXuid);
        if (player == nullptr) {
            finishAndCleanup(TeleportOutcome::PlayerOffline);
            co_return;
        }
        if (player->isDead()) {
            finishAndCleanup(TeleportOutcome::PlayerDead);
            co_return;
        }

        WarmupEntry snapshot{};
        bool        found = false;
        {
            std::lock_guard lock{engine->mMutex};
            auto            it = engine->mActiveWarmups.find(req.playerXuid);
            if (it != engine->mActiveWarmups.end()) {
                snapshot = it->second;
                found    = true;
            }
        }
        if (!found) {
            invokeFinish(req.onFinish, TeleportOutcome::Aborted);
            co_return;
        }

        if (snapshot.cancelOnDamage && snapshot.damaged) {
            finishAndCleanup(TeleportOutcome::CanceledDamage);
            co_return;
        }

        if (snapshot.cancelOnMove) {
            auto const currentDim = static_cast<int32_t>(player->getDimensionId());
            if (currentDim != snapshot.startDimId) {
                finishAndCleanup(TeleportOutcome::CanceledMove);
                co_return;
            }
            Vec3 const   nowPos = player->getFeetPos();
            double const dx     = static_cast<double>(nowPos.x) - static_cast<double>(snapshot.startPos.x);
            double const dy     = static_cast<double>(nowPos.y) - static_cast<double>(snapshot.startPos.y);
            double const dz     = static_cast<double>(nowPos.z) - static_cast<double>(snapshot.startPos.z);
            if ((dx * dx + dy * dy + dz * dz) > tolSq) {
                finishAndCleanup(TeleportOutcome::CanceledMove);
                co_return;
            }
        }

        if (SteadyClock::now() >= deadline) {
            auto const outcome = engine->commitTeleport(req, cooldownOwn);
            finishAndCleanup(outcome);
            co_return;
        }
    }
}

ll::coro::CoroTask<void> TeleportEngine::runSafeTaskLoop(TeleportEngine* engine, std::shared_ptr<SharedState> state) {
    struct TaskSnapshot {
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
    };

    auto eraseTaskAndTakeFinish = [engine](std::string const& xuid, uint64_t taskId)
        -> std::optional<std::function<void(TeleportOutcome, int)>> {
        std::lock_guard lock{engine->mMutex};
        auto            it = engine->mSafeTasks.find(xuid);
        if (it == engine->mSafeTasks.end() || it->second.taskId != taskId) {
            return std::nullopt;
        }
        auto cb = std::move(it->second.onFinish);
        engine->mSafeTasks.erase(it);
        return cb;
    };

    auto retryOrRollback = [engine](TaskSnapshot const& snap, Player& player, TeleportOutcome failOutcome, Level* level) {
        bool const totalTimedOut = (SteadyClock::now() >= snap.hoverDeadline);
        std::string_view const reasonTag = (failOutcome == TeleportOutcome::Timeout || totalTimedOut) ? "Timeout"
                                                                                                      : "NoSafePos";

        if (!totalTimedOut && snap.attemptsLeft > 0 && snap.sampleNextXZ) {
            logSafeTeleportDiagnostic(
                false,
                reasonTag,
                snap.targetDimId,
                snap.hoverX,
                snap.hoverZ,
                snap.pollCount,
                snap.maxPollCount,
                snap.attemptsLeft,
                level
            );
            std::optional<std::pair<int, int>> next;
            try {
                next = snap.sampleNextXZ();
            } catch (...) {}
            if (next.has_value()) {
                std::shared_ptr<Dimension> dim;
                float                      nextHoverY = snap.hoverY;
                if (level != nullptr) {
                    dim = level->getOrCreateDimension(DimensionType{snap.targetDimId}).lock();
                    if (dim) {
                        nextHoverY = computeHoverY(*dim);
                    }
                }
                bool updated = false;
                {
                    std::lock_guard lock{engine->mMutex};
                    auto            it = engine->mSafeTasks.find(snap.playerXuid);
                    if (it != engine->mSafeTasks.end() && it->second.taskId == snap.taskId) {
                        it->second.attemptsLeft = snap.attemptsLeft - 1;
                        it->second.hoverX       = next->first;
                        it->second.hoverZ       = next->second;
                        it->second.hoverY       = nextHoverY;
                        it->second.pollCount    = 0;
                        it->second.phase        = SafePhase::Hovering;
                        updated                 = true;
                    }
                }
                if (updated) {
                    zeroPlayerMotion(player);
                    player.teleport(
                        Vec3{
                            static_cast<float>(next->first) + 0.5f,
                            nextHoverY,
                            static_cast<float>(next->second) + 0.5f,
                        },
                        DimensionType{snap.targetDimId},
                        Vec2{snap.sourcePos.pitch, snap.sourcePos.yaw}
                    );
                    if (dim) {
                        triggerChunkLoad(*dim, next->first, next->second);
                    }
                }
                return;
            }
        }

        TeleportOutcome const finalOutcome = totalTimedOut ? TeleportOutcome::Timeout : failOutcome;
        logSafeTeleportDiagnostic(
            true,
            totalTimedOut ? "TotalTimeout" : reasonTag,
            snap.targetDimId,
            snap.hoverX,
            snap.hoverZ,
            snap.pollCount,
            snap.maxPollCount,
            snap.attemptsLeft,
            level
        );

        // Exhausted all candidates or exceeded total hover deadline -> single rollback to sourcePos.
        std::optional<std::function<void(TeleportOutcome, int)>> finishCb;
        {
            std::lock_guard lock{engine->mMutex};
            auto            it = engine->mSafeTasks.find(snap.playerXuid);
            if (it == engine->mSafeTasks.end() || it->second.taskId != snap.taskId) {
                return;
            }
            engine->grantFallGraceLocked(snap.playerXuid);
            finishCb = std::move(it->second.onFinish);
            engine->mSafeTasks.erase(it);
        }

        zeroPlayerMotion(player);
        player.teleport(
            Vec3{snap.sourcePos.x, snap.sourcePos.y, snap.sourcePos.z},
            DimensionType{snap.sourcePos.dimId},
            Vec2{snap.sourcePos.pitch, snap.sourcePos.yaw}
        );
        engine->mRepository.deleteRollback(snap.playerXuid);
        if (finishCb.has_value()) {
            invokeFinish(*finishCb, finalOutcome);
        }
    };

    uint64_t step = 0;

    while (!state->aborted.load()) {
        co_await state->cv.waitFor(ll::chrono::ticks{2}, [&state] { return state->aborted.load(); });
        if (state->aborted.load()) {
            co_return;
        }

        ++step;
        bool const   doPin     = (step % 2 == 0); // every 4 ticks
        bool const   doPoll    = (step % 5 == 0); // every 10 ticks
        auto const   now       = SteadyClock::now();
        double const tolerance = engine->mConfig.get().teleport.moveToleranceBlocks;
        double const tolSq     = tolerance * tolerance;
        auto         level     = ll::service::getLevel();

        std::vector<std::string> xuids;
        {
            std::lock_guard lock{engine->mMutex};
            for (auto git = engine->mFallGraceUntil.begin(); git != engine->mFallGraceUntil.end();) {
                if (now >= git->second) {
                    git = engine->mFallGraceUntil.erase(git);
                    continue;
                }
                ++git;
            }
            xuids.reserve(engine->mSafeTasks.size());
            for (auto const& [xuid, _] : engine->mSafeTasks) {
                xuids.push_back(xuid);
            }
        }

        for (auto const& xuid : xuids) {
            if (state->aborted.load()) {
                co_return;
            }

            TaskSnapshot snap{};
            bool         exists = false;
            {
                std::lock_guard lock{engine->mMutex};
                auto            it = engine->mSafeTasks.find(xuid);
                if (it != engine->mSafeTasks.end()) {
                    auto const& t = it->second;
                    snap          = TaskSnapshot{
                                 .taskId            = t.taskId,
                                 .playerXuid        = t.playerXuid,
                                 .cooldownOwnerXuid = t.cooldownOwnerXuid,
                                 .cooldownKey       = t.cooldownKey,
                                 .reason            = t.reason,
                                 .targetDimId       = t.targetDimId,
                                 .hoverX            = t.hoverX,
                                 .hoverZ            = t.hoverZ,
                                 .hoverY            = t.hoverY,
                                 .sourcePos         = t.sourcePos,
                                 .startPos          = t.startPos,
                                 .startDimId        = t.startDimId,
                                 .cancelOnMove      = t.cancelOnMove,
                                 .cancelOnDamage    = t.cancelOnDamage,
                                 .damaged           = t.damaged,
                                 .cooldownSeconds   = t.cooldownSeconds,
                                 .attemptsLeft      = t.attemptsLeft,
                                 .pollCount         = t.pollCount,
                                 .maxPollCount      = t.maxPollCount,
                                 .warmupDeadline    = t.warmupDeadline,
                                 .hoverDeadline     = t.hoverDeadline,
                                 .phase             = t.phase,
                                 .sampleNextXZ      = t.sampleNextXZ,
                    };
                    exists = true;
                }
            }
            if (!exists) {
                continue;
            }

            auto* player = findOnlinePlayer(xuid);
            if (player == nullptr) {
                // Keep rollback DB row when hovering so rejoin rolls back.
                if (auto cb = eraseTaskAndTakeFinish(xuid, snap.taskId); cb.has_value()) {
                    invokeFinish(*cb, TeleportOutcome::PlayerOffline);
                }
                continue;
            }
            if (player->isDead()) {
                auto cb = eraseTaskAndTakeFinish(xuid, snap.taskId);
                if (snap.phase == SafePhase::Hovering || snap.phase == SafePhase::ReadyDelay) {
                    engine->mRepository.deleteRollback(xuid);
                }
                if (cb.has_value()) {
                    invokeFinish(*cb, TeleportOutcome::PlayerDead);
                }
                continue;
            }

            if (snap.phase == SafePhase::Warmup) {
                if (snap.cancelOnDamage && snap.damaged) {
                    if (auto cb = eraseTaskAndTakeFinish(xuid, snap.taskId); cb.has_value()) {
                        invokeFinish(*cb, TeleportOutcome::CanceledDamage);
                    }
                    continue;
                }
                if (snap.cancelOnMove) {
                    auto const   currentDim = static_cast<int32_t>(player->getDimensionId());
                    Vec3 const   nowPos     = player->getFeetPos();
                    double const dx         = static_cast<double>(nowPos.x) - static_cast<double>(snap.startPos.x);
                    double const dy         = static_cast<double>(nowPos.y) - static_cast<double>(snap.startPos.y);
                    double const dz         = static_cast<double>(nowPos.z) - static_cast<double>(snap.startPos.z);
                    if (currentDim != snap.startDimId || (dx * dx + dy * dy + dz * dz) > tolSq) {
                        if (auto cb = eraseTaskAndTakeFinish(xuid, snap.taskId); cb.has_value()) {
                            invokeFinish(*cb, TeleportOutcome::CanceledMove);
                        }
                        continue;
                    }
                }
                if (now >= snap.warmupDeadline) {
                    bool transitioned = false;
                    {
                        std::lock_guard lock{engine->mMutex};
                        auto            it = engine->mSafeTasks.find(xuid);
                        if (it != engine->mSafeTasks.end() && it->second.taskId == snap.taskId) {
                            it->second.phase = SafePhase::Hovering;
                            transitioned     = true;
                        }
                    }
                    if (!transitioned) {
                        continue;
                    }

                    Location freshSourcePos{};
                    float    freshHoverY = 0.0f;
                    if (!engine->enterHoverUnlocked(
                            xuid,
                            snap.targetDimId,
                            snap.hoverX,
                            snap.hoverZ,
                            *player,
                            freshSourcePos,
                            freshHoverY
                        )) {
                        if (auto cb = eraseTaskAndTakeFinish(xuid, snap.taskId); cb.has_value()) {
                            invokeFinish(*cb, TeleportOutcome::Aborted);
                        }
                        continue;
                    }

                    std::function<void()> hoverNotify;
                    {
                        std::lock_guard lock{engine->mMutex};
                        auto            it = engine->mSafeTasks.find(xuid);
                        if (it != engine->mSafeTasks.end() && it->second.taskId == snap.taskId) {
                            it->second.sourcePos     = freshSourcePos;
                            it->second.hoverY        = freshHoverY;
                            it->second.pollCount     = 0;
                            it->second.hoverDeadline = SteadyClock::now() + kMaxTotalHoverDur;
                            hoverNotify              = it->second.onHoverStart;
                        }
                    }
                    if (hoverNotify) {
                        try {
                            hoverNotify();
                        } catch (...) {}
                    }
                }
                continue;
            }

            if (snap.phase == SafePhase::Hovering) {
                if (now >= snap.hoverDeadline) {
                    retryOrRollback(snap, *player, TeleportOutcome::Timeout, level.as_ptr());
                    continue;
                }
                if (doPin) {
                    zeroPlayerMotion(*player);
                    auto const   curDim  = static_cast<int32_t>(player->getDimensionId());
                    Vec3 const   feetPos = player->getFeetPos();
                    float const  targetX = static_cast<float>(snap.hoverX) + 0.5f;
                    float const  targetZ = static_cast<float>(snap.hoverZ) + 0.5f;
                    float const  dx      = feetPos.x - targetX;
                    float const  dz      = feetPos.z - targetZ;
                    if (curDim != snap.targetDimId || feetPos.y < snap.hoverY - kHoverDropLimit
                        || (dx * dx + dz * dz) > kHoverHorizLimitSq) {
                        player->teleport(
                            Vec3{targetX, snap.hoverY, targetZ},
                            DimensionType{snap.targetDimId},
                            Vec2{snap.sourcePos.pitch, snap.sourcePos.yaw}
                        );
                    }
                }
                if (doPoll) {
                    bool chunkReady = false;
                    if (level) {
                        auto dim = level->getOrCreateDimension(DimensionType{snap.targetDimId}).lock();
                        if (dim && dim->mChunkSource) {
                            ChunkPos const cp{BlockPos{snap.hoverX, 0, snap.hoverZ}};
                            auto const     avail = dim->mChunkSource->getAvailableChunk(cp);
                            auto const*    bsChk = dim->getBlockSourceFromMainChunkSource().getChunk(cp);
                            if (avail != nullptr && bsChk != nullptr) {
                                chunkReady = true;
                            }
                        }
                    }

                    int const nextPollCount = snap.pollCount + 1;
                    if (chunkReady) {
                        std::lock_guard lock{engine->mMutex};
                        auto            it = engine->mSafeTasks.find(xuid);
                        if (it != engine->mSafeTasks.end() && it->second.taskId == snap.taskId) {
                            it->second.pollCount = nextPollCount;
                            it->second.phase     = SafePhase::ReadyDelay;
                        }
                    } else if (nextPollCount >= snap.maxPollCount) {
                        retryOrRollback(snap, *player, TeleportOutcome::Timeout, level.as_ptr());
                    } else {
                        std::lock_guard lock{engine->mMutex};
                        auto            it = engine->mSafeTasks.find(xuid);
                        if (it != engine->mSafeTasks.end() && it->second.taskId == snap.taskId) {
                            it->second.pollCount = nextPollCount;
                        }
                    }
                }
                continue;
            }

            // SafePhase::ReadyDelay (>= 1 tick after chunk reached ready)
            std::optional<Location> safeLoc;
            if (level) {
                auto dim = level->getOrCreateDimension(DimensionType{snap.targetDimId}).lock();
                if (dim) {
                    safeLoc = findSafeInChunk(
                        dim->getBlockSourceFromMainChunkSource(),
                        snap.targetDimId,
                        snap.hoverX,
                        snap.hoverZ,
                        snap.sourcePos.yaw,
                        snap.sourcePos.pitch
                    );
                }
            }
            if (safeLoc.has_value()) {
                // Publish PreTeleportEvent with saved sourcePos (never hoverY).
                try {
                    PreTeleportEvent ev{xuid, snap.sourcePos, *safeLoc, snap.reason};
                    ll::event::EventBus::getInstance().publish(ev);
                } catch (...) {}

                zeroPlayerMotion(*player);
                player->teleport(
                    Vec3{safeLoc->x, safeLoc->y, safeLoc->z},
                    DimensionType{safeLoc->dimId},
                    Vec2{safeLoc->pitch, safeLoc->yaw}
                );
                engine->mRepository.deleteRollback(xuid);

                std::optional<std::function<void(TeleportOutcome, int)>> finishCb;
                {
                    std::lock_guard lock{engine->mMutex};
                    engine->grantFallGraceLocked(xuid);
                    if (snap.cooldownSeconds > 0 && !snap.cooldownKey.empty()) {
                        auto const mapKey = makeCooldownMapKey(snap.cooldownOwnerXuid, snap.cooldownKey);
                        engine->mCooldowns.insert_or_assign(
                            mapKey,
                            SteadyClock::now() + std::chrono::seconds{snap.cooldownSeconds}
                        );
                    }
                    auto it = engine->mSafeTasks.find(xuid);
                    if (it != engine->mSafeTasks.end() && it->second.taskId == snap.taskId) {
                        finishCb = std::move(it->second.onFinish);
                        engine->mSafeTasks.erase(it);
                    }
                }
                if (finishCb.has_value()) {
                    invokeFinish(*finishCb, TeleportOutcome::Success);
                }
                continue;
            }

            retryOrRollback(snap, *player, TeleportOutcome::NoSafePos, level.as_ptr());
        }
    }

    engine->mSafeLoopRunning.store(false);
}

ll::coro::CoroTask<void> TeleportEngine::runRejoinRollbackCoro(
    TeleportEngine*              engine,
    std::shared_ptr<SharedState> state,
    std::string                  xuid,
    Location                     rollbackLoc
) {
    co_await state->cv.waitFor(ll::chrono::ticks{2}, [&state] { return state->aborted.load(); });
    if (state->aborted.load()) {
        co_return;
    }

    auto* player = findOnlinePlayer(xuid);
    if (player == nullptr || player->isDead()) {
        co_return;
    }
    {
        std::lock_guard lock{engine->mMutex};
        if (auto it = engine->mSafeTasks.find(xuid);
            it != engine->mSafeTasks.end()
            && (it->second.phase == SafePhase::Hovering || it->second.phase == SafePhase::ReadyDelay)) {
            co_return;
        }
        engine->grantFallGraceLocked(xuid);
    }

    zeroPlayerMotion(*player);
    player->teleport(
        Vec3{rollbackLoc.x, rollbackLoc.y, rollbackLoc.z},
        DimensionType{rollbackLoc.dimId},
        Vec2{rollbackLoc.pitch, rollbackLoc.yaw}
    );
    engine->mRepository.deleteRollback(xuid);
    player->sendMessage(engine->mConfig.translate("essentials.tp.rollback_rejoin", player->getLocaleCode()));
}

} // namespace sks::essentials

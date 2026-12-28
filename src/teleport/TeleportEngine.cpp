#include "teleport/TeleportEngine.h"

#include "config/EssentialsConfig.h"
#include "sks/essentials/PreTeleportEvent.h"

#include "ll/api/chrono/GameChrono.h"
#include "ll/api/coro/CoroTask.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/entity/ActorHurtEvent.h"
#include "ll/api/service/Bedrock.h"
#include "ll/api/thread/ServerThreadExecutor.h"

#include "mc/deps/core/math/Vec2.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/dimension/DimensionType.h"

#include <cmath>
#include <utility>

namespace sks::essentials {

namespace {

bool isFiniteLocation(Location const& loc) {
    return std::isfinite(loc.x) && std::isfinite(loc.y) && std::isfinite(loc.z) && std::isfinite(loc.yaw)
        && std::isfinite(loc.pitch);
}

} // namespace

TeleportEngine::TeleportEngine(EssentialsConfigManager const& config)
: mConfig(config),
  mSharedState(std::make_shared<SharedState>()) {}

TeleportEngine::~TeleportEngine() { shutdown(); }

void TeleportEngine::start() {
    if (mSharedState) {
        mSharedState->aborted.store(true);
        mSharedState->cv.notifyAll(true);
    }
    mSharedState = std::make_shared<SharedState>();

    if (!mHurtListener) {
        auto& bus     = ll::event::EventBus::getInstance();
        mHurtListener = bus.emplaceListener<ll::event::entity::ActorHurtEvent>(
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
                auto            it = mActiveWarmups.find(xuid);
                if (it != mActiveWarmups.end() && it->second.cancelOnDamage) {
                    it->second.damaged = true;
                }
            },
            ll::event::EventPriority::Lowest
        );
    }
}

void TeleportEngine::shutdown() {
    if (mSharedState) {
        mSharedState->aborted.store(true);
        mSharedState->cv.notifyAll(true);
    }

    if (mHurtListener) {
        try {
            ll::event::EventBus::getInstance().removeListener(mHurtListener);
        } catch (...) {}
        mHurtListener.reset();
    }

    std::lock_guard lock{mMutex};
    mActiveWarmups.clear();
    mCooldowns.clear();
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

bool TeleportEngine::isBusy(std::string_view xuid) const {
    std::lock_guard lock{mMutex};
    return mActiveWarmups.contains(std::string{xuid});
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
    if (it == mCooldowns.end()) {
        return 0;
    }
    if (it->second <= now) {
        return 0;
    }
    auto const remainingMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(it->second - now).count();
    return static_cast<int>((remainingMs + 999) / 1000);
}

void TeleportEngine::setCooldown(std::string_view ownerXuid, std::string_view key, int seconds) {
    if (ownerXuid.empty() || key.empty() || seconds <= 0) {
        return;
    }
    auto const mapKey = makeCooldownMapKey(ownerXuid, key);
    auto const expire = SteadyClock::now() + std::chrono::seconds{seconds};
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
        if (mActiveWarmups.contains(req.playerXuid)) {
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

ll::coro::CoroTask<void> TeleportEngine::runWarmupCoro(
    TeleportEngine*              engine,
    std::shared_ptr<SharedState> state,
    TeleportRequest              req
) {
    auto const deadline      = SteadyClock::now() + std::chrono::seconds{req.warmupSeconds};
    double const tolerance   = engine->mConfig.get().teleport.moveToleranceBlocks;
    double const tolSq       = tolerance * tolerance;
    std::string  cooldownOwn = req.cooldownOwnerXuid.empty() ? req.playerXuid : req.cooldownOwnerXuid;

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

} // namespace sks::essentials

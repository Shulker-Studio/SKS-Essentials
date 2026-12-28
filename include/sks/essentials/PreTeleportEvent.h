#pragma once

#include "ll/api/event/Event.h"
#include "ll/api/event/EventId.h"

#include <cstdint>
#include <string>
#include <utility>

namespace sks::essentials {

struct Location {
    int32_t dimId = 0;
    float   x     = 0.0f;
    float   y     = 0.0f;
    float   z     = 0.0f;
    float   yaw   = 0.0f;
    float   pitch = 0.0f;
};

class PreTeleportEvent final : public ll::event::Event {
public:
    PreTeleportEvent(std::string xuid, Location origin, Location target, std::string reason)
    : mXuid(std::move(xuid)),
      mOrigin(origin),
      mTarget(target),
      mReason(std::move(reason)) {}

    [[nodiscard]] std::string const& xuid() const noexcept { return mXuid; }
    [[nodiscard]] Location const&    origin() const noexcept { return mOrigin; }
    [[nodiscard]] Location const&    target() const noexcept { return mTarget; }
    [[nodiscard]] std::string const& reason() const noexcept { return mReason; }

    [[nodiscard]] ll::event::EventId getId() const override { return ll::event::getEventId<PreTeleportEvent>; }

private:
    std::string mXuid;
    Location    mOrigin;
    Location    mTarget;
    std::string mReason;
};

} // namespace sks::essentials

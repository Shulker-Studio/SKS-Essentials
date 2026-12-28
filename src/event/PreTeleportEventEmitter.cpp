#include "event/PreTeleportEventEmitter.h"

#include "sks/essentials/PreTeleportEvent.h"

#include "ll/api/event/Emitter.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/mod/NativeMod.h"

#include <memory>

namespace sks::essentials {

namespace {

std::unique_ptr<ll::event::EmitterBase> preTeleportEmitterFactory();

class PreTeleportEventEmitter final : public ll::event::Emitter<preTeleportEmitterFactory, PreTeleportEvent> {};

std::unique_ptr<ll::event::EmitterBase> preTeleportEmitterFactory() {
    return std::make_unique<PreTeleportEventEmitter>();
}

} // namespace

void registerPreTeleportEventEmitter() {
    try {
        auto& bus = ll::event::EventBus::getInstance();
        if (!bus.hasEvent(ll::event::getEventId<PreTeleportEvent>)) {
            bus.setEventEmitter<PreTeleportEvent>(preTeleportEmitterFactory, ll::mod::NativeMod::current());
        }
    } catch (...) {}
}

} // namespace sks::essentials

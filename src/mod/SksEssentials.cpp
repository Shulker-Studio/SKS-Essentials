#include "mod/SksEssentials.h"

#include "ll/api/mod/RegisterHelper.h"

namespace sks::essentials {

SksEssentials& SksEssentials::getInstance() {
    static SksEssentials instance;
    return instance;
}

bool SksEssentials::load() {
    getSelf().getLogger().debug("Loading...");
    // Code for loading the mod goes here.
    return true;
}

bool SksEssentials::enable() {
    getSelf().getLogger().debug("Enabling...");
    // Code for enabling the mod goes here.
    return true;
}

bool SksEssentials::disable() {
    getSelf().getLogger().debug("Disabling...");
    // Code for disabling the mod goes here.
    return true;
}

} // namespace sks::essentials

LL_REGISTER_MOD(sks::essentials::SksEssentials, sks::essentials::SksEssentials::getInstance());

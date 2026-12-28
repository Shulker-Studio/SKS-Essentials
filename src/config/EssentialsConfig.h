#pragma once

#include "ll/api/io/Logger.h"

#include <filesystem>
#include <memory>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

namespace ll::i18n {
class I18n;
}

namespace sks::essentials {

struct TeleportGlobalConfig {
    bool   defaultCancelOnMove   = true;
    bool   defaultCancelOnDamage = true;
    double moveToleranceBlocks   = 0.5;
};

struct HomeConfig {
    bool enabled    = true;
    int  cooldown   = 10;
    int  warmup     = 3;
    int  defaultMax = 1;
};

struct TpCmdConfig {
    bool enabled  = true;
    int  cooldown = 10;
    int  warmup   = 3;
};

struct TpaConfig {
    bool enabled          = true;
    int  cooldown         = 5;
    int  warmup           = 3;
    int  expireSeconds    = 60;
    int  requestRateLimit = 5;
    bool popupForm        = true;
};

struct RtpConfig {
    bool             enabled           = true;
    int              cooldown          = 60;
    int              warmup            = 3;
    int              minDistance       = 500;
    int              maxDistance       = 5000;
    int              maxTries          = 30;
    int              maxPollCount      = 64;
    std::vector<int> allowedDimensions = {0};
};

struct NickConfig {
    bool enabled   = true;
    int  maxLength = 16;
    int  maxBytes  = 64;
};

struct ToggleConfig {
    bool enabled = true;
};

struct HealConfig {
    bool enabled  = true;
    int  cooldown = 0;
};

struct EssentialsConfig {
    int                  version = 1;
    TeleportGlobalConfig teleport;
    HomeConfig           home;
    TpCmdConfig          warp;
    TpCmdConfig          spawn;
    TpaConfig            tpa;
    TpCmdConfig          back;
    RtpConfig            rtp;
    NickConfig           nick;
    ToggleConfig         hat;
    HealConfig           heal;
    HealConfig           feed;
    ToggleConfig         trash;
    ToggleConfig         suicide;
};

class EssentialsConfigManager {
public:
    EssentialsConfigManager();
    ~EssentialsConfigManager();

    EssentialsConfigManager(EssentialsConfigManager const&)            = delete;
    EssentialsConfigManager(EssentialsConfigManager&&)                 = delete;
    EssentialsConfigManager& operator=(EssentialsConfigManager const&) = delete;
    EssentialsConfigManager& operator=(EssentialsConfigManager&&)      = delete;

    bool load(std::filesystem::path const& configPath, ll::io::Logger& logger);
    bool reload(std::filesystem::path const& configPath, ll::io::Logger& logger);
    bool loadLang(std::filesystem::path const& langDir, ll::io::Logger& logger);

    [[nodiscard]] EssentialsConfig get() const;
    [[nodiscard]] std::string      translate(std::string_view key, std::string_view localeHint = {}) const;

private:
    mutable std::shared_mutex       mMutex;
    EssentialsConfig                mConfig;
    std::unique_ptr<ll::i18n::I18n> mI18n;
};

} // namespace sks::essentials

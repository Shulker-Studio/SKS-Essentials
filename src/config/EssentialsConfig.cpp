#include "config/EssentialsConfig.h"

#include "ll/api/Config.h"
#include "ll/api/i18n/I18n.h"
#include "ll/api/io/FileUtils.h"

#include "nlohmann/json.hpp"

#include <exception>
#include <mutex>
#include <string>
#include <utility>

namespace sks::essentials {

namespace {

constexpr double kDefaultMoveTolerance = 0.5;
constexpr int    kDefaultHomeMax       = 1;
constexpr int    kDefaultTpaExpire     = 60;
constexpr int    kDefaultTpaRateLimit  = 5;
constexpr int    kDefaultRtpMinDist    = 500;
constexpr int    kDefaultRtpMaxDist    = 5000;
constexpr int    kDefaultRtpMaxTries   = 30;
constexpr int    kDefaultRtpMaxPoll    = 64;
constexpr int    kDefaultNickMaxLen    = 16;
constexpr int    kDefaultNickMaxBytes  = 64;

bool validateJsonFile(std::filesystem::path const& path, std::string& outError) {
    auto content = ll::file_utils::readFile(path);
    if (!content) {
        outError = "failed to read file";
        return false;
    }
    if (content->empty()) {
        outError = "file is empty";
        return false;
    }

    try {
        auto parsed = nlohmann::ordered_json::parse(*content, nullptr, true, true);
        if (!parsed.is_object()) {
            outError = "root JSON value must be an object";
            return false;
        }
        return true;
    } catch (std::exception const& e) {
        outError = e.what();
        return false;
    } catch (...) {
        outError = "unknown JSON parse error";
        return false;
    }
}

void clampNonNegative(int& value, std::string_view field, ll::io::Logger& logger) {
    if (value < 0) {
        logger.warn("Invalid {} ({}); clamping to 0.", field, value);
        value = 0;
    }
}

void sanitizeConfig(EssentialsConfig& config, ll::io::Logger& logger) {
    if (config.teleport.moveToleranceBlocks < 0.0) {
        logger.warn(
            "Invalid teleport.moveToleranceBlocks ({}); falling back to {}.",
            config.teleport.moveToleranceBlocks,
            kDefaultMoveTolerance
        );
        config.teleport.moveToleranceBlocks = kDefaultMoveTolerance;
    }

    clampNonNegative(config.home.cooldown, "home.cooldown", logger);
    clampNonNegative(config.home.warmup, "home.warmup", logger);
    if (config.home.defaultMax < 0) {
        logger.warn("Invalid home.defaultMax ({}); falling back to {}.", config.home.defaultMax, kDefaultHomeMax);
        config.home.defaultMax = kDefaultHomeMax;
    }

    clampNonNegative(config.warp.cooldown, "warp.cooldown", logger);
    clampNonNegative(config.warp.warmup, "warp.warmup", logger);
    clampNonNegative(config.spawn.cooldown, "spawn.cooldown", logger);
    clampNonNegative(config.spawn.warmup, "spawn.warmup", logger);
    clampNonNegative(config.back.cooldown, "back.cooldown", logger);
    clampNonNegative(config.back.warmup, "back.warmup", logger);

    clampNonNegative(config.tpa.cooldown, "tpa.cooldown", logger);
    clampNonNegative(config.tpa.warmup, "tpa.warmup", logger);
    if (config.tpa.expireSeconds < 1) {
        logger.warn(
            "Invalid tpa.expireSeconds ({}); falling back to {}.",
            config.tpa.expireSeconds,
            kDefaultTpaExpire
        );
        config.tpa.expireSeconds = kDefaultTpaExpire;
    }
    if (config.tpa.requestRateLimit < 0) {
        logger.warn(
            "Invalid tpa.requestRateLimit ({}); falling back to {}.",
            config.tpa.requestRateLimit,
            kDefaultTpaRateLimit
        );
        config.tpa.requestRateLimit = kDefaultTpaRateLimit;
    }

    clampNonNegative(config.rtp.cooldown, "rtp.cooldown", logger);
    clampNonNegative(config.rtp.warmup, "rtp.warmup", logger);
    if (config.rtp.minDistance < 0) {
        logger.warn("Invalid rtp.minDistance ({}); falling back to {}.", config.rtp.minDistance, kDefaultRtpMinDist);
        config.rtp.minDistance = kDefaultRtpMinDist;
    }
    if (config.rtp.maxDistance < config.rtp.minDistance) {
        logger.warn(
            "Invalid rtp.maxDistance ({} < minDistance {}); falling back to {}.",
            config.rtp.maxDistance,
            config.rtp.minDistance,
            std::max(config.rtp.minDistance, kDefaultRtpMaxDist)
        );
        config.rtp.maxDistance = std::max(config.rtp.minDistance, kDefaultRtpMaxDist);
    }
    if (config.rtp.maxTries < 1) {
        logger.warn("Invalid rtp.maxTries ({}); falling back to {}.", config.rtp.maxTries, kDefaultRtpMaxTries);
        config.rtp.maxTries = kDefaultRtpMaxTries;
    }
    if (config.rtp.maxPollCount < 1) {
        logger.warn("Invalid rtp.maxPollCount ({}); falling back to {}.", config.rtp.maxPollCount, kDefaultRtpMaxPoll);
        config.rtp.maxPollCount = kDefaultRtpMaxPoll;
    }

    if (config.nick.maxLength < 1) {
        logger.warn("Invalid nick.maxLength ({}); falling back to {}.", config.nick.maxLength, kDefaultNickMaxLen);
        config.nick.maxLength = kDefaultNickMaxLen;
    }
    if (config.nick.maxBytes < 1) {
        logger.warn("Invalid nick.maxBytes ({}); falling back to {}.", config.nick.maxBytes, kDefaultNickMaxBytes);
        config.nick.maxBytes = kDefaultNickMaxBytes;
    }

    clampNonNegative(config.heal.cooldown, "heal.cooldown", logger);
    clampNonNegative(config.feed.cooldown, "feed.cooldown", logger);
}

bool loadConfigFile(std::filesystem::path const& configPath, EssentialsConfig& outConfig, ll::io::Logger& logger) {
    std::error_code ec;
    if (configPath.has_parent_path()) {
        std::filesystem::create_directories(configPath.parent_path(), ec);
        if (ec) {
            logger.warn(
                "Failed to create config directory '{}': {}",
                configPath.parent_path().string(),
                ec.message()
            );
        }
    }

    if (std::filesystem::exists(configPath)) {
        std::string parseErr;
        if (!validateJsonFile(configPath, parseErr)) {
            logger.error(
                "Invalid JSON in config '{}' ({}); leaving file untouched.",
                configPath.string(),
                parseErr
            );
            return false;
        }
    }

    EssentialsConfig loaded{};
    bool const       upToDate = ll::config::loadConfig(loaded, configPath);
    if (!upToDate) {
        if (!ll::config::saveConfig(loaded, configPath)) {
            logger.warn("Failed to save migrated config to '{}'", configPath.string());
        }
    }

    sanitizeConfig(loaded, logger);
    outConfig = std::move(loaded);
    return true;
}

} // namespace

EssentialsConfigManager::EssentialsConfigManager() : mI18n(std::make_unique<ll::i18n::I18n>()) {}

EssentialsConfigManager::~EssentialsConfigManager() = default;

bool EssentialsConfigManager::load(std::filesystem::path const& configPath, ll::io::Logger& logger) {
    try {
        EssentialsConfig loaded{};
        if (!loadConfigFile(configPath, loaded, logger)) {
            return false;
        }
        std::unique_lock lock{mMutex};
        mConfig = std::move(loaded);
        return true;
    } catch (std::exception const& e) {
        logger.error("Failed to load config '{}': {}", configPath.string(), e.what());
        return false;
    } catch (...) {
        logger.error("Failed to load config '{}': unknown error", configPath.string());
        return false;
    }
}

bool EssentialsConfigManager::reload(std::filesystem::path const& configPath, ll::io::Logger& logger) {
    try {
        EssentialsConfig next{};
        if (!loadConfigFile(configPath, next, logger)) {
            return false;
        }
        std::unique_lock lock{mMutex};
        mConfig = std::move(next);
        return true;
    } catch (std::exception const& e) {
        logger.error("Failed to reload config '{}': {}", configPath.string(), e.what());
        return false;
    } catch (...) {
        logger.error("Failed to reload config '{}': unknown error", configPath.string());
        return false;
    }
}

bool EssentialsConfigManager::loadLang(std::filesystem::path const& langDir, ll::io::Logger& logger) {
    try {
        if (!std::filesystem::exists(langDir)) {
            return true;
        }
        auto next = std::make_unique<ll::i18n::I18n>();
        if (auto res = next->load(langDir); !res) {
            logger.warn("Failed to load i18n directory '{}': {}", langDir.string(), res.error().message());
            return false;
        }
        std::unique_lock lock{mMutex};
        mI18n = std::move(next);
        return true;
    } catch (std::exception const& e) {
        logger.warn("Exception while loading i18n directory '{}': {}", langDir.string(), e.what());
        return false;
    } catch (...) {
        logger.warn("Unknown exception while loading i18n directory '{}'", langDir.string());
        return false;
    }
}

EssentialsConfig EssentialsConfigManager::get() const {
    std::shared_lock lock{mMutex};
    return mConfig;
}

std::string EssentialsConfigManager::translate(std::string_view key, std::string_view localeHint) const {
    std::shared_lock lock{mMutex};
    std::string_view effectiveLocale = !localeHint.empty() ? localeHint : ll::i18n::getDefaultLocaleCode();
    if (!mI18n) {
        return std::string{key};
    }
    auto value = mI18n->get(key, effectiveLocale);
    if (value.empty()) {
        return std::string{key};
    }
    return std::string{value};
}

} // namespace sks::essentials

#include "mod/SksEssentials.h"

#include "back/BackService.h"
#include "command/EssentialsCommands.h"
#include "event/PreTeleportEventEmitter.h"
#include "home/HomeService.h"
#include "rtp/RtpService.h"
#include "service/EssentialsApiProvider.h"
#include "sks/core/Core.h"
#include "sks/core/CoreReloadEvent.h"
#include "sks/core/DbService.h"
#include "sks/core/PlaceholderService.h"
#include "sks/core/Types.h"
#include "sks/core/UiHubService.h"
#include "storage/EssentialsRepository.h"
#include "teleport/TeleportEngine.h"
#include "tpa/TpaManager.h"
#include "ui/EssentialsForms.h"
#include "utility/UtilityCommands.h"
#include "warp/WarpService.h"
#include "waypoint/WaypointService.h"

#include "ll/api/event/EventBus.h"
#include "ll/api/mod/RegisterHelper.h"
#include "ll/api/service/ServiceManager.h"

#include "mc/world/actor/player/Player.h"

#include <optional>
#include <string>
#include <string_view>

namespace sks::essentials {

namespace {

constexpr std::string_view kModName   = "SKS-Essentials";
constexpr std::string_view kHubItemId = "essentials.main";

} // namespace

SksEssentials& SksEssentials::getInstance() {
    static SksEssentials instance;
    return instance;
}

SksEssentials::SksEssentials() : mSelf(*ll::mod::NativeMod::current()), mRankBridge(mConfig) {}

SksEssentials::~SksEssentials() = default;

void SksEssentials::registerHubEntry() {
    sks::core::HubEntry entry{};
    entry.ownerMod = std::string{kModName};
    entry.id       = std::string{kHubItemId};
    entry.labelKey = mConfig.translate("essentials.hub.entry");
    entry.order    = 30;
    entry.onClick  = [](std::string_view playerXuid) {
        auto* player = TeleportEngine::findOnlinePlayer(playerXuid);
        if (player != nullptr && !player->isSimulated()) {
            openEssentialsMainMenu(*player);
        }
    };
    static_cast<void>(sks::core::uiHub().registerEntry(std::move(entry)));
}

void SksEssentials::registerPlaceholders() {
    auto&                                 papi     = sks::core::placeholder();
    std::weak_ptr<EssentialsRepository>   weakRepo = mRepository;
    std::weak_ptr<HomeService>            weakHome = mHomeService;

    static_cast<void>(papi.registerPlaceholder(
        kModName,
        "sks_nick",
        [weakRepo](std::string_view playerXuid, std::string_view) -> std::optional<std::string> {
            if (playerXuid.empty()) {
                return std::nullopt;
            }
            auto repo = weakRepo.lock();
            if (!repo) {
                return std::nullopt;
            }
            auto nick = repo->getNick(playerXuid);
            if (!nick.has_value() || nick->empty()) {
                return std::nullopt;
            }
            return nick;
        }
    ));

    static_cast<void>(papi.registerPlaceholder(
        kModName,
        "sks_homes_count",
        [weakHome](std::string_view playerXuid, std::string_view) -> std::optional<std::string> {
            if (playerXuid.empty()) {
                return std::nullopt;
            }
            auto home = weakHome.lock();
            if (!home) {
                return std::nullopt;
            }
            return std::to_string(home->getHomeCount(playerXuid));
        }
    ));

    static_cast<void>(papi.registerPlaceholder(
        kModName,
        "sks_homes_max",
        [weakHome](std::string_view playerXuid, std::string_view) -> std::optional<std::string> {
            if (playerXuid.empty()) {
                return std::nullopt;
            }
            auto home = weakHome.lock();
            if (!home) {
                return std::nullopt;
            }
            return std::to_string(home->getHomeMax(playerXuid));
        }
    ));
}

bool SksEssentials::load() {
    auto& logger = getSelf().getLogger();
    logger.debug("Loading...");

    auto const configPath = getSelf().getConfigDir() / "config.json";
    if (!mConfig.load(configPath, logger)) {
        logger.error("Failed to initialize SKS-Essentials configuration.");
        return false;
    }

    static_cast<void>(mConfig.loadLang(getSelf().getLangDir(), logger));
    registerPreTeleportEventEmitter();
    return true;
}

bool SksEssentials::enable() {
    auto& logger = getSelf().getLogger();
    logger.debug("Enabling...");

    mRepository = std::make_shared<EssentialsRepository>();
    if (auto res = mRepository->initialize(); !res) {
        logger.error("Failed to initialize EssentialsRepository: {}", res.error().message());
        mRepository.reset();
        return false;
    }

    mTeleportEngine = std::make_shared<TeleportEngine>(mConfig, *mRepository);
    mTeleportEngine->start();

    mWaypointService = std::make_shared<WaypointService>(mConfig, *mRepository, mRankBridge, *mTeleportEngine);
    mHomeService     = std::make_shared<HomeService>(*mWaypointService);
    mWarpService     = std::make_shared<WarpService>(*mWaypointService);
    mTpaManager  = std::make_shared<TpaManager>(mConfig, mRankBridge, *mTeleportEngine);
    mBackService = std::make_shared<BackService>(mConfig, *mRepository, mRankBridge, *mTeleportEngine);
    mBackService->start();
    mRtpService     = std::make_shared<RtpService>(mConfig, mRankBridge, *mTeleportEngine);
    mUtilityService = std::make_shared<UtilityService>(mConfig, *mRepository, mRankBridge);
    mApiProvider    = std::make_shared<EssentialsApiProvider>(mConfig, *mRepository);
    if (!ll::service::ServiceManager::getInstance().registerService(mApiProvider)) {
        logger.warn("Failed to register IEssentialsService with ServiceManager.");
    }

    auto& bus           = ll::event::EventBus::getInstance();
    mCoreReloadListener = bus.emplaceListener<sks::core::CoreReloadEvent>(
        [this, &logger](sks::core::CoreReloadEvent&) {
            auto const configPath = getSelf().getConfigDir() / "config.json";
            static_cast<void>(mConfig.reload(configPath, logger));
            static_cast<void>(mConfig.loadLang(getSelf().getLangDir(), logger));
            registerHubEntry();
            logger.info("Reloaded SKS-Essentials configuration and language files.");
        }
    );

    mRankBridge.subscribe();
    if (!RankBridge::isApiHeaderAvailable()) {
        logger.info("sks-ranks-api header not present; running with EssentialsConfig and OP fallback.");
    }

    registerPlaceholders();
    registerHubEntry();
    registerEssentialsCommands();
    registerUtilityCommands();
    return true;
}

bool SksEssentials::disable() {
    getSelf().getLogger().debug("Disabling...");

    if (mTeleportEngine) {
        mTeleportEngine->shutdown();
    }
    if (mBackService) {
        mBackService->stop();
    }
    if (mTpaManager) {
        mTpaManager->clear();
    }
    if (mUtilityService) {
        mUtilityService->clear();
    }

    if (mCoreReloadListener) {
        try {
            ll::event::EventBus::getInstance().removeListener(mCoreReloadListener);
        } catch (...) {}
        mCoreReloadListener.reset();
    }

    sks::core::placeholder().unregisterByOwner(kModName);
    mRankBridge.unsubscribe();
    ll::service::ServiceManager::getInstance().unregisterService(getSelf());
    sks::core::uiHub().unregisterByOwner(kModName);
    sks::core::db().cancelByOwner(kModName);

    mUtilityService.reset();
    mApiProvider.reset();
    mRtpService.reset();
    mBackService.reset();
    mTpaManager.reset();
    mWarpService.reset();
    mHomeService.reset();
    mWaypointService.reset();
    mTeleportEngine.reset();
    if (mRepository) {
        mRepository->clear();
        mRepository.reset();
    }

    return true;
}

} // namespace sks::essentials

LL_REGISTER_MOD(sks::essentials::SksEssentials, sks::essentials::SksEssentials::getInstance());

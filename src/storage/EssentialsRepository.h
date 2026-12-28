#pragma once

#include "sks/essentials/PreTeleportEvent.h"

#include "ll/api/Expected.h"

#include <cstdint>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace sks::essentials {

struct HomeRecord {
    std::string xuid;
    std::string name;
    Location    location;
    int64_t     updatedAt = 0;
};

struct WarpRecord {
    std::string name;
    Location    location;
    std::string createdBy;
    int64_t     updatedAt = 0;
};

struct NickRecord {
    std::string xuid;
    std::string nick;
    int64_t     updatedAt = 0;
};

struct BackRecord {
    std::string xuid;
    Location    location;
    std::string reason;
    int64_t     updatedAt = 0;
};

struct RollbackRecord {
    std::string xuid;
    Location    location;
    int64_t     createdAt = 0;
};

class EssentialsRepository {
public:
    EssentialsRepository()  = default;
    ~EssentialsRepository() = default;

    EssentialsRepository(EssentialsRepository const&)            = delete;
    EssentialsRepository(EssentialsRepository&&)                 = delete;
    EssentialsRepository& operator=(EssentialsRepository const&) = delete;
    EssentialsRepository& operator=(EssentialsRepository&&)      = delete;

    ll::Expected<> initialize();
    void           clear();

    // Homes
    [[nodiscard]] std::vector<HomeRecord>   listHomes(std::string_view xuid) const;
    [[nodiscard]] std::optional<HomeRecord> getHome(std::string_view xuid, std::string_view name) const;
    [[nodiscard]] int                       getHomeCount(std::string_view xuid) const;
    bool                                    upsertHome(HomeRecord record); // returns true if overwritten
    bool                                    deleteHome(std::string_view xuid, std::string_view name);

    // Warps
    [[nodiscard]] std::vector<WarpRecord>   listWarps() const;
    [[nodiscard]] std::optional<WarpRecord> getWarp(std::string_view name) const;
    void                                    upsertWarp(WarpRecord record);
    bool                                    deleteWarp(std::string_view name);

    // Spawn
    [[nodiscard]] std::optional<Location> getSpawn() const;
    void                                  setSpawn(Location location);

    // Nicks (preloaded for 4.3)
    [[nodiscard]] std::optional<std::string> getNick(std::string_view xuid) const;
    void                                     upsertNick(std::string_view xuid, std::string_view nick);
    bool                                     deleteNick(std::string_view xuid);

    // Back (preloaded for 4.2)
    [[nodiscard]] std::optional<BackRecord> getBack(std::string_view xuid) const;
    void                                    upsertBack(BackRecord record);
    bool                                    deleteBack(std::string_view xuid);

    // Safe teleport rollbacks (preloaded for 4.2)
    [[nodiscard]] std::optional<RollbackRecord> getRollback(std::string_view xuid) const;
    ll::Expected<>                              upsertRollbackSync(RollbackRecord record);
    void                                        deleteRollback(std::string_view xuid);

    [[nodiscard]] static int64_t nowUnixSeconds();

private:
    mutable std::shared_mutex                                                    mMutex;
    std::unordered_map<std::string, std::unordered_map<std::string, HomeRecord>> mHomes;
    std::unordered_map<std::string, WarpRecord>                                  mWarps;
    std::optional<Location>                                                      mSpawn;
    std::unordered_map<std::string, NickRecord>                                  mNicks;
    std::unordered_map<std::string, BackRecord>                                  mBack;
    std::unordered_map<std::string, RollbackRecord>                              mRollbacks;
};

} // namespace sks::essentials

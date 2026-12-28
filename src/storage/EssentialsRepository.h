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

enum class WaypointScope : int32_t {
    Personal = 0,
    Server   = 1,
    Team     = 2, // v0.2.0 reserved
};

struct WaypointRecord {
    int64_t       id        = 0;
    WaypointScope scope     = WaypointScope::Personal;
    std::string   ownerId;
    std::string   name;
    bool          isShared  = false;
    std::string   description;
    std::string   icon;
    Location      location;
    std::string   createdBy;
    int64_t       updatedAt = 0;
};

struct WaypointUpsertResult {
    WaypointRecord record;
    bool           updatedExisting = false;
};

enum class WaypointRenameStatus : uint8_t {
    Ok = 0,
    NotFound,
    DuplicateName,
};

struct WaypointRenameResult {
    WaypointRenameStatus status = WaypointRenameStatus::NotFound;
    WaypointRecord       record;
    std::string          oldName;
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
    static constexpr int64_t kSpawnWaypointId       = 1;
    static constexpr int64_t kFirstServerWaypointId = 2;
    static constexpr int64_t kLastServerWaypointId  = 999;
    static constexpr int64_t kFirstPlayerWaypointId = 1000;

    EssentialsRepository()  = default;
    ~EssentialsRepository() = default;

    EssentialsRepository(EssentialsRepository const&)            = delete;
    EssentialsRepository(EssentialsRepository&&)                 = delete;
    EssentialsRepository& operator=(EssentialsRepository const&) = delete;
    EssentialsRepository& operator=(EssentialsRepository&&)      = delete;

    ll::Expected<> initialize();
    void           clear();

    // Unified waypoints
    [[nodiscard]] std::optional<WaypointRecord> getWaypointById(int64_t id) const;
    [[nodiscard]] std::vector<WaypointRecord>   listPersonalWaypoints(std::string_view ownerXuid) const;
    [[nodiscard]] std::optional<WaypointRecord> getPersonalWaypoint(
        std::string_view ownerXuid,
        std::string_view name
    ) const;
    [[nodiscard]] int getPersonalWaypointCount(std::string_view ownerXuid) const;
    WaypointUpsertResult
    upsertPersonalWaypoint(std::string_view ownerXuid, std::string_view name, Location location, int64_t updatedAt = 0);

    [[nodiscard]] std::vector<WaypointRecord>   listServerWaypoints() const;
    [[nodiscard]] std::optional<WaypointRecord> getServerWaypoint(std::string_view name) const;
    WaypointUpsertResult                        upsertServerWaypoint(
        std::string_view name,
        Location         location,
        std::string_view createdBy,
        int64_t          updatedAt = 0
    );

    std::optional<WaypointRecord> updateWaypointLocationById(int64_t id, Location location, int64_t updatedAt = 0);
    WaypointRenameResult          renameWaypointById(int64_t id, std::string_view newName, int64_t updatedAt = 0);
    std::optional<WaypointRecord> deleteWaypointById(int64_t id);

    // Spawn (#1 reserved Server waypoint)
    [[nodiscard]] std::optional<WaypointRecord> getSpawnWaypoint() const;
    void setSpawnWaypoint(Location location, std::string_view createdBy, int64_t updatedAt = 0);

    // Nicks
    [[nodiscard]] std::optional<std::string> getNick(std::string_view xuid) const;
    void                                     upsertNick(std::string_view xuid, std::string_view nick);
    bool                                     deleteNick(std::string_view xuid);

    // Back
    [[nodiscard]] std::optional<BackRecord> getBack(std::string_view xuid) const;
    void                                    upsertBack(BackRecord record);
    bool                                    deleteBack(std::string_view xuid);

    // Safe teleport rollbacks
    [[nodiscard]] std::optional<RollbackRecord> getRollback(std::string_view xuid) const;
    ll::Expected<>                              upsertRollbackSync(RollbackRecord record);
    void                                        deleteRollback(std::string_view xuid);

    [[nodiscard]] static int64_t nowUnixSeconds();

private:
    mutable std::shared_mutex                                               mMutex;
    std::unordered_map<int64_t, WaypointRecord>                             mById;
    std::unordered_map<std::string, std::unordered_map<std::string, int64_t>> mPersonalNameToId;
    std::unordered_map<std::string, int64_t>                                mServerNameToId;
    int64_t                                                                 mNextServerWaypointId = kFirstServerWaypointId;
    int64_t                                                                 mNextPlayerWaypointId = kFirstPlayerWaypointId;
    std::unordered_map<std::string, NickRecord>                             mNicks;
    std::unordered_map<std::string, BackRecord>                             mBack;
    std::unordered_map<std::string, RollbackRecord>                         mRollbacks;
};

} // namespace sks::essentials

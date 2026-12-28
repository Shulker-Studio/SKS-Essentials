#include "storage/EssentialsRepository.h"

#include "sks/core/Core.h"
#include "sks/core/DbService.h"
#include "sks/core/Types.h"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <utility>
#include <variant>

namespace sks::essentials {

namespace {

constexpr std::string_view kModName           = "SKS-Essentials";
constexpr std::string_view kMigrationModule   = "sks-essentials";
constexpr int32_t          kMigrationVersion1 = 1;
constexpr int32_t          kMigrationVersion2 = 2;

constexpr std::string_view kMigrationSqlV1 = R"sql(
CREATE TABLE IF NOT EXISTS sks_ess_homes (
    xuid       TEXT    NOT NULL,
    name       TEXT    NOT NULL,
    dim_id     INTEGER NOT NULL,
    x          REAL    NOT NULL,
    y          REAL    NOT NULL,
    z          REAL    NOT NULL,
    yaw        REAL    NOT NULL,
    pitch      REAL    NOT NULL,
    updated_at INTEGER NOT NULL,
    PRIMARY KEY (xuid, name)
);

CREATE TABLE IF NOT EXISTS sks_ess_warps (
    name       TEXT    PRIMARY KEY,
    dim_id     INTEGER NOT NULL,
    x          REAL    NOT NULL,
    y          REAL    NOT NULL,
    z          REAL    NOT NULL,
    yaw        REAL    NOT NULL,
    pitch      REAL    NOT NULL,
    created_by TEXT    NOT NULL,
    updated_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS sks_ess_spawn (
    id     INTEGER PRIMARY KEY CHECK (id = 1),
    dim_id INTEGER NOT NULL,
    x      REAL    NOT NULL,
    y      REAL    NOT NULL,
    z      REAL    NOT NULL,
    yaw    REAL    NOT NULL,
    pitch  REAL    NOT NULL
);

CREATE TABLE IF NOT EXISTS sks_ess_nicks (
    xuid       TEXT    PRIMARY KEY,
    nick       TEXT    NOT NULL,
    updated_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS sks_ess_back (
    xuid       TEXT    PRIMARY KEY,
    dim_id     INTEGER NOT NULL,
    x          REAL    NOT NULL,
    y          REAL    NOT NULL,
    z          REAL    NOT NULL,
    yaw        REAL    NOT NULL,
    pitch      REAL    NOT NULL,
    reason     TEXT    NOT NULL,
    updated_at INTEGER NOT NULL
);

CREATE TABLE IF NOT EXISTS sks_ess_tp_rollbacks (
    xuid       TEXT    PRIMARY KEY,
    dim_id     INTEGER NOT NULL,
    x          REAL    NOT NULL,
    y          REAL    NOT NULL,
    z          REAL    NOT NULL,
    yaw        REAL    NOT NULL,
    pitch      REAL    NOT NULL,
    created_at INTEGER NOT NULL
);
)sql";

constexpr std::string_view kMigrationSqlV2 = R"sql(
CREATE TABLE IF NOT EXISTS sks_ess_waypoints (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    scope       INTEGER NOT NULL,
    owner_id    TEXT    NOT NULL,
    name        TEXT    NOT NULL,
    is_shared   INTEGER NOT NULL DEFAULT 0,
    description TEXT    NOT NULL DEFAULT '',
    icon        TEXT    NOT NULL DEFAULT '',
    dim_id      INTEGER NOT NULL,
    x           REAL    NOT NULL,
    y           REAL    NOT NULL,
    z           REAL    NOT NULL,
    yaw         REAL    NOT NULL,
    pitch       REAL    NOT NULL,
    created_by  TEXT    NOT NULL,
    updated_at  INTEGER NOT NULL,
    UNIQUE(scope, owner_id, name)
);
CREATE INDEX IF NOT EXISTS idx_sks_ess_waypoints_owner ON sks_ess_waypoints(scope, owner_id);

INSERT OR IGNORE INTO sks_ess_waypoints (
    id, scope, owner_id, name, is_shared, description, icon,
    dim_id, x, y, z, yaw, pitch, created_by, updated_at
)
SELECT
    1, 1, '', 'spawn', 1, '', '',
    dim_id, x, y, z, yaw, pitch, '', CAST(strftime('%s', 'now') AS INTEGER)
FROM sks_ess_spawn
WHERE id = 1;

INSERT OR IGNORE INTO sks_ess_waypoints (
    id, scope, owner_id, name, is_shared, description, icon,
    dim_id, x, y, z, yaw, pitch, created_by, updated_at
)
SELECT
    1 + ROW_NUMBER() OVER (ORDER BY updated_at ASC, name ASC),
    1, '', name, 1, '', '',
    dim_id, x, y, z, yaw, pitch, created_by, updated_at
FROM sks_ess_warps
WHERE name != 'spawn';

INSERT OR IGNORE INTO sks_ess_waypoints (
    id, scope, owner_id, name, is_shared, description, icon,
    dim_id, x, y, z, yaw, pitch, created_by, updated_at
)
SELECT
    MAX(999, COALESCE((SELECT MAX(id) FROM sks_ess_waypoints), 999))
        + ROW_NUMBER() OVER (ORDER BY updated_at ASC, xuid ASC, name ASC),
    0, xuid, name, 0, '', '',
    dim_id, x, y, z, yaw, pitch, xuid, updated_at
FROM sks_ess_homes;

DROP TABLE IF EXISTS sks_ess_spawn;
DROP TABLE IF EXISTS sks_ess_warps;
DROP TABLE IF EXISTS sks_ess_homes;
)sql";

int64_t readInt64(sks::core::DbValue const& value, int64_t fallback = 0) {
    if (auto const* i = std::get_if<int64_t>(&value); i != nullptr) {
        return *i;
    }
    if (auto const* d = std::get_if<double>(&value); d != nullptr) {
        return static_cast<int64_t>(*d);
    }
    return fallback;
}

double readDouble(sks::core::DbValue const& value, double fallback = 0.0) {
    if (auto const* d = std::get_if<double>(&value); d != nullptr) {
        return *d;
    }
    if (auto const* i = std::get_if<int64_t>(&value); i != nullptr) {
        return static_cast<double>(*i);
    }
    return fallback;
}

float readFloat(sks::core::DbValue const& value, float fallback = 0.0f) {
    return static_cast<float>(readDouble(value, static_cast<double>(fallback)));
}

std::string readString(sks::core::DbValue const& value) {
    if (auto const* s = std::get_if<std::string>(&value); s != nullptr) {
        return *s;
    }
    return {};
}

Location readLocation(sks::core::DbRow const& row, size_t offset) {
    return Location{
        .dimId = static_cast<int32_t>(readInt64(row[offset])),
        .x     = readFloat(row[offset + 1]),
        .y     = readFloat(row[offset + 2]),
        .z     = readFloat(row[offset + 3]),
        .yaw   = readFloat(row[offset + 4]),
        .pitch = readFloat(row[offset + 5]),
    };
}

void persistInsertWaypoint(WaypointRecord const& rec) {
    std::vector<sks::core::DbValue> params{
        rec.id,
        static_cast<int64_t>(rec.scope),
        rec.ownerId,
        rec.name,
        static_cast<int64_t>(rec.isShared ? 1 : 0),
        rec.description,
        rec.icon,
        static_cast<int64_t>(rec.location.dimId),
        static_cast<double>(rec.location.x),
        static_cast<double>(rec.location.y),
        static_cast<double>(rec.location.z),
        static_cast<double>(rec.location.yaw),
        static_cast<double>(rec.location.pitch),
        rec.createdBy,
        rec.updatedAt,
    };
    sks::core::db().executeAsync(
        kModName,
        "INSERT INTO sks_ess_waypoints "
        "(id, scope, owner_id, name, is_shared, description, icon, "
        "dim_id, x, y, z, yaw, pitch, created_by, updated_at) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);",
        std::move(params)
    );
}

void persistUpdateWaypointLocation(int64_t id, Location const& loc, int64_t updatedAt) {
    std::vector<sks::core::DbValue> params{
        static_cast<int64_t>(loc.dimId),
        static_cast<double>(loc.x),
        static_cast<double>(loc.y),
        static_cast<double>(loc.z),
        static_cast<double>(loc.yaw),
        static_cast<double>(loc.pitch),
        updatedAt,
        id,
    };
    sks::core::db().executeAsync(
        kModName,
        "UPDATE sks_ess_waypoints "
        "SET dim_id = ?, x = ?, y = ?, z = ?, yaw = ?, pitch = ?, updated_at = ? "
        "WHERE id = ?;",
        std::move(params)
    );
}

} // namespace

int64_t EssentialsRepository::nowUnixSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

ll::Expected<> EssentialsRepository::initialize() {
    auto& db = sks::core::db();
    if (auto mig1 = db.runMigration(kMigrationModule, kMigrationVersion1, kMigrationSqlV1); !mig1) {
        return ll::makeStringError("failed to run SKS-Essentials migration v1: " + mig1.error().message());
    }
    if (auto mig2 = db.runMigration(kMigrationModule, kMigrationVersion2, kMigrationSqlV2); !mig2) {
        return ll::makeStringError("failed to run SKS-Essentials migration v2: " + mig2.error().message());
    }

    auto waypointsRes = db.query(
        "SELECT id, scope, owner_id, name, is_shared, description, icon, "
        "dim_id, x, y, z, yaw, pitch, created_by, updated_at FROM sks_ess_waypoints;"
    );
    if (!waypointsRes) {
        return ll::makeStringError("failed to preload sks_ess_waypoints: " + waypointsRes.error().message());
    }

    auto seqRes = db.query("SELECT seq FROM sqlite_sequence WHERE name = 'sks_ess_waypoints';");
    if (!seqRes) {
        return ll::makeStringError("failed to read sqlite_sequence: " + seqRes.error().message());
    }
    int64_t sqliteSeq = 0;
    if (!seqRes->empty() && !(*seqRes)[0].empty()) {
        sqliteSeq = readInt64((*seqRes)[0][0], 0);
    }

    auto nicksRes = db.query("SELECT xuid, nick, updated_at FROM sks_ess_nicks;");
    if (!nicksRes) {
        return ll::makeStringError("failed to preload sks_ess_nicks: " + nicksRes.error().message());
    }

    auto backRes = db.query("SELECT xuid, dim_id, x, y, z, yaw, pitch, reason, updated_at FROM sks_ess_back;");
    if (!backRes) {
        return ll::makeStringError("failed to preload sks_ess_back: " + backRes.error().message());
    }

    auto rollbacksRes = db.query("SELECT xuid, dim_id, x, y, z, yaw, pitch, created_at FROM sks_ess_tp_rollbacks;");
    if (!rollbacksRes) {
        return ll::makeStringError("failed to preload sks_ess_tp_rollbacks: " + rollbacksRes.error().message());
    }

    std::unordered_map<int64_t, WaypointRecord>                             byId;
    std::unordered_map<std::string, std::unordered_map<std::string, int64_t>> personalNameToId;
    std::unordered_map<std::string, int64_t>                                serverNameToId;
    int64_t                                                                 maxIdIn2To999    = 1;
    int64_t                                                                 maxIdAtLeast1000 = kFirstPlayerWaypointId - 1;

    for (auto const& row : *waypointsRes) {
        if (row.size() < 15) {
            continue;
        }
        WaypointRecord rec{
            .id          = readInt64(row[0]),
            .scope       = static_cast<WaypointScope>(readInt64(row[1])),
            .ownerId     = readString(row[2]),
            .name        = readString(row[3]),
            .isShared    = readInt64(row[4]) != 0,
            .description = readString(row[5]),
            .icon        = readString(row[6]),
            .location    = readLocation(row, 7),
            .createdBy   = readString(row[13]),
            .updatedAt   = readInt64(row[14]),
        };
        if (rec.id <= 0 || rec.name.empty()) {
            continue;
        }
        if (rec.id >= kFirstServerWaypointId && rec.id <= kLastServerWaypointId && rec.id > maxIdIn2To999) {
            maxIdIn2To999 = rec.id;
        }
        if (rec.id >= kFirstPlayerWaypointId && rec.id > maxIdAtLeast1000) {
            maxIdAtLeast1000 = rec.id;
        }

        if (rec.scope == WaypointScope::Personal && !rec.ownerId.empty()) {
            personalNameToId[rec.ownerId].insert_or_assign(rec.name, rec.id);
        } else if (rec.scope == WaypointScope::Server) {
            serverNameToId.insert_or_assign(rec.name, rec.id);
        }
        byId.insert_or_assign(rec.id, std::move(rec));
    }

    int64_t const nextServerId = std::max<int64_t>(kFirstServerWaypointId, maxIdIn2To999 + 1);
    int64_t const nextPlayerId =
        std::max({kFirstPlayerWaypointId, maxIdAtLeast1000 + 1, sqliteSeq + 1});

    std::unordered_map<std::string, NickRecord> nicks;
    for (auto const& row : *nicksRes) {
        if (row.size() < 3) {
            continue;
        }
        NickRecord rec{
            .xuid      = readString(row[0]),
            .nick      = readString(row[1]),
            .updatedAt = readInt64(row[2]),
        };
        if (!rec.xuid.empty()) {
            nicks.insert_or_assign(rec.xuid, std::move(rec));
        }
    }

    std::unordered_map<std::string, BackRecord> back;
    for (auto const& row : *backRes) {
        if (row.size() < 9) {
            continue;
        }
        BackRecord rec{
            .xuid      = readString(row[0]),
            .location  = readLocation(row, 1),
            .reason    = readString(row[7]),
            .updatedAt = readInt64(row[8]),
        };
        if (!rec.xuid.empty()) {
            back.insert_or_assign(rec.xuid, std::move(rec));
        }
    }

    std::unordered_map<std::string, RollbackRecord> rollbacks;
    for (auto const& row : *rollbacksRes) {
        if (row.size() < 8) {
            continue;
        }
        RollbackRecord rec{
            .xuid      = readString(row[0]),
            .location  = readLocation(row, 1),
            .createdAt = readInt64(row[7]),
        };
        if (!rec.xuid.empty()) {
            rollbacks.insert_or_assign(rec.xuid, std::move(rec));
        }
    }

    {
        std::unique_lock lock{mMutex};
        mById                 = std::move(byId);
        mPersonalNameToId     = std::move(personalNameToId);
        mServerNameToId       = std::move(serverNameToId);
        mNextServerWaypointId = nextServerId;
        mNextPlayerWaypointId = nextPlayerId;
        mNicks                = std::move(nicks);
        mBack                 = std::move(back);
        mRollbacks            = std::move(rollbacks);
    }
    return {};
}

void EssentialsRepository::clear() {
    std::unique_lock lock{mMutex};
    mById.clear();
    mPersonalNameToId.clear();
    mServerNameToId.clear();
    mNextServerWaypointId = kFirstServerWaypointId;
    mNextPlayerWaypointId = kFirstPlayerWaypointId;
    mNicks.clear();
    mBack.clear();
    mRollbacks.clear();
}

std::optional<WaypointRecord> EssentialsRepository::getWaypointById(int64_t id) const {
    std::shared_lock lock{mMutex};
    auto             it = mById.find(id);
    if (it == mById.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<WaypointRecord> EssentialsRepository::listPersonalWaypoints(std::string_view ownerXuid) const {
    std::vector<WaypointRecord> out;
    {
        std::shared_lock lock{mMutex};
        auto             pit = mPersonalNameToId.find(std::string{ownerXuid});
        if (pit == mPersonalNameToId.end()) {
            return out;
        }
        out.reserve(pit->second.size());
        for (auto const& [_, id] : pit->second) {
            if (auto wit = mById.find(id); wit != mById.end()) {
                out.push_back(wit->second);
            }
        }
    }
    std::sort(out.begin(), out.end(), [](WaypointRecord const& a, WaypointRecord const& b) { return a.id < b.id; });
    return out;
}

std::optional<WaypointRecord>
EssentialsRepository::getPersonalWaypoint(std::string_view ownerXuid, std::string_view name) const {
    std::shared_lock lock{mMutex};
    auto             pit = mPersonalNameToId.find(std::string{ownerXuid});
    if (pit == mPersonalNameToId.end()) {
        return std::nullopt;
    }
    auto hit = pit->second.find(std::string{name});
    if (hit == pit->second.end()) {
        return std::nullopt;
    }
    auto wit = mById.find(hit->second);
    if (wit == mById.end()) {
        return std::nullopt;
    }
    return wit->second;
}

int EssentialsRepository::getPersonalWaypointCount(std::string_view ownerXuid) const {
    std::shared_lock lock{mMutex};
    auto             pit = mPersonalNameToId.find(std::string{ownerXuid});
    if (pit == mPersonalNameToId.end()) {
        return 0;
    }
    return static_cast<int>(pit->second.size());
}

WaypointUpsertResult EssentialsRepository::upsertPersonalWaypoint(
    std::string_view ownerXuid,
    std::string_view name,
    Location         location,
    int64_t          updatedAt
) {
    if (updatedAt == 0) {
        updatedAt = nowUnixSeconds();
    }

    WaypointUpsertResult result{};
    {
        std::unique_lock lock{mMutex};
        auto&            nameMap = mPersonalNameToId[std::string{ownerXuid}];
        if (auto it = nameMap.find(std::string{name}); it != nameMap.end()) {
            if (auto wit = mById.find(it->second); wit != mById.end()) {
                wit->second.location  = location;
                wit->second.updatedAt = updatedAt;
                result.record         = wit->second;
                result.updatedExisting = true;
            }
        }
        if (!result.updatedExisting) {
            int64_t const  newId = mNextPlayerWaypointId++;
            WaypointRecord rec{
                .id          = newId,
                .scope       = WaypointScope::Personal,
                .ownerId     = std::string{ownerXuid},
                .name        = std::string{name},
                .isShared    = false,
                .description = {},
                .icon        = {},
                .location    = location,
                .createdBy   = std::string{ownerXuid},
                .updatedAt   = updatedAt,
            };
            nameMap.insert_or_assign(rec.name, newId);
            mById.insert_or_assign(newId, rec);
            result.record          = std::move(rec);
            result.updatedExisting = false;
        }
    }

    if (result.updatedExisting) {
        persistUpdateWaypointLocation(result.record.id, result.record.location, result.record.updatedAt);
    } else {
        persistInsertWaypoint(result.record);
    }
    return result;
}

std::vector<WaypointRecord> EssentialsRepository::listServerWaypoints() const {
    std::vector<WaypointRecord> out;
    {
        std::shared_lock lock{mMutex};
        out.reserve(mServerNameToId.size());
        for (auto const& [_, id] : mServerNameToId) {
            if (auto wit = mById.find(id); wit != mById.end()) {
                out.push_back(wit->second);
            }
        }
    }
    std::sort(out.begin(), out.end(), [](WaypointRecord const& a, WaypointRecord const& b) { return a.id < b.id; });
    return out;
}

std::optional<WaypointRecord> EssentialsRepository::getServerWaypoint(std::string_view name) const {
    std::shared_lock lock{mMutex};
    auto             it = mServerNameToId.find(std::string{name});
    if (it == mServerNameToId.end()) {
        return std::nullopt;
    }
    auto wit = mById.find(it->second);
    if (wit == mById.end()) {
        return std::nullopt;
    }
    return wit->second;
}

WaypointUpsertResult EssentialsRepository::upsertServerWaypoint(
    std::string_view name,
    Location         location,
    std::string_view createdBy,
    int64_t          updatedAt
) {
    if (updatedAt == 0) {
        updatedAt = nowUnixSeconds();
    }

    WaypointUpsertResult result{};
    {
        std::unique_lock lock{mMutex};
        if (auto it = mServerNameToId.find(std::string{name}); it != mServerNameToId.end()) {
            if (auto wit = mById.find(it->second); wit != mById.end()) {
                wit->second.location  = location;
                wit->second.updatedAt = updatedAt;
                result.record         = wit->second;
                result.updatedExisting = true;
            }
        }
        if (!result.updatedExisting) {
            int64_t const newId = (mNextServerWaypointId <= kLastServerWaypointId) ? mNextServerWaypointId++
                                                                                    : mNextPlayerWaypointId++;
            WaypointRecord rec{
                .id          = newId,
                .scope       = WaypointScope::Server,
                .ownerId     = {},
                .name        = std::string{name},
                .isShared    = true,
                .description = {},
                .icon        = {},
                .location    = location,
                .createdBy   = std::string{createdBy},
                .updatedAt   = updatedAt,
            };
            mServerNameToId.insert_or_assign(rec.name, newId);
            mById.insert_or_assign(newId, rec);
            result.record          = std::move(rec);
            result.updatedExisting = false;
        }
    }

    if (result.updatedExisting) {
        persistUpdateWaypointLocation(result.record.id, result.record.location, result.record.updatedAt);
    } else {
        persistInsertWaypoint(result.record);
    }
    return result;
}

std::optional<WaypointRecord>
EssentialsRepository::updateWaypointLocationById(int64_t id, Location location, int64_t updatedAt) {
    if (updatedAt == 0) {
        updatedAt = nowUnixSeconds();
    }

    std::optional<WaypointRecord> updated;
    {
        std::unique_lock lock{mMutex};
        auto             it = mById.find(id);
        if (it == mById.end()) {
            return std::nullopt;
        }
        it->second.location  = location;
        it->second.updatedAt = updatedAt;
        updated              = it->second;
    }

    persistUpdateWaypointLocation(updated->id, updated->location, updated->updatedAt);
    return updated;
}

WaypointRenameResult
EssentialsRepository::renameWaypointById(int64_t id, std::string_view newName, int64_t updatedAt) {
    if (updatedAt == 0) {
        updatedAt = nowUnixSeconds();
    }

    WaypointRenameResult result{};
    bool                 needsPersist = false;
    {
        std::unique_lock lock{mMutex};
        auto             it = mById.find(id);
        if (it == mById.end()) {
            return result;
        }
        auto& rec = it->second;
        if (rec.name == newName) {
            result.status  = WaypointRenameStatus::Ok;
            result.record  = rec;
            result.oldName = rec.name;
            return result;
        }

        if (rec.scope == WaypointScope::Personal) {
            auto& nameMap = mPersonalNameToId[rec.ownerId];
            if (nameMap.contains(std::string{newName})) {
                result.status = WaypointRenameStatus::DuplicateName;
                return result;
            }
            nameMap.erase(rec.name);
            nameMap.insert_or_assign(std::string{newName}, id);
        } else if (rec.scope == WaypointScope::Server) {
            if (mServerNameToId.contains(std::string{newName})) {
                result.status = WaypointRenameStatus::DuplicateName;
                return result;
            }
            mServerNameToId.erase(rec.name);
            mServerNameToId.insert_or_assign(std::string{newName}, id);
        } else {
            return result;
        }

        result.oldName = std::move(rec.name);
        rec.name       = std::string{newName};
        rec.updatedAt  = updatedAt;
        result.status  = WaypointRenameStatus::Ok;
        result.record  = rec;
        needsPersist   = true;
    }

    if (needsPersist) {
        std::vector<sks::core::DbValue> params{result.record.name, result.record.updatedAt, result.record.id};
        sks::core::db().executeAsync(
            kModName,
            "UPDATE sks_ess_waypoints SET name = ?, updated_at = ? WHERE id = ?;",
            std::move(params)
        );
    }
    return result;
}

std::optional<WaypointRecord> EssentialsRepository::deleteWaypointById(int64_t id) {
    std::optional<WaypointRecord> removed;
    {
        std::unique_lock lock{mMutex};
        auto             it = mById.find(id);
        if (it == mById.end()) {
            return std::nullopt;
        }
        removed = it->second;
        if (removed->scope == WaypointScope::Personal) {
            if (auto pit = mPersonalNameToId.find(removed->ownerId); pit != mPersonalNameToId.end()) {
                pit->second.erase(removed->name);
                if (pit->second.empty()) {
                    mPersonalNameToId.erase(pit);
                }
            }
        } else if (removed->scope == WaypointScope::Server) {
            mServerNameToId.erase(removed->name);
        }
        mById.erase(it);
    }

    std::vector<sks::core::DbValue> params{removed->id};
    sks::core::db().executeAsync(kModName, "DELETE FROM sks_ess_waypoints WHERE id = ?;", std::move(params));
    return removed;
}

std::optional<WaypointRecord> EssentialsRepository::getSpawnWaypoint() const {
    std::shared_lock lock{mMutex};
    auto             it = mById.find(kSpawnWaypointId);
    if (it == mById.end() || it->second.scope != WaypointScope::Server) {
        return std::nullopt;
    }
    return it->second;
}

void EssentialsRepository::setSpawnWaypoint(Location location, std::string_view createdBy, int64_t updatedAt) {
    if (updatedAt == 0) {
        updatedAt = nowUnixSeconds();
    }

    WaypointRecord rec{
        .id          = kSpawnWaypointId,
        .scope       = WaypointScope::Server,
        .ownerId     = {},
        .name        = "spawn",
        .isShared    = true,
        .description = {},
        .icon        = {},
        .location    = location,
        .createdBy   = std::string{createdBy},
        .updatedAt   = updatedAt,
    };
    {
        std::unique_lock lock{mMutex};
        mById.insert_or_assign(kSpawnWaypointId, rec);
        mServerNameToId.insert_or_assign("spawn", kSpawnWaypointId);
    }

    std::vector<sks::core::DbValue> params{
        static_cast<int64_t>(location.dimId),
        static_cast<double>(location.x),
        static_cast<double>(location.y),
        static_cast<double>(location.z),
        static_cast<double>(location.yaw),
        static_cast<double>(location.pitch),
        std::string{createdBy},
        updatedAt,
    };
    sks::core::db().executeAsync(
        kModName,
        "INSERT INTO sks_ess_waypoints "
        "(id, scope, owner_id, name, is_shared, description, icon, "
        "dim_id, x, y, z, yaw, pitch, created_by, updated_at) "
        "VALUES (1, 1, '', 'spawn', 1, '', '', ?, ?, ?, ?, ?, ?, ?, ?) "
        "ON CONFLICT(id) DO UPDATE SET "
        "scope = 1, owner_id = '', name = 'spawn', is_shared = 1, "
        "dim_id = excluded.dim_id, x = excluded.x, y = excluded.y, z = excluded.z, "
        "yaw = excluded.yaw, pitch = excluded.pitch, "
        "created_by = excluded.created_by, updated_at = excluded.updated_at;",
        std::move(params)
    );
}

std::optional<std::string> EssentialsRepository::getNick(std::string_view xuid) const {
    std::shared_lock lock{mMutex};
    auto             it = mNicks.find(std::string{xuid});
    if (it == mNicks.end()) {
        return std::nullopt;
    }
    return it->second.nick;
}

void EssentialsRepository::upsertNick(std::string_view xuid, std::string_view nick) {
    NickRecord rec{
        .xuid      = std::string{xuid},
        .nick      = std::string{nick},
        .updatedAt = nowUnixSeconds(),
    };
    {
        std::unique_lock lock{mMutex};
        mNicks.insert_or_assign(rec.xuid, rec);
    }

    std::vector<sks::core::DbValue> params{rec.xuid, rec.nick, rec.updatedAt};
    sks::core::db().executeAsync(
        kModName,
        "INSERT OR REPLACE INTO sks_ess_nicks (xuid, nick, updated_at) VALUES (?, ?, ?);",
        std::move(params)
    );
}

bool EssentialsRepository::deleteNick(std::string_view xuid) {
    bool erased = false;
    {
        std::unique_lock lock{mMutex};
        erased = mNicks.erase(std::string{xuid}) > 0;
    }
    if (!erased) {
        return false;
    }

    std::vector<sks::core::DbValue> params{std::string{xuid}};
    sks::core::db().executeAsync(kModName, "DELETE FROM sks_ess_nicks WHERE xuid = ?;", std::move(params));
    return true;
}

std::optional<BackRecord> EssentialsRepository::getBack(std::string_view xuid) const {
    std::shared_lock lock{mMutex};
    auto             it = mBack.find(std::string{xuid});
    if (it == mBack.end()) {
        return std::nullopt;
    }
    return it->second;
}

void EssentialsRepository::upsertBack(BackRecord record) {
    if (record.updatedAt == 0) {
        record.updatedAt = nowUnixSeconds();
    }
    {
        std::unique_lock lock{mMutex};
        mBack.insert_or_assign(record.xuid, record);
    }

    std::vector<sks::core::DbValue> params{
        record.xuid,
        static_cast<int64_t>(record.location.dimId),
        static_cast<double>(record.location.x),
        static_cast<double>(record.location.y),
        static_cast<double>(record.location.z),
        static_cast<double>(record.location.yaw),
        static_cast<double>(record.location.pitch),
        record.reason,
        record.updatedAt,
    };
    sks::core::db().executeAsync(
        kModName,
        "INSERT OR REPLACE INTO sks_ess_back (xuid, dim_id, x, y, z, yaw, pitch, reason, updated_at) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);",
        std::move(params)
    );
}

bool EssentialsRepository::deleteBack(std::string_view xuid) {
    bool erased = false;
    {
        std::unique_lock lock{mMutex};
        erased = mBack.erase(std::string{xuid}) > 0;
    }
    if (!erased) {
        return false;
    }

    std::vector<sks::core::DbValue> params{std::string{xuid}};
    sks::core::db().executeAsync(kModName, "DELETE FROM sks_ess_back WHERE xuid = ?;", std::move(params));
    return true;
}

std::optional<RollbackRecord> EssentialsRepository::getRollback(std::string_view xuid) const {
    std::shared_lock lock{mMutex};
    auto             it = mRollbacks.find(std::string{xuid});
    if (it == mRollbacks.end()) {
        return std::nullopt;
    }
    return it->second;
}

ll::Expected<> EssentialsRepository::upsertRollbackSync(RollbackRecord record) {
    if (record.createdAt == 0) {
        record.createdAt = nowUnixSeconds();
    }

    std::vector<sks::core::DbValue> params{
        record.xuid,
        static_cast<int64_t>(record.location.dimId),
        static_cast<double>(record.location.x),
        static_cast<double>(record.location.y),
        static_cast<double>(record.location.z),
        static_cast<double>(record.location.yaw),
        static_cast<double>(record.location.pitch),
        record.createdAt,
    };
    auto res = sks::core::db().execute(
        "INSERT OR REPLACE INTO sks_ess_tp_rollbacks (xuid, dim_id, x, y, z, yaw, pitch, created_at) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?);",
        params
    );
    if (!res) {
        return ll::makeStringError("failed to persist tp rollback: " + res.error().message());
    }

    std::unique_lock lock{mMutex};
    mRollbacks.insert_or_assign(record.xuid, std::move(record));
    return {};
}

void EssentialsRepository::deleteRollback(std::string_view xuid) {
    bool erased = false;
    {
        std::unique_lock lock{mMutex};
        erased = mRollbacks.erase(std::string{xuid}) > 0;
    }
    if (!erased) {
        return;
    }

    std::vector<sks::core::DbValue> params{std::string{xuid}};
    sks::core::db().executeAsync(kModName, "DELETE FROM sks_ess_tp_rollbacks WHERE xuid = ?;", std::move(params));
}

} // namespace sks::essentials

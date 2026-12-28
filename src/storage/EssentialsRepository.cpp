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

constexpr std::string_view kModName          = "SKS-Essentials";
constexpr std::string_view kMigrationModule  = "sks-essentials";
constexpr int32_t          kMigrationVersion = 1;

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

} // namespace

int64_t EssentialsRepository::nowUnixSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

ll::Expected<> EssentialsRepository::initialize() {
    auto& db = sks::core::db();
    if (auto mig = db.runMigration(kMigrationModule, kMigrationVersion, kMigrationSqlV1); !mig) {
        return ll::makeStringError("failed to run SKS-Essentials migration: " + mig.error().message());
    }

    auto homesRes = db.query("SELECT xuid, name, dim_id, x, y, z, yaw, pitch, updated_at FROM sks_ess_homes;");
    if (!homesRes) {
        return ll::makeStringError("failed to preload sks_ess_homes: " + homesRes.error().message());
    }

    auto warpsRes = db.query("SELECT name, dim_id, x, y, z, yaw, pitch, created_by, updated_at FROM sks_ess_warps;");
    if (!warpsRes) {
        return ll::makeStringError("failed to preload sks_ess_warps: " + warpsRes.error().message());
    }

    auto spawnRes = db.query("SELECT dim_id, x, y, z, yaw, pitch FROM sks_ess_spawn WHERE id = 1;");
    if (!spawnRes) {
        return ll::makeStringError("failed to preload sks_ess_spawn: " + spawnRes.error().message());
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

    std::unordered_map<std::string, std::unordered_map<std::string, HomeRecord>> homes;
    for (auto const& row : *homesRes) {
        if (row.size() < 9) {
            continue;
        }
        HomeRecord rec{
            .xuid      = readString(row[0]),
            .name      = readString(row[1]),
            .location  = readLocation(row, 2),
            .updatedAt = readInt64(row[8]),
        };
        if (!rec.xuid.empty() && !rec.name.empty()) {
            homes[rec.xuid].insert_or_assign(rec.name, std::move(rec));
        }
    }

    std::unordered_map<std::string, WarpRecord> warps;
    for (auto const& row : *warpsRes) {
        if (row.size() < 9) {
            continue;
        }
        WarpRecord rec{
            .name      = readString(row[0]),
            .location  = readLocation(row, 1),
            .createdBy = readString(row[7]),
            .updatedAt = readInt64(row[8]),
        };
        if (!rec.name.empty()) {
            warps.insert_or_assign(rec.name, std::move(rec));
        }
    }

    std::optional<Location> spawn;
    if (!spawnRes->empty() && (*spawnRes)[0].size() >= 6) {
        spawn = readLocation((*spawnRes)[0], 0);
    }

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
        mHomes     = std::move(homes);
        mWarps     = std::move(warps);
        mSpawn     = std::move(spawn);
        mNicks     = std::move(nicks);
        mBack      = std::move(back);
        mRollbacks = std::move(rollbacks);
    }
    return {};
}

void EssentialsRepository::clear() {
    std::unique_lock lock{mMutex};
    mHomes.clear();
    mWarps.clear();
    mSpawn.reset();
    mNicks.clear();
    mBack.clear();
    mRollbacks.clear();
}

std::vector<HomeRecord> EssentialsRepository::listHomes(std::string_view xuid) const {
    std::vector<HomeRecord> out;
    {
        std::shared_lock lock{mMutex};
        auto             it = mHomes.find(std::string{xuid});
        if (it == mHomes.end()) {
            return out;
        }
        out.reserve(it->second.size());
        for (auto const& [_, rec] : it->second) {
            out.push_back(rec);
        }
    }
    std::sort(out.begin(), out.end(), [](HomeRecord const& a, HomeRecord const& b) { return a.name < b.name; });
    return out;
}

std::optional<HomeRecord> EssentialsRepository::getHome(std::string_view xuid, std::string_view name) const {
    std::shared_lock lock{mMutex};
    auto             pit = mHomes.find(std::string{xuid});
    if (pit == mHomes.end()) {
        return std::nullopt;
    }
    auto hit = pit->second.find(std::string{name});
    if (hit == pit->second.end()) {
        return std::nullopt;
    }
    return hit->second;
}

int EssentialsRepository::getHomeCount(std::string_view xuid) const {
    std::shared_lock lock{mMutex};
    auto             it = mHomes.find(std::string{xuid});
    if (it == mHomes.end()) {
        return 0;
    }
    return static_cast<int>(it->second.size());
}

bool EssentialsRepository::upsertHome(HomeRecord record) {
    if (record.updatedAt == 0) {
        record.updatedAt = nowUnixSeconds();
    }

    bool overwritten = false;
    {
        std::unique_lock lock{mMutex};
        auto&            playerHomes = mHomes[record.xuid];
        overwritten                  = playerHomes.contains(record.name);
        playerHomes.insert_or_assign(record.name, record);
    }

    std::vector<sks::core::DbValue> params{
        record.xuid,
        record.name,
        static_cast<int64_t>(record.location.dimId),
        static_cast<double>(record.location.x),
        static_cast<double>(record.location.y),
        static_cast<double>(record.location.z),
        static_cast<double>(record.location.yaw),
        static_cast<double>(record.location.pitch),
        record.updatedAt,
    };
    sks::core::db().executeAsync(
        kModName,
        "INSERT OR REPLACE INTO sks_ess_homes (xuid, name, dim_id, x, y, z, yaw, pitch, updated_at) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);",
        std::move(params)
    );
    return overwritten;
}

bool EssentialsRepository::deleteHome(std::string_view xuid, std::string_view name) {
    bool erased = false;
    {
        std::unique_lock lock{mMutex};
        auto             pit = mHomes.find(std::string{xuid});
        if (pit != mHomes.end()) {
            erased = pit->second.erase(std::string{name}) > 0;
            if (pit->second.empty()) {
                mHomes.erase(pit);
            }
        }
    }
    if (!erased) {
        return false;
    }

    std::vector<sks::core::DbValue> params{std::string{xuid}, std::string{name}};
    sks::core::db().executeAsync(kModName, "DELETE FROM sks_ess_homes WHERE xuid = ? AND name = ?;", std::move(params));
    return true;
}

std::vector<WarpRecord> EssentialsRepository::listWarps() const {
    std::vector<WarpRecord> out;
    {
        std::shared_lock lock{mMutex};
        out.reserve(mWarps.size());
        for (auto const& [_, rec] : mWarps) {
            out.push_back(rec);
        }
    }
    std::sort(out.begin(), out.end(), [](WarpRecord const& a, WarpRecord const& b) { return a.name < b.name; });
    return out;
}

std::optional<WarpRecord> EssentialsRepository::getWarp(std::string_view name) const {
    std::shared_lock lock{mMutex};
    auto             it = mWarps.find(std::string{name});
    if (it == mWarps.end()) {
        return std::nullopt;
    }
    return it->second;
}

void EssentialsRepository::upsertWarp(WarpRecord record) {
    if (record.updatedAt == 0) {
        record.updatedAt = nowUnixSeconds();
    }

    {
        std::unique_lock lock{mMutex};
        mWarps.insert_or_assign(record.name, record);
    }

    std::vector<sks::core::DbValue> params{
        record.name,
        static_cast<int64_t>(record.location.dimId),
        static_cast<double>(record.location.x),
        static_cast<double>(record.location.y),
        static_cast<double>(record.location.z),
        static_cast<double>(record.location.yaw),
        static_cast<double>(record.location.pitch),
        record.createdBy,
        record.updatedAt,
    };
    sks::core::db().executeAsync(
        kModName,
        "INSERT OR REPLACE INTO sks_ess_warps (name, dim_id, x, y, z, yaw, pitch, created_by, updated_at) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?);",
        std::move(params)
    );
}

bool EssentialsRepository::deleteWarp(std::string_view name) {
    bool erased = false;
    {
        std::unique_lock lock{mMutex};
        erased = mWarps.erase(std::string{name}) > 0;
    }
    if (!erased) {
        return false;
    }

    std::vector<sks::core::DbValue> params{std::string{name}};
    sks::core::db().executeAsync(kModName, "DELETE FROM sks_ess_warps WHERE name = ?;", std::move(params));
    return true;
}

std::optional<Location> EssentialsRepository::getSpawn() const {
    std::shared_lock lock{mMutex};
    return mSpawn;
}

void EssentialsRepository::setSpawn(Location location) {
    {
        std::unique_lock lock{mMutex};
        mSpawn = location;
    }

    std::vector<sks::core::DbValue> params{
        static_cast<int64_t>(location.dimId),
        static_cast<double>(location.x),
        static_cast<double>(location.y),
        static_cast<double>(location.z),
        static_cast<double>(location.yaw),
        static_cast<double>(location.pitch),
    };
    sks::core::db().executeAsync(
        kModName,
        "INSERT OR REPLACE INTO sks_ess_spawn (id, dim_id, x, y, z, yaw, pitch) VALUES (1, ?, ?, ?, ?, ?, ?);",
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

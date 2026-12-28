#pragma once

#include "core/Config.hpp"
#include "storage/SqliteDatabase.hpp"

#include <map>
#include <string>

namespace quantariat {

// Builds strictly allowlisted JSON snapshot files (zero secrets, zero account numbers).
class SnapshotBuilder {
public:
    static std::map<std::string, std::string> buildAllowlistedJson(SqliteDatabase& db,
                                                                   const Config& cfg,
                                                                   double usdCadRate = 0.0);
    static double resolveUsdCadRate(SqliteDatabase& db, double explicitRate = 0.0);
    static bool containsForbiddenSecretKey(const std::string& jsonText);
};

}  // namespace quantariat

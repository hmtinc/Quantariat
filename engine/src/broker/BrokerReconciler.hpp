#pragma once

#include "broker/IBroker.hpp"
#include "storage/Repositories.hpp"

#include <cstdint>
#include <string>

namespace quantariat {

struct DriftReport {
    bool ok = false;
    double ledgerCash = 0.0;
    double brokerCash = 0.0;
    double drift = 0.0;
    int64_t syncedAt = 0;
    std::string note;
};

// Once-a-day reconciliation between local SQLite ledger and active broker.
class BrokerReconciler {
public:
    static DriftReport syncDaily(LedgerRepo& ledgerRepo,
                                 double brokerReportedCash,
                                 int64_t nowUnix);
};

}  // namespace quantariat

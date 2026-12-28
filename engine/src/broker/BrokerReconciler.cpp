#include "broker/BrokerReconciler.hpp"

#include <cmath>
#include <iomanip>
#include <sstream>

namespace quantariat {

DriftReport BrokerReconciler::syncDaily(LedgerRepo& ledgerRepo,
                                        double brokerReportedCash,
                                        int64_t nowUnix) {
    auto state = ledgerRepo.getState();
    DriftReport report;
    report.ledgerCash = state.cashAvailable;
    report.brokerCash = brokerReportedCash;
    report.drift = brokerReportedCash - state.cashAvailable;
    report.syncedAt = nowUnix;
    report.ok = std::fabs(report.drift) < 1.0;

    state.lastBrokerSyncAt = nowUnix;
    state.lastSyncDrift = report.drift;
    ledgerRepo.updateState(state);

    std::ostringstream oss;
    oss << std::fixed << std::setprecision(2);
    if (report.ok) {
        oss << "In sync (drift=$" << report.drift << ")";
    } else {
        oss << "DRIFT DETECTED: ledger=$" << report.ledgerCash
            << " vs broker=$" << report.brokerCash
            << " (delta=$" << report.drift << ")";
    }
    report.note = oss.str();
    return report;
}

}  // namespace quantariat

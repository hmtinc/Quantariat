import SwiftUI

struct OverviewView: View {
    @Bindable var appState: AppState
    @State private var confirmClearShortlist: Bool = false

    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            HStack {
                Text("Overview")
                    .font(.largeTitle.bold())
                Spacer()
                RestoreTierInfoButton()
                if let status = appState.status {
                    Button(status.paused ? "Resume Daemon" : "Pause Daemon") {
                        appState.togglePause()
                    }
                }
                Button("Run Tier-1 Scan") {
                    appState.triggerJob("scan-tier1")
                }
                .buttonStyle(.borderedProminent)
            }

            TierInfoBanner()

            if let s = appState.status {
                LazyVGrid(
                    columns: [GridItem(.flexible()), GridItem(.flexible()), GridItem(.flexible())],
                    spacing: 12
                ) {
                    KpiCard(title: "Cash Available", value: String(format: "$%.2f", s.cashAvailable))
                    KpiCard(title: "Total Equity", value: String(format: "$%.2f", s.equityTotal))
                    KpiCard(title: "Broker Mode", value: s.brokerMode.uppercased())
                    KpiCard(title: "Universe", value: "\(s.universeCount) tickers")
                    KpiCard(title: "Open Positions", value: "\(s.openPositions)")
                    KpiCard(title: "R Runtime", value: s.rscriptOk ? "OK" : "MISSING")
                }
            } else {
                ContentUnavailableView(
                    "Daemon Not Running",
                    systemImage: "power",
                    description: Text("Start `quantariat daemon` to connect over the local Unix socket.")
                )
            }

            Divider()

            HStack(spacing: 10) {
                Text("Latest Shortlist")
                    .font(.headline)
                Spacer()
                Text("\(appState.shortlist.count) tickers")
                    .font(.caption)
                    .foregroundStyle(.secondary)
                Button("Clear Shortlist") {
                    confirmClearShortlist = true
                }
                .buttonStyle(.bordered)
                .controlSize(.small)
                .disabled(appState.shortlist.isEmpty || !appState.isConnected)
                .help("Clear cached algorithm evaluations so the next scan rebuilds the shortlist from scratch")
            }
            .alert("Clear Shortlist & Evaluations?", isPresented: $confirmClearShortlist) {
                Button("Clear", role: .destructive) {
                    appState.clearShortlist()
                }
                Button("Cancel", role: .cancel) {}
            } message: {
                Text("Removes all cached algorithm scores from the database. Run a Tier-1 or Tier-2 scan afterward to repopulate the shortlist with your current R scripts and weights.")
            }

            if appState.shortlist.isEmpty {
                VStack {
                    Spacer()
                    Text("No evaluations recorded yet.")
                        .foregroundStyle(.secondary)
                    Spacer()
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            } else {
                Table(appState.shortlist) {
                    TableColumn("Ticker") { item in
                        Text(item.ticker).font(.body.bold())
                    }
                    .width(min: 80, ideal: 95, max: 140)
                    TableColumn("Score") { item in
                        Text(String(format: "%.1f", item.score))
                            .font(.body.monospacedDigit())
                    }
                    .width(min: 65, ideal: 80, max: 110)
                    TableColumn("Verdict") { item in
                        Text(item.verdict)
                            .font(.caption.bold())
                            .foregroundStyle(
                                item.verdict.contains("BUY") ? .green :
                                item.verdict.contains("SELL") ? .red : .secondary
                            )
                    }
                    .width(min: 95, ideal: 115, max: 150)
                    TableColumn("Consensus") { item in
                        Text(String(format: "%.0f%%", item.consensusPct * 100))
                            .font(.body.monospacedDigit())
                    }
                    .width(min: 80, ideal: 95, max: 120)
                    TableColumn("Diagnostics / Note") { item in
                        Text(item.note)
                            .font(.caption.monospaced())
                            .foregroundStyle(.secondary)
                            .lineLimit(1)
                            .help(item.note)
                    }
                    .width(min: 220, ideal: 420)
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            }
        }
        .padding(24)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
    }
}

private struct KpiCard: View {
    let title: String
    let value: String

    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            Text(title)
                .font(.caption)
                .foregroundStyle(.secondary)
            Text(value)
                .font(.title2.bold())
        }
        .frame(maxWidth: .infinity, alignment: .leading)
        .padding(14)
        .background(.quaternary.opacity(0.4), in: RoundedRectangle(cornerRadius: 10))
    }
}

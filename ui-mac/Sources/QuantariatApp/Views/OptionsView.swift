import SwiftUI

struct OptionsView: View {
    @Bindable var appState: AppState

    @State private var enabled: Bool = true
    @State private var onlyMarketHours: Bool = true
    @State private var intervalMinutesText: String = "30"
    @State private var maxTickersText: String = "15"
    @State private var loadedOnce: Bool = false

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 18) {
                HStack {
                    VStack(alignment: .leading, spacing: 4) {
                        Text("Options Flow")
                            .font(.largeTitle.bold())
                        Text("Aggregates nearest-expiry call/put volume, open interest, put/call ratio, and ATM implied volatility for top shortlisted US equities.")
                            .font(.callout)
                            .foregroundStyle(.secondary)
                    }
                    Spacer()
                    Text("Yahoo Finance (Free)")
                        .font(.caption.bold())
                        .padding(.horizontal, 12)
                        .padding(.vertical, 6)
                        .background(Color.blue.opacity(0.16), in: Capsule())
                }

                Divider()

                // Light-blue info banner
                HStack(alignment: .top, spacing: 12) {
                    Image(systemName: "info.circle.fill")
                        .font(.title3)
                        .foregroundStyle(.blue)
                        .padding(.top, 1)
                    VStack(alignment: .leading, spacing: 4) {
                        Text("Free Prototype Source & Coverage Notes")
                            .font(.subheadline.bold())
                        Text("Yahoo Finance options chains are delayed and rate-limited (no API key required). Volume resets daily while open interest updates once daily post-OCC clearing. Canadian TSX (.TO) stocks are skipped cleanly. Snapshots under 24h old are passed into the LLM Gate prompt.")
                            .font(.caption)
                            .foregroundStyle(.primary.opacity(0.88))
                    }
                    Spacer()
                }
                .padding(14)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(Color.blue.opacity(0.12), in: RoundedRectangle(cornerRadius: 10))
                .overlay(
                    RoundedRectangle(cornerRadius: 10)
                        .stroke(Color.blue.opacity(0.35), lineWidth: 1)
                )

                // Settings card
                VStack(alignment: .leading, spacing: 12) {
                    Text("Polling Settings")
                        .font(.headline)

                    Toggle("Enable automatic options polling", isOn: $enabled)
                    Toggle("Scheduled polling during regular US market hours only", isOn: $onlyMarketHours)

                    Grid(alignment: .leading, horizontalSpacing: 16, verticalSpacing: 10) {
                        GridRow {
                            Text("Interval (minutes)").foregroundStyle(.secondary)
                            TextField("30", text: $intervalMinutesText)
                                .textFieldStyle(.roundedBorder)
                                .frame(width: 90)
                            Text("Max US tickers / run").foregroundStyle(.secondary)
                            TextField("15", text: $maxTickersText)
                                .textFieldStyle(.roundedBorder)
                                .frame(width: 90)
                        }
                    }
                    .padding(.top, 4)
                }
                .padding(16)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 12))

                // Standalone action bar
                HStack(spacing: 10) {
                    Button("Save Settings") {
                        let mins = max(5, Int(intervalMinutesText) ?? 30)
                        let maxT = max(1, min(50, Int(maxTickersText) ?? 15))
                        appState.saveOptionsConfig(OptionsConfigSnapshot(
                            enabled: enabled,
                            provider: appState.optionsConfig?.provider ?? "yahoo",
                            intervalSec: mins * 60,
                            maxTickersPerRun: maxT,
                            onlyDuringMarketHours: onlyMarketHours
                        ))
                    }
                    .buttonStyle(.borderedProminent)

                    Button("Refresh Options Now") {
                        appState.triggerJob("options-refresh")
                    }
                    .buttonStyle(.bordered)

                    Spacer()
                }

                // Latest Snapshots Table
                VStack(alignment: .leading, spacing: 10) {
                    Text("Latest Options Snapshots (\(appState.optionsSnapshots.count))")
                        .font(.headline)

                    if appState.optionsSnapshots.isEmpty {
                        Text("No options snapshots cached yet. Click \"Refresh Options Now\" to fetch nearest-expiry chains for top shortlisted US tickers.")
                            .foregroundStyle(.secondary)
                    } else {
                        Table(appState.optionsSnapshots) {
                            TableColumn("Ticker") { s in
                                Text(s.ticker).font(.body.bold())
                            }
                            .width(80)

                            TableColumn("Calls Vol") { s in
                                Text("\(s.callVolume)").monospacedDigit()
                            }

                            TableColumn("Puts Vol") { s in
                                Text("\(s.putVolume)").monospacedDigit()
                            }

                            TableColumn("P/C Ratio") { s in
                                if s.putCallRatio >= 0 {
                                    Text(String(format: "%.2f", s.putCallRatio))
                                        .monospacedDigit()
                                        .foregroundStyle(s.putCallRatio > 1.2 ? .orange : (s.putCallRatio < 0.7 ? .green : .primary))
                                } else {
                                    Text("N/A").foregroundStyle(.secondary)
                                }
                            }

                            TableColumn("Call OI") { s in
                                Text("\(s.callOi)").monospacedDigit()
                            }

                            TableColumn("Put OI") { s in
                                Text("\(s.putOi)").monospacedDigit()
                            }

                            TableColumn("ATM IV") { s in
                                if s.atmIv > 0 {
                                    Text(String(format: "%.1f%%", s.atmIv * 100.0)).monospacedDigit()
                                } else {
                                    Text("N/A").foregroundStyle(.secondary)
                                }
                            }

                            TableColumn("Updated") { s in
                                Text(relativeAge(s.snapshotTime))
                                    .font(.caption)
                                    .foregroundStyle(.secondary)
                            }
                            .width(75)
                        }
                        .frame(minHeight: 240)
                    }
                }
            }
            .padding(24)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        .onAppear {
            if !loadedOnce {
                syncFromState()
                loadedOnce = true
            }
        }
        .onChange(of: appState.optionsConfig) { _, _ in
            syncFromState()
        }
    }

    private func syncFromState() {
        guard let cfg = appState.optionsConfig else { return }
        enabled = cfg.enabled
        onlyMarketHours = cfg.onlyDuringMarketHours
        intervalMinutesText = "\(max(5, cfg.intervalSec / 60))"
        maxTickersText = "\(cfg.maxTickersPerRun)"
    }

    private func relativeAge(_ unixSec: Int64) -> String {
        let diff = max(0, Int64(Date().timeIntervalSince1970) - unixSec)
        if diff < 3600 { return "\(max(1, diff / 60))m ago" }
        if diff < 86400 { return "\(diff / 3600)h ago" }
        return "\(diff / 86400)d ago"
    }
}

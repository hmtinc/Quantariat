import SwiftUI

struct ScheduleView: View {
    @Bindable var appState: AppState

    @State private var activeWindowEnabled: Bool = true
    @State private var activeWindowStartEt: String = "05:00"
    @State private var activeWindowEndEt: String = "19:00"
    @State private var activeWindowWeekdaysOnly: Bool = true
    @State private var tier1Enabled: Bool = true
    @State private var tier1Mins: String = "5"
    @State private var tier2Enabled: Bool = true
    @State private var tier2Mins: String = "60"
    @State private var tier3AmEnabled: Bool = true
    @State private var tier3AmEt: String = "08:30"
    @State private var tier3MidEnabled: Bool = true
    @State private var tier3MidEt: String = "13:00"
    @State private var newsEnabled: Bool = true
    @State private var newsMins: String = "60"
    @State private var optionsEnabled: Bool = true
    @State private var optionsMins: String = "30"
    @State private var llmEnabled: Bool = true
    @State private var llmMins: String = "60"
    @State private var publishEnabled: Bool = false
    @State private var publishMins: String = "20"
    @State private var loadedOnce: Bool = false

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 18) {
                HStack {
                    VStack(alignment: .leading, spacing: 4) {
                        Text("Schedule")
                            .font(.largeTitle.bold())
                        Text("Configure the active operating window and how often each background daemon task runs. Changes apply live without restarting the daemon.")
                            .font(.callout)
                            .foregroundStyle(.secondary)
                    }
                    Spacer()
                    if let et = appState.status?.easternTime, !et.isEmpty {
                        Text(et)
                            .font(.caption.monospacedDigit())
                            .padding(.horizontal, 10)
                            .padding(.vertical, 5)
                            .background(.quaternary.opacity(0.4), in: Capsule())
                    }
                }

                Divider()

                // Active Operating Window Card
                VStack(alignment: .leading, spacing: 12) {
                    HStack {
                        VStack(alignment: .leading, spacing: 2) {
                            Text("Active Operating Window (Eastern Time)")
                                .font(.headline)
                            Text("Scheduled background jobs only run inside this window (trading hours + buffer). Manual \"Run Now\" triggers still work anytime.")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                        Spacer()
                        if let inWindow = appState.scheduleConfig?.inActiveWindow {
                            HStack(spacing: 6) {
                                Circle()
                                    .fill(inWindow ? Color.green : Color.orange)
                                    .frame(width: 8, height: 8)
                                Text(inWindow ? "ACTIVE WINDOW" : "SLEEPING (OFF-WINDOW)")
                                    .font(.caption.bold())
                                    .foregroundStyle(inWindow ? .green : .orange)
                            }
                            .padding(.horizontal, 10)
                            .padding(.vertical, 5)
                            .background((inWindow ? Color.green : Color.orange).opacity(0.14), in: Capsule())
                        }
                    }

                    Toggle("Restrict scheduled tasks to active window", isOn: $activeWindowEnabled)
                        .toggleStyle(.switch)

                    HStack(spacing: 16) {
                        HStack(spacing: 6) {
                            Text("Start (ET)")
                                .font(.subheadline)
                                .foregroundStyle(.secondary)
                            TextField("05:00", text: $activeWindowStartEt)
                                .textFieldStyle(.roundedBorder)
                                .frame(width: 76)
                                .multilineTextAlignment(.trailing)
                                .disabled(!activeWindowEnabled)
                        }
                        HStack(spacing: 6) {
                            Text("End (ET)")
                                .font(.subheadline)
                                .foregroundStyle(.secondary)
                            TextField("19:00", text: $activeWindowEndEt)
                                .textFieldStyle(.roundedBorder)
                                .frame(width: 76)
                                .multilineTextAlignment(.trailing)
                                .disabled(!activeWindowEnabled)
                        }
                        Toggle("Weekdays only (Mon–Fri)", isOn: $activeWindowWeekdaysOnly)
                            .toggleStyle(.checkbox)
                            .disabled(!activeWindowEnabled)
                        Spacer()
                    }
                }
                .padding(16)
                .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 12))

                // Light-blue Tier-3 Rotation explainer
                HStack(alignment: .top, spacing: 12) {
                    Image(systemName: "info.circle.fill")
                        .font(.title3)
                        .foregroundStyle(.blue)
                        .padding(.top, 1)
                    VStack(alignment: .leading, spacing: 4) {
                        Text("How Twice-Daily Tier-3 Rotation Works")
                            .font(.subheadline.bold())
                        Text("Twice per day at your configured Eastern Times (default 08:30 ET morning pre-open and 13:00 ET midday), Tier-3 scans your Cold universe tickers and automatically rotates tiers: open positions stay pinned in Hot, top high-volatility movers are promoted into Hot/Warm, and quiet names rotate back to Cold.")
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

                // Task schedule rows
                VStack(spacing: 10) {
                    intervalRow(
                        title: "Tier-1 Scan (Hot)",
                        subtitle: "High-frequency scan of hot tickers & open positions",
                        enabled: $tier1Enabled,
                        valueText: $tier1Mins,
                        unitLabel: "min",
                        jobId: "scan-tier1"
                    )
                    Divider()
                    intervalRow(
                        title: "Tier-2 Scan (Warm)",
                        subtitle: "Hourly scan of warm universe tickers",
                        enabled: $tier2Enabled,
                        valueText: $tier2Mins,
                        unitLabel: "min",
                        jobId: "scan-tier2"
                    )
                    Divider()
                    intervalRow(
                        title: "Tier-3 Morning Rotation (Cold)",
                        subtitle: "Morning cold-universe scan + Hot/Warm/Cold promotion",
                        enabled: $tier3AmEnabled,
                        valueText: $tier3AmEt,
                        unitLabel: "ET (HH:MM)",
                        jobId: "scan-tier3-am"
                    )
                    Divider()
                    intervalRow(
                        title: "Tier-3 Midday Rotation (Cold)",
                        subtitle: "Midday cold-universe scan + Hot/Warm/Cold promotion",
                        enabled: $tier3MidEnabled,
                        valueText: $tier3MidEt,
                        unitLabel: "ET (HH:MM)",
                        jobId: "scan-tier3-mid"
                    )
                    Divider()
                    intervalRow(
                        title: "News Refresh",
                        subtitle: "Yahoo Finance per-stock news + tagged RSS feeds",
                        enabled: $newsEnabled,
                        valueText: $newsMins,
                        unitLabel: "min",
                        jobId: "news-refresh"
                    )
                    Divider()
                    intervalRow(
                        title: "Options Flow Refresh",
                        subtitle: "Nearest-expiry Yahoo options chains for top shortlisted US tickers",
                        enabled: $optionsEnabled,
                        valueText: $optionsMins,
                        unitLabel: "min",
                        jobId: "options-refresh"
                    )
                    Divider()
                    intervalRow(
                        title: "LLM Gate",
                        subtitle: "Batched multi-model trade review & paper execution",
                        enabled: $llmEnabled,
                        valueText: $llmMins,
                        unitLabel: "min",
                        jobId: "llm-gate"
                    )
                    Divider()
                    intervalRow(
                        title: "Website Snapshot Publish",
                        subtitle: "Commit & push read-only snapshot JSON + index.html",
                        enabled: $publishEnabled,
                        valueText: $publishMins,
                        unitLabel: "min",
                        jobId: "publish"
                    )
                }
                .padding(16)
                .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 12))

                HStack(spacing: 10) {
                    Button("Save Schedule") {
                        let req = ScheduleConfigSnapshot(
                            activeWindowEnabled: activeWindowEnabled,
                            activeWindowStartEt: activeWindowStartEt.trimmingCharacters(in: .whitespacesAndNewlines),
                            activeWindowEndEt: activeWindowEndEt.trimmingCharacters(in: .whitespacesAndNewlines),
                            activeWindowWeekdaysOnly: activeWindowWeekdaysOnly,
                            tier1Enabled: tier1Enabled,
                            tier1IntervalSec: max(1, Int(tier1Mins) ?? 5) * 60,
                            tier2Enabled: tier2Enabled,
                            tier2IntervalSec: max(5, Int(tier2Mins) ?? 60) * 60,
                            tier3AmEnabled: tier3AmEnabled,
                            tier3AmEt: tier3AmEt.trimmingCharacters(in: .whitespacesAndNewlines),
                            tier3MidEnabled: tier3MidEnabled,
                            tier3MidEt: tier3MidEt.trimmingCharacters(in: .whitespacesAndNewlines),
                            newsScheduleEnabled: newsEnabled,
                            newsIntervalSec: max(5, Int(newsMins) ?? 60) * 60,
                            optionsEnabled: optionsEnabled,
                            optionsIntervalSec: max(5, Int(optionsMins) ?? 30) * 60,
                            llmScheduleEnabled: llmEnabled,
                            llmIntervalSec: max(5, Int(llmMins) ?? 60) * 60,
                            publishEnabled: publishEnabled,
                            publishIntervalSec: max(1, Int(publishMins) ?? 20) * 60
                        )
                        appState.saveScheduleConfig(req)
                    }
                    .buttonStyle(.borderedProminent)

                    Button("Reload from Daemon") {
                        appState.refreshAll()
                        syncFromState()
                    }
                    .buttonStyle(.bordered)

                    Spacer()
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
        .onChange(of: appState.scheduleConfig) { _, _ in
            syncFromState()
        }
    }

    @ViewBuilder
    private func intervalRow(title: String,
                             subtitle: String,
                             enabled: Binding<Bool>,
                             valueText: Binding<String>,
                             unitLabel: String,
                             jobId: String) -> some View {
        HStack(spacing: 12) {
            Toggle("", isOn: enabled)
                .toggleStyle(.switch)
                .labelsHidden()
            VStack(alignment: .leading, spacing: 2) {
                Text(title).font(.subheadline.weight(.semibold))
                Text(subtitle).font(.caption).foregroundStyle(.secondary)
            }
            Spacer()
            TextField("", text: valueText)
                .textFieldStyle(.roundedBorder)
                .frame(width: 72)
                .multilineTextAlignment(.trailing)
                .disabled(!enabled.wrappedValue)
            Text(unitLabel)
                .font(.caption)
                .foregroundStyle(.secondary)
                .frame(width: 74, alignment: .leading)
            Button("Run Now") {
                appState.triggerJob(jobId)
            }
            .buttonStyle(.bordered)
            .controlSize(.small)
        }
    }

    private func syncFromState() {
        guard let s = appState.scheduleConfig else { return }
        activeWindowEnabled = s.activeWindowEnabled
        activeWindowStartEt = s.activeWindowStartEt
        activeWindowEndEt = s.activeWindowEndEt
        activeWindowWeekdaysOnly = s.activeWindowWeekdaysOnly
        tier1Enabled = s.tier1Enabled
        tier1Mins = "\(max(1, s.tier1IntervalSec / 60))"
        tier2Enabled = s.tier2Enabled
        tier2Mins = "\(max(5, s.tier2IntervalSec / 60))"
        tier3AmEnabled = s.tier3AmEnabled
        tier3AmEt = s.tier3AmEt
        tier3MidEnabled = s.tier3MidEnabled
        tier3MidEt = s.tier3MidEt
        newsEnabled = s.newsScheduleEnabled
        newsMins = "\(max(5, s.newsIntervalSec / 60))"
        optionsEnabled = s.optionsEnabled
        optionsMins = "\(max(5, s.optionsIntervalSec / 60))"
        llmEnabled = s.llmScheduleEnabled
        llmMins = "\(max(5, s.llmIntervalSec / 60))"
        publishEnabled = s.publishEnabled
        publishMins = "\(max(1, s.publishIntervalSec / 60))"
    }
}

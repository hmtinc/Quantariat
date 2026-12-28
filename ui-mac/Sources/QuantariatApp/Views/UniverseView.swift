import SwiftUI
import AppKit
import UniformTypeIdentifiers

struct UniverseView: View {
    @Bindable var appState: AppState
    @State private var sourceMode: String = "limited"
    @State private var syncedFromDaemon: Bool = false
    @State private var tickersInput: String = ""
    @State private var selectedTier: String = "hot"

    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            HStack {
                VStack(alignment: .leading, spacing: 2) {
                    Text("Universe")
                        .font(.largeTitle.bold())
                    Text("Manage tracked NYSE/NASDAQ & TSX (.TO) tickers and polling tiers.")
                        .font(.callout)
                        .foregroundStyle(.secondary)
                }
                Spacer()
                RestoreTierInfoButton()
                Button("Import CSV…") {
                    importCsvFromPanel()
                }
                .buttonStyle(.bordered)
                .disabled(sourceMode != "custom")
                .help(sourceMode == "custom"
                      ? "Import tickers from a CSV file"
                      : "Switch Universe Source to Custom to import a CSV")
                Button("Refresh Baseline") {
                    appState.refreshUniverse()
                }
                .buttonStyle(.bordered)
            }

            HStack(spacing: 14) {
                Text("Universe Source")
                    .font(.subheadline.bold())
                    .foregroundStyle(.secondary)
                Picker("Universe Source", selection: $sourceMode) {
                    Text("Limited Default").tag("limited")
                    Text("Full Default").tag("full")
                    Text("Custom").tag("custom")
                }
                .pickerStyle(.segmented)
                .labelsHidden()
                .frame(maxWidth: 380)
                .onChange(of: sourceMode) { _, newMode in
                    guard syncedFromDaemon else { return }
                    if newMode == "limited" || newMode == "full" {
                        let daemonMode = appState.riskConfig?.universeSource ?? "limited"
                        if newMode != daemonMode {
                            appState.applyUniversePreset(newMode)
                        }
                    }
                }
                Spacer()
                Text("\(appState.universe.count) active")
                    .font(.caption.monospacedDigit())
                    .foregroundStyle(.secondary)
            }
            .padding(12)
            .background(.quaternary.opacity(0.3), in: RoundedRectangle(cornerRadius: 10))

            TierInfoBanner()

            HStack(alignment: .top, spacing: 10) {
                Image(systemName: "exclamationmark.triangle.fill")
                    .foregroundStyle(.yellow)
                    .padding(.top, 1)
                Text("Manual additions override the automated tier selection rules (open positions, Yahoo movers, and average dollar volume).")
                    .font(.caption)
                    .foregroundStyle(.primary.opacity(0.9))
                Spacer()
            }
            .padding(12)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(Color.yellow.opacity(0.14), in: RoundedRectangle(cornerRadius: 10))
            .overlay(
                RoundedRectangle(cornerRadius: 10)
                    .stroke(Color.yellow.opacity(0.4), lineWidth: 1)
            )

            HStack(spacing: 12) {
                TextField("Add tickers (e.g. PLTR, SOFI, SU.TO)", text: $tickersInput)
                    .textFieldStyle(.roundedBorder)
                    .font(.system(.body, design: .monospaced))
                    .onSubmit { add() }

                Picker("Tier", selection: $selectedTier) {
                    Text("Tier 1 (Hot)").tag("hot")
                    Text("Tier 2 (Warm)").tag("warm")
                    Text("Tier 3 (Cold)").tag("cold")
                }
                .labelsHidden()
                .frame(width: 140)

                Button("Add") { add() }
                    .buttonStyle(.borderedProminent)
                    .disabled(sourceMode != "custom" || tickersInput.trimmingCharacters(in: .whitespaces).isEmpty)
            }
            .disabled(sourceMode != "custom")
            .opacity(sourceMode == "custom" ? 1.0 : 0.55)
            .padding(14)
            .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 10))

            if appState.universe.isEmpty {
                VStack {
                    Spacer()
                    ContentUnavailableView(
                        "Universe Empty",
                        systemImage: "list.bullet.rectangle",
                        description: Text("Add tickers above or click Refresh Baseline to seed starter US & TSX stocks.")
                    )
                    Spacer()
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            } else {
                Table(appState.universe) {
                    TableColumn("Ticker", value: \.ticker)
                    TableColumn("Exchange", value: \.exchange)
                    TableColumn("Tier") { item in
                        Text(item.tier.uppercased())
                            .font(.caption.bold())
                            .foregroundStyle(item.tier == "hot" ? .orange : (item.tier == "warm" ? .blue : .secondary))
                    }
                    TableColumn("Avg $ Vol") { item in
                        Text(formatDollarVol(item.avgDollarVol))
                    }
                    TableColumn("Action") { item in
                        Button("Remove") {
                            appState.removeTicker(item.ticker)
                        }
                        .buttonStyle(.bordered)
                    }
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            }
        }
        .padding(24)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        .onAppear {
            if let daemonMode = appState.riskConfig?.universeSource {
                sourceMode = daemonMode
            }
            syncedFromDaemon = true
        }
        .onChange(of: appState.riskConfig?.universeSource) { _, newDaemonMode in
            guard let newDaemonMode else { return }
            if sourceMode != "custom" || newDaemonMode == "custom" {
                sourceMode = newDaemonMode
            }
        }
    }

    private func add() {
        appState.addTickers(tickersInput, tier: selectedTier)
        tickersInput = ""
    }

    private func importCsvFromPanel() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = true
        panel.canChooseDirectories = false
        panel.allowsMultipleSelection = false
        panel.allowedContentTypes = [.commaSeparatedText, .plainText]
        panel.prompt = "Select CSV"
        guard panel.runModal() == .OK, let url = panel.url else { return }

        do {
            let csvText = try String(contentsOf: url, encoding: .utf8)
            let alert = NSAlert()
            alert.alertStyle = .informational
            alert.messageText = "Import \(url.lastPathComponent)"
            alert.informativeText = "Choose whether to merge these tickers with your existing universe table or overwrite all currently active tickers."
            alert.addButton(withTitle: "Merge")
            alert.addButton(withTitle: "Overwrite")
            alert.addButton(withTitle: "Cancel")

            let choice = alert.runModal()
            if choice == .alertFirstButtonReturn {
                sourceMode = "custom"
                appState.importUniverseCsv(csvText, mode: "merge")
            } else if choice == .alertSecondButtonReturn {
                sourceMode = "custom"
                appState.importUniverseCsv(csvText, mode: "overwrite")
            }
        } catch {
            appState.lastError = "Failed to read CSV: \(error.localizedDescription)"
        }
    }

    private func formatDollarVol(_ val: Double) -> String {
        if val >= 1e9 { return String(format: "$%.1fB", val / 1e9) }
        if val >= 1e6 { return String(format: "$%.1fM", val / 1e6) }
        return String(format: "$%.0f", val)
    }
}

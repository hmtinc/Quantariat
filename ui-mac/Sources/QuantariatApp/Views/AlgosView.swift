import SwiftUI
import AppKit

struct AlgosView: View {
    @Bindable var appState: AppState

    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            HStack(alignment: .center, spacing: 12) {
                VStack(alignment: .leading, spacing: 2) {
                    Text("Algorithms (R)")
                        .font(.largeTitle.bold())
                    Text("Drop-in single-stock scripts loaded from algos/")
                        .font(.callout)
                        .foregroundStyle(.secondary)
                }
                Spacer()
                if let s = appState.status {
                    Text(s.rscriptOk ? s.rscriptVersion : "Rscript Missing")
                        .font(.caption.monospaced())
                        .padding(.horizontal, 12)
                        .padding(.vertical, 6)
                        .background(
                            (s.rscriptOk ? Color.green : Color.red).opacity(0.15),
                            in: Capsule()
                        )
                }
            }

            Divider()

            if appState.algos.isEmpty {
                VStack(spacing: 12) {
                    Spacer()
                    ContentUnavailableView(
                        "No R Scripts Found",
                        systemImage: "doc.text",
                        description: Text("Drop single-stock .R scripts into the algos/ folder and click Refresh.")
                    )
                    Button("Refresh") {
                        appState.refreshAll()
                    }
                    .buttonStyle(.borderedProminent)
                    Spacer()
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            } else {
                Table(appState.algos) {
                    TableColumn("File", value: \.id)
                        .width(min: 115, ideal: 130)
                    TableColumn("Name", value: \.name)
                        .width(min: 140, ideal: 180)
                    TableColumn("Location") { item in
                        Text(item.path ?? "—")
                            .font(.caption.monospaced())
                            .foregroundStyle(.secondary)
                            .lineLimit(1)
                            .truncationMode(.head)
                            .help(item.path ?? "Restart daemon to load full file path")
                    }
                    .width(min: 160, ideal: 260)
                    TableColumn("Horizon", value: \.horizon)
                        .width(min: 58, ideal: 65)
                    TableColumn("Weight") { item in
                        HStack(spacing: 4) {
                            Button("-") {
                                appState.updateAlgo(id: item.id, enabled: item.enabled, weight: max(0.0, item.weight - 0.25))
                            }
                            .buttonStyle(.bordered)
                            Text(String(format: "%.2f", item.weight))
                                .font(.body.monospacedDigit())
                                .frame(width: 40)
                            Button("+") {
                                appState.updateAlgo(id: item.id, enabled: item.enabled, weight: min(5.0, item.weight + 0.25))
                            }
                            .buttonStyle(.bordered)
                        }
                    }
                    .width(min: 115, ideal: 125)
                    TableColumn("Enabled") { item in
                        Toggle("Enabled", isOn: Binding(
                            get: { item.enabled },
                            set: { newVal in
                                appState.updateAlgo(id: item.id, enabled: newVal, weight: item.weight)
                            }
                        ))
                        .toggleStyle(.switch)
                        .labelsHidden()
                    }
                    .width(min: 60, ideal: 68)
                    TableColumn("Actions") { item in
                        HStack(spacing: 6) {
                            Button {
                                revealInFinder(item)
                            } label: {
                                Label("Finder", systemImage: "folder")
                                    .labelStyle(.iconOnly)
                            }
                            .buttonStyle(.bordered)
                            .help("Open \(item.id) in Finder")
                            .disabled(item.path == nil || item.path?.isEmpty == true)

                            Button {
                                openInRStudio(item)
                            } label: {
                                Text("RStudio")
                                    .font(.caption.bold())
                            }
                            .buttonStyle(.bordered)
                            .help("Open \(item.id) in RStudio")
                            .disabled(item.path == nil || item.path?.isEmpty == true)
                        }
                    }
                    .width(min: 115, ideal: 130)
                }
                .frame(maxWidth: .infinity, maxHeight: .infinity)
            }
        }
        .padding(24)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
    }

    private func revealInFinder(_ item: AlgoItem) {
        guard let path = item.path, !path.isEmpty else { return }
        let url = URL(fileURLWithPath: path)
        NSWorkspace.shared.activateFileViewerSelecting([url])
    }

    private func openInRStudio(_ item: AlgoItem) {
        guard let path = item.path, !path.isEmpty else { return }
        let fileURL = URL(fileURLWithPath: path)
        let rstudioURL = URL(fileURLWithPath: "/Applications/RStudio.app")
        if FileManager.default.fileExists(atPath: rstudioURL.path) {
            let cfg = NSWorkspace.OpenConfiguration()
            NSWorkspace.shared.open([fileURL], withApplicationAt: rstudioURL, configuration: cfg) { _, error in
                if let error {
                    DispatchQueue.main.async {
                        appState.lastError = "Failed to open in RStudio: \(error.localizedDescription)"
                    }
                }
            }
        } else {
            // Fall back to default app handler if RStudio is installed elsewhere or missing
            if !NSWorkspace.shared.open(fileURL) {
                appState.lastError = "RStudio not found at /Applications/RStudio.app"
            }
        }
    }
}

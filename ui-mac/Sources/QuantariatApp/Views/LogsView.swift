import SwiftUI

struct LogsView: View {
    @Bindable var appState: AppState
    @State private var filterText: String = ""

    private var filteredLogs: [String] {
        let q = filterText.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        guard !q.isEmpty else { return appState.logs }
        return appState.logs.filter { $0.lowercased().contains(q) }
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack {
                Text("Logs")
                    .font(.largeTitle.bold())
                Spacer()
                TextField("Filter logs…", text: $filterText)
                    .textFieldStyle(.roundedBorder)
                    .frame(maxWidth: 260)
                Button("Clear Logs") {
                    appState.clearLogs()
                }
                .buttonStyle(.bordered)
            }

            ScrollView {
                LazyVStack(alignment: .leading, spacing: 4) {
                    ForEach(Array(filteredLogs.enumerated()), id: \.offset) { _, line in
                        Text(line)
                            .font(.system(.caption, design: .monospaced))
                            .textSelection(.enabled)
                            .frame(maxWidth: .infinity, alignment: .leading)
                    }
                }
                .padding(10)
            }
            .background(.black.opacity(0.06), in: RoundedRectangle(cornerRadius: 8))
        }
        .padding(20)
    }
}

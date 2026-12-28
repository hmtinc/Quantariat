import SwiftUI

// Exact vector match for research/quantariat-mark.svg
struct QuantariatMarkView: View {
    var size: CGFloat = 26
    var strokeColor: Color = Color(red: 0.706, green: 0.706, blue: 0.706) // #b4b4b4

    var body: some View {
        Canvas { ctx, sz in
            let scale = min(sz.width, sz.height) / 40.0
            let lineWidth = 2.2 * scale

            // Main Q circle: cx=19, cy=19, r=12
            let circleRect = CGRect(
                x: (19 - 12) * scale,
                y: (19 - 12) * scale,
                width: 24 * scale,
                height: 24 * scale
            )
            ctx.stroke(Path(ellipseIn: circleRect), with: .color(strokeColor), lineWidth: lineWidth)

            // Diagonal Q tail: (22, 24) -> (35, 34)
            var tail = Path()
            tail.move(to: CGPoint(x: 22 * scale, y: 24 * scale))
            tail.addLine(to: CGPoint(x: 35 * scale, y: 34 * scale))
            ctx.stroke(tail, with: .color(strokeColor),
                       style: StrokeStyle(lineWidth: lineWidth, lineCap: .round))

            // Accent dot: cx=33, cy=8, r=1.8
            let dotRect = CGRect(
                x: (33 - 1.8) * scale,
                y: (8 - 1.8) * scale,
                width: 3.6 * scale,
                height: 3.6 * scale
            )
            ctx.fill(Path(ellipseIn: dotRect), with: .color(strokeColor))
        }
        .frame(width: size, height: size)
    }
}

struct LlmGateView: View {
    @Bindable var appState: AppState

    @State private var agyEnabled: Bool = true
    @State private var agyPath: String = "agy"
    @State private var claudeEnabled: Bool = false
    @State private var claudePath: String = "claude"
    @State private var llmMode: String = "single"
    @State private var primaryProvider: String = "agy"
    @State private var loadedOnce: Bool = false

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 20) {
                VStack(alignment: .leading, spacing: 4) {
                    Text("LLM Gate")
                        .font(.largeTitle.bold())
                    Text("Uses local CLI agents (Google Antigravity `agy` and Claude Code `claude`). No API keys required.")
                        .font(.callout)
                        .foregroundStyle(.secondary)
                }

                Divider()

                VStack(alignment: .leading, spacing: 14) {
                    HStack(spacing: 24) {
                        VStack(alignment: .leading, spacing: 4) {
                            Text("Decision Mode")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                            Picker("Decision Mode", selection: $llmMode) {
                                Text("Single").tag("single")
                                Text("Consensus").tag("consensus")
                                Text("Critic").tag("critic")
                            }
                            .pickerStyle(.segmented)
                            .labelsHidden()
                            .frame(width: 260)
                        }

                        VStack(alignment: .leading, spacing: 4) {
                            Text("Primary Provider")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                            Picker("Primary Provider", selection: $primaryProvider) {
                                Text("Antigravity (agy)").tag("agy")
                                Text("Claude Code (claude)").tag("claude")
                            }
                            .labelsHidden()
                            .frame(width: 200)
                        }
                    }
                }
                .padding(16)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(.quaternary.opacity(0.3), in: RoundedRectangle(cornerRadius: 12))

                CliProviderCard(
                    title: "Google Antigravity CLI",
                    commandHint: "agy",
                    isEnabled: $agyEnabled,
                    binaryPath: $agyPath,
                    found: appState.llmConfig?.agyFound ?? false,
                    resolvedPath: appState.llmConfig?.agyResolvedPath ?? ""
                )

                CliProviderCard(
                    title: "Claude Code CLI",
                    commandHint: "claude",
                    isEnabled: $claudeEnabled,
                    binaryPath: $claudePath,
                    found: appState.llmConfig?.claudeFound ?? false,
                    resolvedPath: appState.llmConfig?.claudeResolvedPath ?? ""
                )

                HStack {
                    Button("Save Settings") {
                        appState.saveLlmConfig(
                            agyEnabled: agyEnabled,
                            agyPath: agyPath,
                            claudeEnabled: claudeEnabled,
                            claudePath: claudePath,
                            llmMode: llmMode,
                            primaryProvider: primaryProvider
                        )
                    }
                    .buttonStyle(.borderedProminent)

                    Button("Run LLM Check Now") {
                        appState.triggerJob("llm-gate")
                    }
                    .buttonStyle(.bordered)

                    Button("Reload from Daemon") {
                        appState.refreshAll()
                        syncFromState()
                    }
                    .buttonStyle(.bordered)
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
        .onChange(of: appState.llmConfig) { _, _ in
            syncFromState()
        }
    }

    private func syncFromState() {
        guard let cfg = appState.llmConfig else { return }
        agyEnabled = cfg.agyEnabled
        agyPath = cfg.agyPath
        claudeEnabled = cfg.claudeEnabled
        claudePath = cfg.claudePath
        llmMode = cfg.llmMode
        primaryProvider = cfg.primaryProvider
    }
}

private struct CliProviderCard: View {
    let title: String
    let commandHint: String
    @Binding var isEnabled: Bool
    @Binding var binaryPath: String
    let found: Bool
    let resolvedPath: String

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack {
                VStack(alignment: .leading, spacing: 2) {
                    Text(title)
                        .font(.headline)
                    Text(found ? "Found: \(resolvedPath)" : "Binary not found")
                        .font(.caption.monospaced())
                        .foregroundStyle(found ? .green : .orange)
                }
                Spacer()
                Toggle("Enabled", isOn: $isEnabled)
                    .toggleStyle(.switch)
                    .labelsHidden()
            }

            HStack(spacing: 10) {
                Text("Binary Path")
                    .font(.subheadline)
                    .foregroundStyle(.secondary)
                    .frame(width: 90, alignment: .leading)
                TextField(commandHint, text: $binaryPath)
                    .textFieldStyle(.roundedBorder)
                    .font(.system(.body, design: .monospaced))
            }
        }
        .padding(16)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 12))
    }
}

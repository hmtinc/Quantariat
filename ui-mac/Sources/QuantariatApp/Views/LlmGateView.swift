import SwiftUI

// Exact vector match for research/quantariat-mark.svg
struct QuantariatMarkView: View {
    var size: CGFloat = 26
    var strokeColor: Color = Color(red: 0.706, green: 0.706, blue: 0.706) // #b4b4b4

    var body: some View {
        Canvas { ctx, sz in
            let scale = min(sz.width, sz.height) / 40.0
            let lineWidth = 2.2 * scale

            let circleRect = CGRect(
                x: (19 - 12) * scale,
                y: (19 - 12) * scale,
                width: 24 * scale,
                height: 24 * scale
            )
            ctx.stroke(Path(ellipseIn: circleRect), with: .color(strokeColor), lineWidth: lineWidth)

            var tail = Path()
            tail.move(to: CGPoint(x: 22 * scale, y: 24 * scale))
            tail.addLine(to: CGPoint(x: 35 * scale, y: 34 * scale))
            ctx.stroke(tail, with: .color(strokeColor),
                       style: StrokeStyle(lineWidth: lineWidth, lineCap: .round))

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

private struct AgyModelOption: Identifiable {
    let id: String
    let label: String
}

private let kAgyModelOptions: [AgyModelOption] = [
    .init(id: "gemini-helium-medium", label: "Gemini Helium (Medium)"),
    .init(id: "gemini-4-hydrogen-medium", label: "Gemini Hydrogen (Medium)"),
    .init(id: "gemini-4-neon-medium", label: "Gemini Neon (Medium)"),
    .init(id: "claude-opus-5-5-medium", label: "Claude Opus 5.5 (Medium)"),
    .init(id: "claude-sonnet-5-5-medium", label: "Claude Sonnet 5.5 (Medium)")
]

private let kClaudeModelOptions: [AgyModelOption] = [
    .init(id: "opus", label: "Claude Opus (Latest)"),
    .init(id: "sonnet", label: "Claude Sonnet (Latest)"),
    .init(id: "haiku", label: "Claude Haiku (Latest)"),
    .init(id: "fable", label: "Claude Fable (if supported)")
]

struct LlmGateView: View {
    @Bindable var appState: AppState

    @State private var agyEnabled: Bool = true
    @State private var agyPath: String = "agy"
    @State private var selectedAgyModels: Set<String> = ["gemini-helium-medium"]
    @State private var claudeEnabled: Bool = false
    @State private var claudePath: String = "claude"
    @State private var selectedClaudeModels: Set<String> = ["sonnet"]
    @State private var lmstudioEnabled: Bool = false
    @State private var lmstudioEndpoint: String = "http://127.0.0.1:1234"
    @State private var selectedLmStudioModels: Set<String> = []
    @State private var llmMode: String = "single"
    @State private var primaryProvider: String = "agy"
    @State private var traderModel: String = "agy:gemini-helium-medium"
    @State private var reducedLlmOffHours: Bool = false
    @State private var loadedOnce: Bool = false

    /// All known LM Studio models: discovered models plus any previously selected IDs.
    private var lmStudioDisplayModels: [LmStudioModelInfo] {
        var result: [LmStudioModelInfo] = appState.lmStudioDiscovery?.models ?? []
        let knownIds = Set(result.map(\.id))
        for savedId in selectedLmStudioModels.sorted() where !knownIds.contains(savedId) {
            result.append(LmStudioModelInfo(id: savedId, displayName: savedId, loaded: false, quantization: ""))
        }
        return result
    }

    /// Unified pool of all enabled models across Antigravity, Claude Code, and LM Studio.
    private var activeModelOptions: [AgyModelOption] {
        var list: [AgyModelOption] = []
        if agyEnabled {
            for opt in kAgyModelOptions where selectedAgyModels.contains(opt.id) {
                list.append(.init(id: "agy:\(opt.id)", label: "Antigravity — \(opt.label)"))
            }
        }
        if claudeEnabled {
            for opt in kClaudeModelOptions where selectedClaudeModels.contains(opt.id) {
                list.append(.init(id: "claude:\(opt.id)", label: "Claude — \(opt.label)"))
            }
        }
        if lmstudioEnabled {
            for m in lmStudioDisplayModels where selectedLmStudioModels.contains(m.id) {
                list.append(.init(id: "lmstudio:\(m.id)", label: "LM Studio — \(m.displayName)"))
            }
        }
        return list
    }

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 20) {
                VStack(alignment: .leading, spacing: 4) {
                    Text("LLM Gate")
                        .font(.largeTitle.bold())
                    Text("Mix and match models across Antigravity CLI (`agy`), Claude Code CLI (`claude`), and local LM Studio. All enabled models join one shared pool for Single, Consensus, or Critic evaluation.")
                        .font(.callout)
                        .foregroundStyle(.secondary)
                }

                Divider()

                // Yellow personal quota warning banner
                HStack(alignment: .top, spacing: 12) {
                    Image(systemName: "exclamationmark.triangle.fill")
                        .font(.title3)
                        .foregroundStyle(.yellow)
                        .padding(.top, 1)
                    VStack(alignment: .leading, spacing: 4) {
                        Text("Cloud Quota vs. Local Models")
                            .font(.subheadline.bold())
                        Text("Enabling Antigravity (`agy`) or Claude Code (`claude`) uses your personal quota on those AI plans. Tiered R algorithms and local LM Studio models run completely locally at zero cloud quota cost.")
                            .font(.caption)
                            .foregroundStyle(.primary.opacity(0.88))
                    }
                    Spacer()
                }
                .padding(14)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(Color.yellow.opacity(0.14), in: RoundedRectangle(cornerRadius: 10))
                .overlay(
                    RoundedRectangle(cornerRadius: 10)
                        .stroke(Color.yellow.opacity(0.4), lineWidth: 1)
                )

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
                            Text("Trader Model (\(activeModelOptions.count) total active)")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                            Picker("Trader Model", selection: $traderModel) {
                                ForEach(activeModelOptions) { opt in
                                    Text(opt.label).tag(opt.id)
                                }
                            }
                            .labelsHidden()
                            .frame(width: 300)
                            .disabled(activeModelOptions.isEmpty || llmMode == "consensus")
                            .help("Choose which enabled model acts as TRADER in Single / Critic modes")
                        }
                    }

                    Divider()

                    HStack(alignment: .top, spacing: 12) {
                        Toggle(isOn: $reducedLlmOffHours) {
                            VStack(alignment: .leading, spacing: 2) {
                                Text("Reduced LLM gates in off hours")
                                    .font(.subheadline.weight(.medium))
                                Text("Outside regular 09:30–16:00 ET hours, only calls the selected TRADER model (single mode) and skips closed-exchange tickers to save quota.")
                                    .font(.caption)
                                    .foregroundStyle(.secondary)
                            }
                        }
                        Spacer()
                        if let hours = appState.status?.marketHours, !hours.isEmpty {
                            let isOff = !hours.contains(where: { $0.isRegular })
                            Text(isOff ? "OFF-HOURS NOW" : "REGULAR HOURS")
                                .font(.caption2.bold())
                                .padding(.horizontal, 8)
                                .padding(.vertical, 4)
                                .background((isOff ? Color.orange : Color.green).opacity(0.18), in: Capsule())
                                .foregroundStyle(isOff ? .orange : .green)
                        }
                    }
                }
                .padding(16)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(.quaternary.opacity(0.3), in: RoundedRectangle(cornerRadius: 12))

                // Light-blue Decision Mode explanation banner
                HStack(alignment: .top, spacing: 12) {
                    Image(systemName: "info.circle.fill")
                        .font(.title3)
                        .foregroundStyle(.blue)
                        .padding(.top, 1)
                    VStack(alignment: .leading, spacing: 4) {
                        Text("How Multi-Provider Decision Modes Work")
                            .font(.subheadline.bold())
                        Text("**Single:** Only the selected TRADER model reviews the shortlist (1 call).")
                            .font(.caption)
                            .foregroundStyle(.primary.opacity(0.86))
                        Text("**Consensus:** Every enabled model across all active providers votes independently; a trade passes only if all approve.")
                            .font(.caption)
                            .foregroundStyle(.primary.opacity(0.86))
                        Text("**Critic:** The selected TRADER model proposes trades, and **all other enabled models across all active providers** act as skeptical critics — if any critic vetoes (or fails), the trade is blocked.")
                            .font(.caption)
                            .foregroundStyle(.primary.opacity(0.86))
                    }
                    Spacer()
                }
                .padding(14)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(Color.blue.opacity(0.14), in: RoundedRectangle(cornerRadius: 10))
                .overlay(
                    RoundedRectangle(cornerRadius: 10)
                        .stroke(Color.blue.opacity(0.35), lineWidth: 1)
                )

                // Antigravity CLI card with toggleable models
                VStack(alignment: .leading, spacing: 12) {
                    HStack {
                        VStack(alignment: .leading, spacing: 2) {
                            Text("Google Antigravity CLI")
                                .font(.headline)
                            let found = appState.llmConfig?.agyFound ?? false
                            let resolved = appState.llmConfig?.agyResolvedPath ?? ""
                            Text(found ? "Found: \(resolved)" : "Binary not found")
                                .font(.caption.monospaced())
                                .foregroundStyle(found ? .green : .orange)
                        }
                        Spacer()
                        Toggle("Enabled", isOn: Binding(
                            get: { agyEnabled },
                            set: { on in
                                agyEnabled = on
                                ensureValidTraderModel()
                            }
                        ))
                        .toggleStyle(.switch)
                        .labelsHidden()
                    }

                    HStack(spacing: 10) {
                        Text("Binary Path")
                            .font(.subheadline)
                            .foregroundStyle(.secondary)
                            .frame(width: 90, alignment: .leading)
                        TextField("agy", text: $agyPath)
                            .textFieldStyle(.roundedBorder)
                            .font(.system(.body, design: .monospaced))
                    }

                    Divider()

                    VStack(alignment: .leading, spacing: 8) {
                        HStack {
                            Text("Enabled Models")
                                .font(.subheadline.bold())
                            Spacer()
                            Text("\(selectedAgyModels.count) selected")
                                .font(.caption.monospacedDigit())
                                .foregroundStyle(.secondary)
                        }

                        ForEach(kAgyModelOptions) { option in
                            let role = roleBadge(for: "agy:\(option.id)")
                            Toggle(isOn: Binding(
                                get: { selectedAgyModels.contains(option.id) },
                                set: { enabled in
                                    if enabled {
                                        selectedAgyModels.insert(option.id)
                                    } else {
                                        selectedAgyModels.remove(option.id)
                                    }
                                    ensureValidTraderModel()
                                }
                            )) {
                                HStack(spacing: 8) {
                                    Text(option.label)
                                        .font(.body)
                                    if let role {
                                        Text(role.text)
                                            .font(.caption2.bold())
                                            .foregroundStyle(role.color)
                                            .padding(.horizontal, 7)
                                            .padding(.vertical, 2)
                                            .background(role.color.opacity(0.15), in: Capsule())
                                    }
                                    Spacer()
                                    Text(option.id)
                                        .font(.caption.monospaced())
                                        .foregroundStyle(.secondary)
                                }
                            }
                            .toggleStyle(.switch)
                            .disabled(!agyEnabled)
                        }
                    }
                    .opacity(agyEnabled ? 1.0 : 0.5)
                }
                .padding(16)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 12))

                // Standalone Claude Code CLI card
                VStack(alignment: .leading, spacing: 12) {
                    HStack {
                        VStack(alignment: .leading, spacing: 2) {
                            Text("Claude Code CLI")
                                .font(.headline)
                            let found = appState.llmConfig?.claudeFound ?? false
                            let resolved = appState.llmConfig?.claudeResolvedPath ?? ""
                            Text(found ? "Found: \(resolved)" : "Binary not found")
                                .font(.caption.monospaced())
                                .foregroundStyle(found ? .green : .orange)
                        }
                        Spacer()
                        Toggle("Enabled", isOn: Binding(
                            get: { claudeEnabled },
                            set: { on in
                                claudeEnabled = on
                                ensureValidTraderModel()
                            }
                        ))
                        .toggleStyle(.switch)
                        .labelsHidden()
                    }

                    HStack(spacing: 10) {
                        Text("Binary Path")
                            .font(.subheadline)
                            .foregroundStyle(.secondary)
                            .frame(width: 90, alignment: .leading)
                        TextField("claude", text: $claudePath)
                            .textFieldStyle(.roundedBorder)
                            .font(.system(.body, design: .monospaced))
                    }

                    Divider()

                    VStack(alignment: .leading, spacing: 8) {
                        HStack {
                            Text("Enabled Models")
                                .font(.subheadline.bold())
                            Spacer()
                            Text("\(selectedClaudeModels.count) selected")
                                .font(.caption.monospacedDigit())
                                .foregroundStyle(.secondary)
                        }

                        ForEach(kClaudeModelOptions) { option in
                            let role = roleBadge(for: "claude:\(option.id)")
                            Toggle(isOn: Binding(
                                get: { selectedClaudeModels.contains(option.id) },
                                set: { enabled in
                                    if enabled {
                                        selectedClaudeModels.insert(option.id)
                                    } else {
                                        selectedClaudeModels.remove(option.id)
                                    }
                                    ensureValidTraderModel()
                                }
                            )) {
                                HStack(spacing: 8) {
                                    Text(option.label)
                                        .font(.body)
                                    if let role {
                                        Text(role.text)
                                            .font(.caption2.bold())
                                            .foregroundStyle(role.color)
                                            .padding(.horizontal, 7)
                                            .padding(.vertical, 2)
                                            .background(role.color.opacity(0.15), in: Capsule())
                                    }
                                    Spacer()
                                    Text(option.id)
                                        .font(.caption.monospaced())
                                        .foregroundStyle(.secondary)
                                }
                            }
                            .toggleStyle(.switch)
                            .disabled(!claudeEnabled)
                        }
                    }
                    .opacity(claudeEnabled ? 1.0 : 0.5)
                }
                .padding(16)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 12))

                // Local LM Studio card
                VStack(alignment: .leading, spacing: 12) {
                    HStack {
                        VStack(alignment: .leading, spacing: 2) {
                            HStack(spacing: 8) {
                                Text("LM Studio (Local Server)")
                                    .font(.headline)
                                Text("LOCAL · ZERO QUOTA · AUTO-UNLOAD")
                                    .font(.caption2.bold())
                                    .foregroundStyle(.green)
                                    .padding(.horizontal, 7)
                                    .padding(.vertical, 2)
                                    .background(Color.green.opacity(0.15), in: Capsule())
                            }
                            if let disc = appState.lmStudioDiscovery {
                                if disc.serverReachable {
                                    Text("Server online at \(disc.endpoint) · \(disc.models.count) LLM model(s)")
                                        .font(.caption.monospaced())
                                        .foregroundStyle(.green)
                                } else if !disc.models.isEmpty {
                                    Text("Server offline — \(disc.models.count) downloaded model(s) found via lms CLI (start Local Server before running)")
                                        .font(.caption)
                                        .foregroundStyle(.orange)
                                } else {
                                    Text(disc.error.isEmpty ? "Server offline" : disc.error)
                                        .font(.caption)
                                        .foregroundStyle(.orange)
                                }
                            } else {
                                Text("Click Scan Models to inspect your local LM Studio instance")
                                    .font(.caption)
                                    .foregroundStyle(.secondary)
                            }
                        }
                        Spacer()
                        Toggle("Enabled", isOn: Binding(
                            get: { lmstudioEnabled },
                            set: { on in
                                lmstudioEnabled = on
                                if on && selectedLmStudioModels.isEmpty,
                                   let first = lmStudioDisplayModels.first {
                                    selectedLmStudioModels.insert(first.id)
                                }
                                ensureValidTraderModel()
                            }
                        ))
                        .toggleStyle(.switch)
                        .labelsHidden()
                    }

                    HStack(spacing: 10) {
                        Text("Server URL")
                            .font(.subheadline)
                            .foregroundStyle(.secondary)
                            .frame(width: 90, alignment: .leading)
                        TextField("http://127.0.0.1:1234", text: $lmstudioEndpoint)
                            .textFieldStyle(.roundedBorder)
                            .font(.system(.body, design: .monospaced))
                        if appState.lmStudioDiscovery?.serverReachable == true {
                            Button {
                                appState.stopLmStudioServer(endpoint: lmstudioEndpoint)
                            } label: {
                                HStack(spacing: 5) {
                                    if appState.isTogglingLmStudioServer {
                                        ProgressView().controlSize(.small)
                                    }
                                    Text(appState.isTogglingLmStudioServer ? "Stopping…" : "Stop Server")
                                }
                            }
                            .buttonStyle(.bordered)
                            .disabled(appState.isTogglingLmStudioServer)
                        } else {
                            Button {
                                appState.startLmStudioServer(endpoint: lmstudioEndpoint)
                            } label: {
                                HStack(spacing: 5) {
                                    if appState.isTogglingLmStudioServer {
                                        ProgressView().controlSize(.small)
                                    }
                                    Text(appState.isTogglingLmStudioServer ? "Starting…" : "Start Server")
                                }
                            }
                            .buttonStyle(.borderedProminent)
                            .disabled(appState.isTogglingLmStudioServer)
                        }
                        Button {
                            appState.scanLmStudioModels(endpoint: lmstudioEndpoint)
                        } label: {
                            HStack(spacing: 5) {
                                if appState.isScanningLmStudio {
                                    ProgressView()
                                        .controlSize(.small)
                                }
                                Text(appState.isScanningLmStudio ? "Scanning…" : "Scan Models")
                            }
                        }
                        .buttonStyle(.bordered)
                        .disabled(appState.isScanningLmStudio || appState.isTogglingLmStudioServer)
                    }

                    Divider()

                    VStack(alignment: .leading, spacing: 8) {
                        HStack {
                            Text("Local Models")
                                .font(.subheadline.bold())
                            Spacer()
                            Text("\(selectedLmStudioModels.count) selected")
                                .font(.caption.monospacedDigit())
                                .foregroundStyle(.secondary)
                        }

                        if lmStudioDisplayModels.isEmpty {
                            Text("No local LLM models detected yet. Download an LLM in LM Studio and click Scan Models.")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                                .padding(.vertical, 4)
                        } else {
                            ForEach(lmStudioDisplayModels) { model in
                                let role = roleBadge(for: "lmstudio:\(model.id)")
                                Toggle(isOn: Binding(
                                    get: { selectedLmStudioModels.contains(model.id) },
                                    set: { enabled in
                                        if enabled {
                                            selectedLmStudioModels.insert(model.id)
                                        } else {
                                            selectedLmStudioModels.remove(model.id)
                                        }
                                        ensureValidTraderModel()
                                    }
                                )) {
                                    HStack(spacing: 8) {
                                        Text(model.displayName)
                                            .font(.body)
                                        if let role {
                                            Text(role.text)
                                                .font(.caption2.bold())
                                                .foregroundStyle(role.color)
                                                .padding(.horizontal, 7)
                                                .padding(.vertical, 2)
                                                .background(role.color.opacity(0.15), in: Capsule())
                                        }
                                        if model.loaded {
                                            Text("LOADED")
                                                .font(.caption2.bold())
                                                .foregroundStyle(.teal)
                                                .padding(.horizontal, 6)
                                                .padding(.vertical, 2)
                                                .background(Color.teal.opacity(0.14), in: Capsule())
                                        }
                                        if !model.quantization.isEmpty {
                                            Text(model.quantization)
                                                .font(.caption2.monospaced())
                                                .foregroundStyle(.secondary)
                                        }
                                        Spacer()
                                        Text(model.id)
                                            .font(.caption.monospaced())
                                            .foregroundStyle(.secondary)
                                    }
                                }
                                .toggleStyle(.switch)
                                .disabled(!lmstudioEnabled)
                            }
                        }
                    }
                    .opacity(lmstudioEnabled ? 1.0 : 0.5)
                }
                .padding(16)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 12))

                HStack {
                    Button("Save Settings") {
                        let orderedModels = kAgyModelOptions
                            .map(\.id)
                            .filter { selectedAgyModels.contains($0) }
                        let orderedClaudeModels = kClaudeModelOptions
                            .map(\.id)
                            .filter { selectedClaudeModels.contains($0) }
                        let orderedLmModels = lmStudioDisplayModels
                            .map(\.id)
                            .filter { selectedLmStudioModels.contains($0) }
                        let inferredPrimary: String = {
                            if traderModel.hasPrefix("agy:") && agyEnabled { return "agy" }
                            if traderModel.hasPrefix("claude:") && claudeEnabled { return "claude" }
                            if traderModel.hasPrefix("lmstudio:") && lmstudioEnabled { return "lmstudio" }
                            if agyEnabled { return "agy" }
                            if claudeEnabled { return "claude" }
                            if lmstudioEnabled { return "lmstudio" }
                            return primaryProvider
                        }()
                        appState.saveLlmConfig(
                            agyEnabled: agyEnabled,
                            agyPath: agyPath,
                            agyModels: orderedModels,
                            claudeEnabled: claudeEnabled,
                            claudePath: claudePath,
                            claudeModels: orderedClaudeModels,
                            lmstudioEnabled: lmstudioEnabled,
                            lmstudioEndpoint: lmstudioEndpoint,
                            lmstudioModels: orderedLmModels,
                            llmMode: llmMode,
                            primaryProvider: inferredPrimary,
                            traderModel: traderModel,
                            reducedLlmOffHours: reducedLlmOffHours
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
                        appState.scanLmStudioModels(endpoint: lmstudioEndpoint)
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
            appState.scanLmStudioModels(endpoint: lmstudioEndpoint)
        }
        .onChange(of: appState.llmConfig) { _, _ in
            syncFromState()
        }
        .onChange(of: appState.lmStudioDiscovery) { _, _ in
            ensureValidTraderModel()
        }
    }

    private func roleBadge(for qualifiedModelId: String) -> (text: String, color: Color)? {
        let ordered = activeModelOptions.map(\.id)
        guard ordered.contains(qualifiedModelId) else { return nil }
        let effectiveTrader = ordered.contains(traderModel) ? traderModel : ordered.first
        switch llmMode {
        case "single":
            return qualifiedModelId == effectiveTrader ? ("TRADER", .green) : ("UNUSED", .secondary)
        case "consensus":
            return ("VOTER", .blue)
        case "critic":
            return qualifiedModelId == effectiveTrader ? ("TRADER", .green) : ("CRITIC", .orange)
        default:
            return nil
        }
    }

    private func ensureValidTraderModel() {
        let valid = activeModelOptions.map(\.id)
        if valid.contains(traderModel) { return }
        // Support migrating legacy unqualified model IDs (e.g. "gemini-helium-medium" -> "agy:gemini-helium-medium")
        if let match = valid.first(where: { $0.hasSuffix(":\(traderModel)") }) {
            traderModel = match
            return
        }
        if let first = valid.first {
            traderModel = first
        }
    }

    private func syncFromState() {
        guard let cfg = appState.llmConfig else { return }
        agyEnabled = cfg.agyEnabled
        agyPath = cfg.agyPath
        if let models = cfg.agyModels, !models.isEmpty {
            selectedAgyModels = Set(models)
        } else {
            selectedAgyModels = ["gemini-helium-medium"]
        }
        claudeEnabled = cfg.claudeEnabled
        claudePath = cfg.claudePath
        if let cModels = cfg.claudeModels, !cModels.isEmpty {
            selectedClaudeModels = Set(cModels)
        } else {
            selectedClaudeModels = ["sonnet"]
        }
        lmstudioEnabled = cfg.lmstudioEnabled ?? false
        if let ep = cfg.lmstudioEndpoint, !ep.isEmpty {
            lmstudioEndpoint = ep
        }
        selectedLmStudioModels = Set(cfg.lmstudioModels ?? [])
        llmMode = cfg.llmMode
        primaryProvider = cfg.primaryProvider
        if let tm = cfg.traderModel, !tm.isEmpty {
            traderModel = tm
        }
        reducedLlmOffHours = cfg.reducedLlmOffHours ?? false
        ensureValidTraderModel()
    }
}

import Foundation
import Observation

public enum SidebarTab: String, CaseIterable, Identifiable {
    case overview = "Overview"
    case universe = "Universe"
    case jobs = "Jobs & Tasks"
    case algos = "Algorithms (R)"
    case llmGate = "LLM Gate"
    case brokerRisk = "Broker & Risk"
    case publish = "Publish"
    case logs = "Logs"

    public var id: String { rawValue }

    public var systemImage: String {
        switch self {
        case .overview: return "gauge.with.dots.needle.bottom.50percent"
        case .universe: return "list.bullet.rectangle"
        case .jobs: return "clock.arrow.2.circlepath"
        case .algos: return "function"
        case .llmGate: return "terminal.fill"
        case .brokerRisk: return "shield.checkered"
        case .publish: return "globe"
        case .logs: return "doc.text.magnifyingglass"
        }
    }
}

@MainActor
@Observable
public final class AppState {
    public var selectedTab: SidebarTab = .overview
    public var isConnected: Bool = false
    public var lastError: String?
    public var status: DaemonStatus?
    public var jobs: [JobItem] = []
    public var algos: [AlgoItem] = []
    public var shortlist: [ShortlistItem] = []
    public var ledger: LedgerSnapshot?
    public var universe: [UniverseItem] = []
    public var llmConfig: LlmConfigSnapshot?
    public var riskConfig: RiskConfigSnapshot?
    public var publishConfig: PublishConfigSnapshot?
    public var secretsStatus: SecretsStatusResponse?
    public var logs: [String] = []
    public var feedbackMessage: String?

    private let client: DaemonClient

    public init(client: DaemonClient = DaemonClient()) {
        self.client = client
    }

    public func refreshAll() {
        do {
            status = try client.fetchStatus()
            jobs = try client.fetchJobs()
            algos = try client.fetchAlgos()
            shortlist = try client.fetchShortlist()
            ledger = try client.fetchLedger()
            universe = try client.fetchUniverse()
            llmConfig = try client.fetchConfig()
            riskConfig = try client.fetchRiskConfig()
            publishConfig = try client.fetchPublishConfig()
            secretsStatus = try client.fetchSecretsStatus()
            logs = try client.fetchLogs()
            isConnected = true
            lastError = nil
        } catch {
            isConnected = false
            lastError = error.localizedDescription
        }
    }

    public func togglePause() {
        guard let current = status else { return }
        do {
            _ = try client.setPaused(!current.paused)
            refreshAll()
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func triggerJob(_ jobId: String) {
        do {
            _ = try client.runJob(id: jobId)
            feedbackMessage = "Triggered \(jobId)"
            refreshAll()
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func killJob(pid: Int) {
        do {
            _ = try client.killJob(pid: pid)
            feedbackMessage = "Sent SIGTERM to PID \(pid)"
            refreshAll()
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func fetchJobLog(pid: Int) -> String {
        do {
            return try client.fetchJobLog(pid: pid).output
        } catch {
            return "Unable to load log for PID \(pid): \(error.localizedDescription)"
        }
    }

    public func clearFinishedJobs() {
        do {
            _ = try client.clearFinishedJobs()
            feedbackMessage = "Cleared finished jobs"
            refreshAll()
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func clearLogs() {
        do {
            _ = try client.clearLogs()
            logs = []
            feedbackMessage = "Cleared logs"
            lastError = nil
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func saveSecret(key: String, value: String) {
        let trimmed = value.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else {
            lastError = "Secret value cannot be empty"
            return
        }
        do {
            let res = try client.saveSecret(key: key, value: trimmed)
            feedbackMessage = res.ok ? "Saved \(key) to Keychain" : "Failed to save \(key)"
            secretsStatus = try client.fetchSecretsStatus()
            lastError = nil
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func saveLlmConfig(agyEnabled: Bool,
                              agyPath: String,
                              claudeEnabled: Bool,
                              claudePath: String,
                              llmMode: String,
                              primaryProvider: String) {
        do {
            let req = LlmConfigUpdateRequest(
                agyEnabled: agyEnabled,
                agyPath: agyPath.trimmingCharacters(in: .whitespacesAndNewlines),
                claudeEnabled: claudeEnabled,
                claudePath: claudePath.trimmingCharacters(in: .whitespacesAndNewlines),
                llmMode: llmMode,
                primaryProvider: primaryProvider
            )
            llmConfig = try client.saveLlmConfig(req)
            status = try client.fetchStatus()
            feedbackMessage = "Saved LLM CLI settings"
            lastError = nil
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func saveRiskConfig(_ req: RiskConfigSnapshot) {
        do {
            riskConfig = try client.saveRiskConfig(req)
            status = try client.fetchStatus()
            feedbackMessage = "Saved risk guardrails"
            lastError = nil
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func savePublishConfig(_ req: PublishConfigSnapshot) {
        do {
            publishConfig = try client.savePublishConfig(req)
            feedbackMessage = "Saved Git publish target"
            lastError = nil
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func addTickers(_ tickers: String, tier: String) {
        let trimmed = tickers.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty else { return }
        do {
            _ = try client.addTickers(trimmed, tier: tier)
            feedbackMessage = "Added ticker(s) to \(tier) tier"
            refreshAll()
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func removeTicker(_ ticker: String) {
        do {
            _ = try client.removeTicker(ticker)
            feedbackMessage = "Removed \(ticker) from active universe"
            refreshAll()
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func refreshUniverse() {
        do {
            _ = try client.refreshUniverse()
            feedbackMessage = "Refreshed baseline universe"
            refreshAll()
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func importUniverseCsv(_ csvText: String, mode: String) {
        do {
            _ = try client.importUniverseCsv(csvText, mode: mode)
            feedbackMessage = "Imported CSV tickers (\(mode))"
            refreshAll()
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func applyUniversePreset(_ preset: String) {
        do {
            _ = try client.applyUniversePreset(preset)
            feedbackMessage = preset == "full"
                ? "Loaded Full Default universe (NASDAQ/NYSE/TSX)"
                : "Loaded Limited Default universe"
            refreshAll()
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func adjustPaperCash(delta: Double) {
        do {
            _ = try client.adjustPaperCash(delta: delta)
            feedbackMessage = delta >= 0
                ? String(format: "Deposited $%.2f paper cash", delta)
                : String(format: "Withdrew $%.2f paper cash", abs(delta))
            refreshAll()
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func resetPaperAccount(startingCash: Double) {
        do {
            _ = try client.resetPaperAccount(startingCash: startingCash)
            feedbackMessage = String(format: "Reset paper account to $%.2f", startingCash)
            refreshAll()
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func updateAlgo(id: String, enabled: Bool, weight: Double) {
        do {
            _ = try client.updateAlgo(id: id, enabled: enabled, weight: weight)
            algos = try client.fetchAlgos()
            feedbackMessage = "Updated \(id)"
            lastError = nil
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func secretStateLabel(for key: String) -> String {
        secretsStatus?.keys[key] ?? "missing"
    }
}

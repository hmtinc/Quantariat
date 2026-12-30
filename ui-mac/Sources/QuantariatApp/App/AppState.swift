import Foundation
import Observation

public enum SidebarSection: String, CaseIterable, Identifiable {
    case dashboard = "Dashboard"
    case marketData = "Market Data"
    case strategy = "Strategy & Decisions"
    case execution = "Execution & Output"
    case system = "System"

    public var id: String { rawValue }

    public var tabs: [SidebarTab] {
        switch self {
        case .dashboard: return [.overview, .jobs]
        case .marketData: return [.universe, .news, .options]
        case .strategy: return [.algos, .backtest, .llmGate]
        case .execution: return [.brokerRisk, .publish]
        case .system: return [.schedule, .logs]
        }
    }
}

public enum SidebarTab: String, CaseIterable, Identifiable {
    case overview = "Overview"
    case jobs = "Jobs & Tasks"
    case universe = "Universe"
    case news = "News"
    case options = "Options"
    case algos = "Algorithms (R)"
    case backtest = "Backtest"
    case llmGate = "LLM Gate"
    case brokerRisk = "Broker & Risk"
    case publish = "Publish"
    case schedule = "Schedule"
    case logs = "Logs"

    public var id: String { rawValue }

    public var systemImage: String {
        switch self {
        case .overview: return "gauge.with.dots.needle.bottom.50percent"
        case .jobs: return "clock.arrow.2.circlepath"
        case .universe: return "list.bullet.rectangle"
        case .news: return "newspaper"
        case .options: return "chart.bar.xaxis"
        case .algos: return "function"
        case .backtest: return "chart.xyaxis.line"
        case .llmGate: return "terminal.fill"
        case .brokerRisk: return "shield.checkered"
        case .publish: return "globe"
        case .schedule: return "calendar.badge.clock"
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
    public var lmStudioDiscovery: LmStudioModelsResponse?
    public var isScanningLmStudio: Bool = false
    public var isTogglingLmStudioServer: Bool = false
    public var riskConfig: RiskConfigSnapshot?
    public var publishConfig: PublishConfigSnapshot?
    public var newsConfig: NewsConfigSnapshot?
    public var newsHeadlines: [NewsHeadlineItem] = []
    public var optionsConfig: OptionsConfigSnapshot?
    public var optionsSnapshots: [OptionsSnapshotItem] = []
    public var scheduleConfig: ScheduleConfigSnapshot?
    public var latestBacktest: BacktestLatestResponse?
    public var isStartingBacktest: Bool = false
    public var secretsStatus: SecretsStatusResponse?
    public var logs: [String] = []
    public var feedbackMessage: String?

    public var isRefreshing: Bool = false
    private var pendingRefresh: Bool = false
    private var isRefreshingJobs: Bool = false
    private let client: DaemonClient

    public init(client: DaemonClient = DaemonClient()) {
        self.client = client
    }

    public func refreshJobs() {
        guard !isRefreshingJobs else { return }
        isRefreshingJobs = true
        let c = client
        Task.detached(priority: .userInitiated) { [weak self] in
            let jb = try? c.fetchJobs()
            await MainActor.run {
                guard let self else { return }
                if let jb {
                    self.jobs = jb
                    self.isConnected = true
                }
                self.isRefreshingJobs = false
            }
        }
    }

    public func refreshAll() {
        if isRefreshing {
            pendingRefresh = true
            return
        }
        isRefreshing = true
        pendingRefresh = false
        let c = client
        Task.detached(priority: .userInitiated) { [weak self] in
            do {
                // /status is the authoritative connectivity heartbeat.
                let st = try c.fetchStatus()
                let jb = try? c.fetchJobs()
                let al = try? c.fetchAlgos()
                let sl = try? c.fetchShortlist()
                let lg = try? c.fetchLedger()
                let un = try? c.fetchUniverse()
                let cfgBundle = try? c.fetchConfigBundle()
                let nc = try? c.fetchNewsConfig()
                let nh = try? c.fetchNews()
                let oc = try? c.fetchOptionsConfig()
                let os = try? c.fetchOptions()
                let sc = try? c.fetchScheduleConfig()
                let ss = try? c.fetchSecretsStatus()
                let lo = try? c.fetchLogs()
                await MainActor.run {
                    guard let self else { return }
                    self.status = st
                    if let jb { self.jobs = jb }
                    if let al { self.algos = al }
                    if let sl { self.shortlist = sl }
                    if let lg { self.ledger = lg }
                    if let un { self.universe = un }
                    if let (lc, rc, pc) = cfgBundle {
                        self.llmConfig = lc
                        self.riskConfig = rc
                        self.publishConfig = pc
                    }
                    if let nc { self.newsConfig = nc }
                    if let nh { self.newsHeadlines = nh }
                    if let oc { self.optionsConfig = oc }
                    if let os { self.optionsSnapshots = os }
                    if let sc { self.scheduleConfig = sc }
                    if let ss { self.secretsStatus = ss }
                    if let lo { self.logs = lo }
                    self.isConnected = true
                    self.lastError = nil
                    self.isRefreshing = false
                    if self.pendingRefresh {
                        self.pendingRefresh = false
                        self.refreshAll()
                    }
                }
            } catch {
                await MainActor.run {
                    guard let self else { return }
                    self.isConnected = false
                    self.lastError = error.localizedDescription
                    self.isRefreshing = false
                    self.pendingRefresh = false
                }
            }
        }
    }

    public func togglePause() {
        guard let current = status else { return }
        let targetPaused = !current.paused
        let c = client
        Task.detached(priority: .userInitiated) { [weak self] in
            do {
                _ = try c.setPaused(targetPaused)
                await MainActor.run { self?.refreshAll() }
            } catch {
                await MainActor.run { self?.lastError = error.localizedDescription }
            }
        }
    }

    public func triggerJob(_ jobId: String) {
        let c = client
        Task.detached(priority: .userInitiated) { [weak self] in
            do {
                _ = try c.runJob(id: jobId)
                let jb = try? c.fetchJobs()
                await MainActor.run {
                    guard let self else { return }
                    if let jb { self.jobs = jb }
                    self.feedbackMessage = "Triggered \(jobId)"
                    self.refreshAll()
                }
            } catch {
                await MainActor.run { self?.lastError = error.localizedDescription }
            }
        }
    }

    public func killJob(pid: Int) {
        let c = client
        Task.detached(priority: .userInitiated) { [weak self] in
            do {
                _ = try c.killJob(pid: pid)
                let jb = try? c.fetchJobs()
                await MainActor.run {
                    guard let self else { return }
                    if let jb { self.jobs = jb }
                    self.feedbackMessage = "Stopped PID \(pid)"
                    self.refreshAll()
                }
            } catch {
                await MainActor.run { self?.lastError = error.localizedDescription }
            }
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
        let c = client
        Task.detached(priority: .userInitiated) { [weak self] in
            do {
                _ = try c.clearFinishedJobs()
                let jb = try? c.fetchJobs()
                await MainActor.run {
                    guard let self else { return }
                    if let jb { self.jobs = jb }
                    self.feedbackMessage = "Cleared finished jobs"
                    self.refreshAll()
                }
            } catch {
                await MainActor.run { self?.lastError = error.localizedDescription }
            }
        }
    }

    public func clearShortlist() {
        let c = client
        Task.detached(priority: .userInitiated) { [weak self] in
            do {
                _ = try c.clearEvaluations()
                await MainActor.run {
                    guard let self else { return }
                    self.shortlist = []
                    self.feedbackMessage = "Cleared cached shortlist & evaluations"
                    self.lastError = nil
                    self.refreshAll()
                }
            } catch {
                await MainActor.run { self?.lastError = error.localizedDescription }
            }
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
                              agyModels: [String],
                              claudeEnabled: Bool,
                              claudePath: String,
                              claudeModels: [String],
                              lmstudioEnabled: Bool,
                              lmstudioEndpoint: String,
                              lmstudioModels: [String],
                              llmMode: String,
                              primaryProvider: String,
                              traderModel: String,
                              reducedLlmOffHours: Bool = false) {
        do {
            let req = LlmConfigUpdateRequest(
                agyEnabled: agyEnabled,
                agyPath: agyPath.trimmingCharacters(in: .whitespacesAndNewlines),
                agyModels: agyModels,
                claudeEnabled: claudeEnabled,
                claudePath: claudePath.trimmingCharacters(in: .whitespacesAndNewlines),
                claudeModels: claudeModels,
                lmstudioEnabled: lmstudioEnabled,
                lmstudioEndpoint: lmstudioEndpoint.trimmingCharacters(in: .whitespacesAndNewlines),
                lmstudioModels: lmstudioModels,
                llmMode: llmMode,
                primaryProvider: primaryProvider,
                traderModel: traderModel,
                reducedLlmOffHours: reducedLlmOffHours
            )
            llmConfig = try client.saveLlmConfig(req)
            status = try client.fetchStatus()
            feedbackMessage = "Saved LLM Gate settings"
            lastError = nil
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func scanLmStudioModels(endpoint: String? = nil) {
        guard !isScanningLmStudio else { return }
        isScanningLmStudio = true
        let c = client
        let ep = endpoint
        Task.detached(priority: .userInitiated) { [weak self] in
            do {
                let res = try c.fetchLmStudioModels(endpoint: ep)
                await MainActor.run {
                    guard let self else { return }
                    self.lmStudioDiscovery = res
                    self.isScanningLmStudio = false
                    if res.models.isEmpty && !res.error.isEmpty {
                        self.feedbackMessage = res.error
                    } else {
                        let statusText = res.serverReachable ? "server online" : "server offline (via lms CLI)"
                        self.feedbackMessage = "LM Studio: found \(res.models.count) LLM model(s) — \(statusText)"
                    }
                }
            } catch {
                await MainActor.run {
                    guard let self else { return }
                    self.isScanningLmStudio = false
                    self.lastError = "LM Studio scan failed: \(error.localizedDescription)"
                }
            }
        }
    }

    public func startLmStudioServer(endpoint: String) {
        guard !isTogglingLmStudioServer else { return }
        isTogglingLmStudioServer = true
        let c = client
        let ep = endpoint.trimmingCharacters(in: .whitespacesAndNewlines)
        Task.detached(priority: .userInitiated) { [weak self] in
            do {
                let res = try c.startLmStudioServer(endpoint: ep)
                await MainActor.run {
                    guard let self else { return }
                    self.lmStudioDiscovery = res
                    self.isTogglingLmStudioServer = false
                    if res.serverReachable {
                        self.feedbackMessage = "LM Studio local server started at \(res.endpoint)"
                        self.lastError = nil
                    } else {
                        self.lastError = res.error.isEmpty ? "LM Studio server did not come online" : res.error
                    }
                }
            } catch {
                await MainActor.run {
                    guard let self else { return }
                    self.isTogglingLmStudioServer = false
                    self.lastError = "Failed to start LM Studio server: \(error.localizedDescription)"
                }
            }
        }
    }

    public func stopLmStudioServer(endpoint: String) {
        guard !isTogglingLmStudioServer else { return }
        isTogglingLmStudioServer = true
        let c = client
        let ep = endpoint.trimmingCharacters(in: .whitespacesAndNewlines)
        Task.detached(priority: .userInitiated) { [weak self] in
            do {
                let res = try c.stopLmStudioServer(endpoint: ep)
                await MainActor.run {
                    guard let self else { return }
                    self.lmStudioDiscovery = res
                    self.isTogglingLmStudioServer = false
                    self.feedbackMessage = "Unloaded models and stopped LM Studio local server"
                    self.lastError = nil
                }
            } catch {
                await MainActor.run {
                    guard let self else { return }
                    self.isTogglingLmStudioServer = false
                    self.lastError = "Failed to stop LM Studio server: \(error.localizedDescription)"
                }
            }
        }
    }

    public func refreshLatestBacktest() {
        let c = client
        Task.detached(priority: .userInitiated) { [weak self] in
            let res = try? c.fetchLatestBacktest()
            await MainActor.run {
                guard let self else { return }
                if let res {
                    self.latestBacktest = res
                }
            }
        }
    }

    public func runBacktest(_ req: BacktestRunRequest) {
        guard !isStartingBacktest else { return }
        isStartingBacktest = true
        let c = client
        Task.detached(priority: .userInitiated) { [weak self] in
            do {
                let res = try c.runBacktest(req)
                let latest = try? c.fetchLatestBacktest()
                let jb = try? c.fetchJobs()
                await MainActor.run {
                    guard let self else { return }
                    self.isStartingBacktest = false
                    if let jb { self.jobs = jb }
                    if let latest { self.latestBacktest = latest }
                    if res.ok, let pid = res.pid {
                        self.feedbackMessage = "Started backtest (PID \(pid))"
                        self.lastError = nil
                    } else {
                        self.lastError = res.error ?? "Failed to start backtest"
                    }
                }
            } catch {
                await MainActor.run {
                    guard let self else { return }
                    self.isStartingBacktest = false
                    self.lastError = "Backtest launch failed: \(error.localizedDescription)"
                }
            }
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

    public func saveNewsConfig(_ req: NewsConfigSnapshot) {
        do {
            newsConfig = try client.saveNewsConfig(req)
            feedbackMessage = "Saved news source settings"
            lastError = nil
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func saveOptionsConfig(_ req: OptionsConfigSnapshot) {
        do {
            optionsConfig = try client.saveOptionsConfig(req)
            feedbackMessage = "Saved options polling settings"
            lastError = nil
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func saveScheduleConfig(_ req: ScheduleConfigSnapshot) {
        do {
            scheduleConfig = try client.saveScheduleConfig(req)
            feedbackMessage = "Saved task schedule timings (applied live)"
            lastError = nil
            refreshAll()
        } catch {
            lastError = error.localizedDescription
        }
    }

    public func testRssFeed(url: String, completion: @escaping @MainActor (RssTestResponse) -> Void) {
        let c = client
        Task.detached(priority: .userInitiated) {
            do {
                let res = try c.testRssFeed(url: url)
                await MainActor.run { completion(res) }
            } catch {
                await MainActor.run {
                    completion(RssTestResponse(ok: false, itemCount: 0, sampleTitles: [], error: error.localizedDescription))
                }
            }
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

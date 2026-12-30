import SwiftUI
import AppKit

struct BacktestView: View {
    @Bindable var appState: AppState

    @AppStorage("backtestOutputFolder") private var outputFolder: String = BacktestView.defaultOutputFolder

    @State private var fromDate: Date = Calendar.current.date(byAdding: .year, value: -1, to: Date()) ?? Date()
    @State private var toDate: Date = Date()
    @State private var universeMode: String = "all"
    @State private var customTickers: String = "AAPL,MSFT,NVDA,SHOP.TO"
    @State private var startingCashText: String = "10000"
    @State private var fillMode: String = "open"
    @State private var slippageBpsText: String = "15"
    @State private var wholeShares: Bool = false
    @State private var backfillMissing: Bool = false
    @State private var runWalkForward: Bool = true
    @State private var runAblation: Bool = true

    @State private var showLiveLog: Bool = true
    @State private var liveLogText: String = ""
    @State private var wasRunning: Bool = false

    private static var defaultOutputFolder: String {
        let home = FileManager.default.homeDirectoryForCurrentUser.path
        return "\(home)/Documents/Quantariat Backtests"
    }

    private var enabledAlgoCount: Int {
        appState.algos.filter(\.enabled).count
    }

    private var activeBacktestJob: JobItem? {
        appState.jobs.first { $0.jobName == "backtest" && $0.status == "running" }
    }

    private var latestBacktestJob: JobItem? {
        appState.jobs.first { $0.jobName == "backtest" }
    }

    private var isRunning: Bool {
        activeBacktestJob != nil || appState.latestBacktest?.status == "running" || appState.isStartingBacktest
    }

    private var activePid: Int? {
        activeBacktestJob?.pid ?? appState.latestBacktest?.pid ?? latestBacktestJob?.pid
    }

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 18) {
                headerRow

                Divider()

                // Prominent Non-Negotiable Disclaimer Banner
                disclaimerBanner

                // Configuration Card
                configCard

                // Run / Cancel + Live Progress & Collapsible Log Tail
                controlsAndProgressCard

                // Results Summary Panel (if report exists)
                if let latest = appState.latestBacktest, latest.hasReport, let metrics = latest.portfolio {
                    resultsPanel(latest: latest, metrics: metrics)
                }
            }
            .padding(24)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        .task {
            appState.refreshJobs()
            appState.refreshLatestBacktest()
            while !Task.isCancelled {
                let runningNow = isRunning
                if runningNow {
                    wasRunning = true
                    appState.refreshJobs()
                    if let pid = activePid, pid > 0 {
                        liveLogText = appState.fetchJobLog(pid: pid)
                    }
                    appState.refreshLatestBacktest()
                } else if wasRunning {
                    wasRunning = false
                    appState.refreshJobs()
                    if let pid = activePid, pid > 0 {
                        liveLogText = appState.fetchJobLog(pid: pid)
                    }
                    appState.refreshLatestBacktest()
                }
                try? await Task.sleep(for: .seconds(2))
            }
        }
    }

    private var headerRow: some View {
        HStack(alignment: .top, spacing: 12) {
            VStack(alignment: .leading, spacing: 4) {
                Text("Backtest")
                    .font(.largeTitle.bold())
                Text("Point-in-time historical simulation of your R algorithm suite, SignalCombiner, and RiskGuardrails.")
                    .font(.callout)
                    .foregroundStyle(.secondary)
            }
            Spacer()
            HStack(spacing: 6) {
                Image(systemName: "function")
                    .foregroundStyle(.blue)
                Text("Uses latest R scripts & weights from Algorithms tab (\(enabledAlgoCount) enabled)")
                    .font(.caption.weight(.medium))
            }
            .padding(.horizontal, 10)
            .padding(.vertical, 6)
            .background(Color.blue.opacity(0.12), in: Capsule())
            .overlay(Capsule().stroke(Color.blue.opacity(0.3), lineWidth: 1))
        }
    }

    private var disclaimerBanner: some View {
        HStack(alignment: .top, spacing: 12) {
            Image(systemName: "exclamationmark.triangle.fill")
                .font(.title3)
                .foregroundStyle(.orange)
                .padding(.top, 1)
            VStack(alignment: .leading, spacing: 5) {
                Text("Quantitative Algorithms Only — No LLM Gate")
                    .font(.subheadline.bold())
                Text("This backtest evaluates **only** the pure base-R scoring algorithms, `SignalCombiner`, and `RiskGuardrails` using historical daily OHLCV bars. It does **not** simulate the LLM Gate (no news headlines, earnings screening, options flow, or AI buy/sell/critic decisions). Live and paper performance with the LLM Gate active will differ.")
                    .font(.caption)
                    .foregroundStyle(.primary.opacity(0.9))
                Text("Survivorship bias note: running on today's active universe list excludes delisted or bankrupt historical constituents, which can modestly overstate historical returns.")
                    .font(.caption2)
                    .foregroundStyle(.secondary)
            }
            Spacer()
        }
        .padding(14)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(Color.orange.opacity(0.14), in: RoundedRectangle(cornerRadius: 10))
        .overlay(
            RoundedRectangle(cornerRadius: 10)
                .stroke(Color.orange.opacity(0.45), lineWidth: 1)
        )
    }

    private var configCard: some View {
        VStack(alignment: .leading, spacing: 14) {
            Text("Simulation Parameters")
                .font(.headline)

            // Date range + Universe
            HStack(spacing: 18) {
                VStack(alignment: .leading, spacing: 4) {
                    Text("From").font(.caption).foregroundStyle(.secondary)
                    DatePicker("", selection: $fromDate, displayedComponents: .date)
                        .labelsHidden()
                }
                VStack(alignment: .leading, spacing: 4) {
                    Text("To").font(.caption).foregroundStyle(.secondary)
                    DatePicker("", selection: $toDate, displayedComponents: .date)
                        .labelsHidden()
                }
                VStack(alignment: .leading, spacing: 4) {
                    Text("Universe").font(.caption).foregroundStyle(.secondary)
                    Picker("Universe", selection: $universeMode) {
                        Text("All Active").tag("all")
                        Text("Tier 1 (Hot)").tag("tier1")
                        Text("Tier 2 (Warm)").tag("tier2")
                        Text("Custom").tag("custom")
                    }
                    .pickerStyle(.segmented)
                    .labelsHidden()
                    .frame(maxWidth: 360)
                }
                Spacer()
            }

            if universeMode == "custom" {
                HStack(spacing: 10) {
                    Text("Tickers")
                        .font(.subheadline)
                        .foregroundStyle(.secondary)
                        .frame(width: 110, alignment: .leading)
                    TextField("AAPL,MSFT,NVDA,SHOP.TO", text: $customTickers)
                        .textFieldStyle(.roundedBorder)
                        .font(.system(.body, design: .monospaced))
                }
            }

            Divider()

            // Capital, Fill Mode, Slippage, Whole Shares
            HStack(spacing: 18) {
                VStack(alignment: .leading, spacing: 4) {
                    Text("Starting Capital (CAD)").font(.caption).foregroundStyle(.secondary)
                    TextField("10000", text: $startingCashText)
                        .textFieldStyle(.roundedBorder)
                        .font(.system(.body, design: .monospaced))
                        .frame(width: 120)
                }
                VStack(alignment: .leading, spacing: 4) {
                    Text("Fill Mode").font(.caption).foregroundStyle(.secondary)
                    Picker("Fill Mode", selection: $fillMode) {
                        Text("Next Open").tag("open")
                        Text("Same Close").tag("close")
                    }
                    .pickerStyle(.segmented)
                    .labelsHidden()
                    .frame(width: 190)
                }
                VStack(alignment: .leading, spacing: 4) {
                    Text("Slippage (bps)").font(.caption).foregroundStyle(.secondary)
                    TextField("15", text: $slippageBpsText)
                        .textFieldStyle(.roundedBorder)
                        .font(.system(.body, design: .monospaced))
                        .frame(width: 80)
                }
                VStack(alignment: .leading, spacing: 4) {
                    Text("Share Sizing").font(.caption).foregroundStyle(.secondary)
                    Toggle("Whole Shares (live-broker parity)", isOn: $wholeShares)
                        .toggleStyle(.checkbox)
                }
                Spacer()
            }

            Divider()

            // Analysis & Backfill Toggles
            VStack(alignment: .leading, spacing: 8) {
                HStack(spacing: 24) {
                    Toggle("Run Walk-Forward OOS", isOn: $runWalkForward)
                        .toggleStyle(.checkbox)
                    Toggle("Run Leave-One-Out Ablation", isOn: $runAblation)
                        .toggleStyle(.checkbox)
                    Toggle("Backfill Missing Bars from Yahoo", isOn: $backfillMissing)
                        .toggleStyle(.checkbox)
                }
                Text("Cached SQLite runs typically complete in ~20–35 seconds; first-time full-universe Yahoo backfill can take ~10–15 minutes.")
                    .font(.caption)
                    .foregroundStyle(.secondary)
            }

            Divider()

            // Output Folder Picker
            HStack(spacing: 10) {
                Text("Output Folder")
                    .font(.subheadline)
                    .foregroundStyle(.secondary)
                    .frame(width: 110, alignment: .leading)
                TextField(Self.defaultOutputFolder, text: $outputFolder)
                    .textFieldStyle(.roundedBorder)
                    .font(.system(.body, design: .monospaced))
                Button("Choose Folder…") {
                    pickOutputFolder()
                }
                .buttonStyle(.bordered)
            }
        }
        .padding(16)
        .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 12))
    }

    private var controlsAndProgressCard: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack(spacing: 10) {
                Button {
                    triggerBacktest()
                } label: {
                    HStack(spacing: 6) {
                        if isRunning {
                            ProgressView().controlSize(.small)
                        } else {
                            Image(systemName: "play.fill")
                        }
                        Text(isRunning ? "Backtest Running…" : "Run Backtest")
                    }
                }
                .buttonStyle(.borderedProminent)
                .disabled(isRunning || !appState.isConnected)

                if isRunning, let pid = activePid, pid > 0 {
                    Button("Cancel") {
                        appState.killJob(pid: pid)
                    }
                    .buttonStyle(.bordered)
                    .tint(.red)
                }

                Button("Reload Latest") {
                    appState.refreshJobs()
                    appState.refreshLatestBacktest()
                    if let pid = activePid, pid > 0 {
                        liveLogText = appState.fetchJobLog(pid: pid)
                    }
                }
                .buttonStyle(.bordered)

                Spacer()

                if let status = activeBacktestJob?.status ?? appState.latestBacktest?.status,
                   status != "none" {
                    statusPill(status)
                }
            }

            if isRunning || !liveLogText.isEmpty {
                DisclosureGroup("Live Progress Log", isExpanded: $showLiveLog) {
                    ScrollView {
                        Text(liveLogText.isEmpty ? "(waiting for backtest output…)" : liveLogText)
                            .font(.system(.caption, design: .monospaced))
                            .textSelection(.enabled)
                            .frame(maxWidth: .infinity, alignment: .leading)
                            .padding(10)
                    }
                    .frame(height: 160)
                    .background(Color.black.opacity(0.25), in: RoundedRectangle(cornerRadius: 8))
                    .padding(.top, 6)
                }
                .font(.subheadline.weight(.medium))
            }
        }
        .padding(16)
        .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 12))
    }

    @ViewBuilder
    private func resultsPanel(latest: BacktestLatestResponse, metrics: BacktestPortfolioMetrics) -> some View {
        VStack(alignment: .leading, spacing: 16) {
            // Subtle reminder right above results + report actions
            HStack(spacing: 10) {
                VStack(alignment: .leading, spacing: 2) {
                    Text("Estimated Profit & Risk Summary")
                        .font(.title2.bold())
                    HStack(spacing: 6) {
                        Image(systemName: "info.circle")
                            .foregroundStyle(.orange)
                        Text("Pre-LLM quantitative simulation only (R algos + SignalCombiner + RiskGuardrails — no LLM Gate).")
                            .font(.caption)
                            .foregroundStyle(.secondary)
                    }
                }
                Spacer()
                if let htmlPath = latest.htmlPath, latest.htmlExists == true {
                    Button {
                        NSWorkspace.shared.open(URL(fileURLWithPath: htmlPath))
                    } label: {
                        Label("Open HTML Report", systemImage: "safari")
                    }
                    .buttonStyle(.borderedProminent)

                    Button {
                        NSWorkspace.shared.activateFileViewerSelecting([URL(fileURLWithPath: htmlPath)])
                    } label: {
                        Label("Reveal in Finder", systemImage: "folder")
                    }
                    .buttonStyle(.bordered)
                }
            }

            if let htmlPath = latest.htmlPath, !htmlPath.isEmpty {
                HStack(spacing: 6) {
                    Text("Report:")
                        .font(.caption.bold())
                        .foregroundStyle(.secondary)
                    Text(htmlPath)
                        .font(.caption.monospaced())
                        .foregroundStyle(.secondary)
                        .textSelection(.enabled)
                        .lineLimit(1)
                        .truncationMode(.middle)
                    if let meta = latest.meta {
                        Spacer()
                        Text("\(meta.from) → \(meta.to) · \(meta.tickerCount) tickers · \(meta.wholeShares ? "whole shares" : "fractional")")
                            .font(.caption.monospaced())
                            .foregroundStyle(.secondary)
                    }
                }
            }

            // Hero KPI Cards
            LazyVGrid(columns: [GridItem(.adaptive(minimum: 205), spacing: 12)], spacing: 12) {
                kpiCard(
                    title: "Net Profit (CAD)",
                    value: "\(fmtSignedMoney(metrics.netProfitCad)) (\(fmtSignedPct(metrics.totalReturn)))",
                    subtitle: "USD eq: \(fmtSignedMoney(metrics.netProfitUsdEquiv, prefix: "US$")) · End: \(fmtMoney(metrics.endingEquityCad))",
                    accent: metrics.netProfitCad >= 0 ? .green : .red
                )
                kpiCard(
                    title: "Gross Profit vs. Costs",
                    value: fmtSignedMoney(metrics.grossProfitCad),
                    subtitle: "Slippage & Fees: -\(fmtMoney(metrics.totalSlippageFeesCad)) CAD",
                    accent: metrics.grossProfitCad >= 0 ? .primary : .red
                )
                kpiCard(
                    title: "Avg Monthly Profit",
                    value: "\(fmtSignedMoney(metrics.avgMonthlyProfitCad))/mo",
                    subtitle: "Annualized: \(fmtSignedMoney(metrics.annualizedProfitCad))/yr · CAGR \(fmtSignedPct(metrics.cagr))",
                    accent: metrics.avgMonthlyProfitCad >= 0 ? .green : .red
                )
                kpiCard(
                    title: "Risk-Adjusted (Sharpe / Sortino)",
                    value: String(format: "%.2f / %.2f", metrics.sharpe, metrics.sortino),
                    subtitle: String(format: "Calmar %.2f · Max DD %@ (%@, %dd)",
                                     metrics.calmar,
                                     fmtPct(metrics.maxDrawdown),
                                     fmtMoney(metrics.maxDrawdownCad),
                                     metrics.maxDrawdownDurationDays),
                    accent: metrics.sharpe >= 1.0 ? .green : (metrics.sharpe >= 0.4 ? .orange : .red)
                )
                kpiCard(
                    title: "Win Rate & Profit Factor",
                    value: "\(fmtPct(metrics.winRate)) · PF \(String(format: "%.2f", metrics.profitFactor))",
                    subtitle: "\(metrics.tradeCount) trades (\(metrics.winningTrades)W/\(metrics.losingTrades)L) · Avg hold \(String(format: "%.1fd", metrics.avgHoldDays))",
                    accent: metrics.profitFactor >= 1.1 ? .green : .primary
                )
                if let bench = latest.benchmark {
                    kpiCard(
                        title: "vs. \(bench.spy.name) & Equal-Weight",
                        value: "\(fmtSignedMoney(bench.spy.excessProfitCad)) vs SPY",
                        subtitle: "SPY \(fmtSignedPct(bench.spy.totalReturn)) · vs EW: \(fmtSignedMoney(bench.equalWeight.excessProfitCad)) (\(fmtSignedPct(bench.equalWeight.excessReturn)))",
                        accent: bench.spy.excessProfitCad >= 0 ? .green : .orange
                    )
                }
            }

            // Walk-Forward OOS Summary (if enabled)
            if let wf = latest.walkForward, let oos = wf.stitchedOos {
                HStack(spacing: 16) {
                    Image(systemName: "checkmark.seal.fill")
                        .font(.title3)
                        .foregroundStyle(oos.netProfitCad >= 0 ? .green : .orange)
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Walk-Forward Out-of-Sample (\(wf.foldCount ?? 0) Folds)")
                            .font(.subheadline.bold())
                        Text("Stitched OOS Profit: \(fmtSignedMoney(oos.netProfitCad)) CAD (\(fmtSignedPct(oos.totalReturn))) · Sharpe \(String(format: "%.2f", oos.sharpe)) · Max DD \(fmtPct(oos.maxDrawdown)) · Win Rate \(fmtPct(oos.winRate))")
                            .font(.caption.monospacedDigit())
                            .foregroundStyle(.secondary)
                    }
                    Spacer()
                }
                .padding(12)
                .background((oos.netProfitCad >= 0 ? Color.green : Color.orange).opacity(0.10),
                            in: RoundedRectangle(cornerRadius: 10))
                .overlay(
                    RoundedRectangle(cornerRadius: 10)
                        .stroke((oos.netProfitCad >= 0 ? Color.green : Color.orange).opacity(0.32), lineWidth: 1)
                )
            }

            // What-If Profit by Starting Capital Table
            if let scenarios = latest.capitalScenarios, !scenarios.isEmpty {
                VStack(alignment: .leading, spacing: 8) {
                    Text("What-If Profit by Starting Capital (CAD)")
                        .font(.headline)

                    Grid(alignment: .trailing, horizontalSpacing: 16, verticalSpacing: 6) {
                        GridRow {
                            Text("Starting Capital").gridColumnAlignment(.leading)
                            Text("Ending Equity")
                            Text("Est. Net Profit")
                            Text("Est. / Month")
                            Text("Max Drawdown")
                        }
                        .font(.caption.bold())
                        .foregroundStyle(.secondary)

                        Divider()

                        ForEach(scenarios) { sc in
                            GridRow {
                                Text(fmtMoney(sc.startingCashCad))
                                    .gridColumnAlignment(.leading)
                                Text(fmtMoney(sc.endingEquityCad))
                                Text(fmtSignedMoney(sc.netProfitCad))
                                    .foregroundStyle(sc.netProfitCad >= 0 ? .green : .red)
                                    .fontWeight(.semibold)
                                Text("\(fmtSignedMoney(sc.monthlyProfitCad))/mo")
                                Text(fmtMoney(sc.maxDrawdownCad))
                                    .foregroundStyle(.secondary)
                            }
                            .font(.caption.monospacedDigit())
                        }
                    }
                    .frame(maxWidth: .infinity, alignment: .leading)
                }
                .padding(14)
                .background(.quaternary.opacity(0.28), in: RoundedRectangle(cornerRadius: 10))
            }
        }
        .padding(16)
        .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 12))
    }

    private func kpiCard(title: String, value: String, subtitle: String, accent: Color) -> some View {
        VStack(alignment: .leading, spacing: 5) {
            Text(title)
                .font(.caption)
                .foregroundStyle(.secondary)
            Text(value)
                .font(.title3.bold().monospacedDigit())
                .foregroundStyle(accent)
                .lineLimit(1)
                .minimumScaleFactor(0.75)
            Text(subtitle)
                .font(.caption2.monospacedDigit())
                .foregroundStyle(.secondary)
                .lineLimit(2)
        }
        .padding(12)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(.background.opacity(0.65), in: RoundedRectangle(cornerRadius: 10))
        .overlay(
            RoundedRectangle(cornerRadius: 10)
                .stroke(Color.primary.opacity(0.08), lineWidth: 1)
        )
    }

    private func statusPill(_ status: String) -> some View {
        let color: Color = status == "ok" ? .green :
                           status == "running" ? .blue :
                           status == "killed" ? .orange : .red
        return HStack(spacing: 5) {
            Circle().fill(color).frame(width: 7, height: 7)
            Text(status.uppercased())
                .font(.caption2.bold())
                .foregroundStyle(color)
        }
        .padding(.horizontal, 9)
        .padding(.vertical, 4)
        .background(color.opacity(0.14), in: Capsule())
    }

    private func triggerBacktest() {
        let df = DateFormatter()
        df.dateFormat = "yyyy-MM-dd"
        df.timeZone = TimeZone(secondsFromGMT: 0)

        let cash = Double(startingCashText.trimmingCharacters(in: .whitespacesAndNewlines)) ?? 10000.0
        let slip = Double(slippageBpsText.trimmingCharacters(in: .whitespacesAndNewlines)) ?? 15.0
        let req = BacktestRunRequest(
            from: df.string(from: fromDate),
            to: df.string(from: toDate),
            universe: universeMode,
            tickers: customTickers.trimmingCharacters(in: .whitespacesAndNewlines),
            startingCash: max(100.0, cash),
            wholeShares: wholeShares,
            fillMode: fillMode,
            slippageBps: max(0.0, slip),
            backfill: backfillMissing,
            ablate: runAblation,
            walkForward: runWalkForward,
            outputDir: outputFolder.trimmingCharacters(in: .whitespacesAndNewlines)
        )
        liveLogText = ""
        showLiveLog = true
        wasRunning = true
        appState.runBacktest(req)
    }

    private func pickOutputFolder() {
        let panel = NSOpenPanel()
        panel.canChooseFiles = false
        panel.canChooseDirectories = true
        panel.canCreateDirectories = true
        panel.allowsMultipleSelection = false
        panel.prompt = "Select Output Folder"
        if panel.runModal() == .OK, let url = panel.url {
            outputFolder = url.path
        }
    }

    private func fmtMoney(_ v: Double, prefix: String = "$") -> String {
        let f = NumberFormatter()
        f.numberStyle = .decimal
        f.minimumFractionDigits = 2
        f.maximumFractionDigits = 2
        let s = f.string(from: NSNumber(value: abs(v))) ?? String(format: "%.2f", abs(v))
        return "\(prefix)\(s)"
    }

    private func fmtSignedMoney(_ v: Double, prefix: String = "$") -> String {
        (v >= 0 ? "+" : "-") + fmtMoney(abs(v), prefix: prefix)
    }

    private func fmtPct(_ frac: Double) -> String {
        String(format: "%.2f%%", frac * 100.0)
    }

    private func fmtSignedPct(_ frac: Double) -> String {
        let pct = frac * 100.0
        return String(format: "%@%.2f%%", pct >= 0 ? "+" : "", pct)
    }
}

import SwiftUI

struct BrokerRiskView: View {
    @Bindable var appState: AppState

    @State private var cashAmountText: String = "2500"
    @State private var resetAmountText: String = "5000"
    @State private var showResetConfirm: Bool = false

    @State private var maxPctText: String = "10"
    @State private var minOrderText: String = "250"
    @State private var minHoldText: String = "4"
    @State private var maxHoldText: String = "72"
    @State private var slippageText: String = "15"
    @State private var minVolPctText: String = "1.4"
    @State private var maxPositionsText: String = "6"
    @State private var maxBuysDayText: String = "2"
    @State private var buyThresholdText: String = "35"
    @State private var includeTsx: Bool = true
    @State private var blockClosedMarketTrades: Bool = false
    @State private var loadedRisk: Bool = false

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 18) {
                HStack {
                    Text("Broker & Risk")
                        .font(.largeTitle.bold())
                    Spacer()
                    if let s = appState.status {
                        Text("Mode: \(s.brokerMode.uppercased())")
                            .font(.caption.bold())
                            .padding(.horizontal, 12)
                            .padding(.vertical, 6)
                            .background(Color.blue.opacity(0.15), in: Capsule())
                    }
                }

                // Live exchange session status pills
                if let hours = appState.status?.marketHours, !hours.isEmpty {
                    HStack(spacing: 8) {
                        ForEach(hours) { m in
                            let color: Color = m.isRegular ? .green : (m.isOpen ? .orange : .secondary)
                            let label = m.session == "EXTENDED_23_5" ? "23/5" : (m.isRegular ? "OPEN" : "CLOSED")
                            Text("\(m.exchange): \(label)")
                                .font(.caption2.bold())
                                .padding(.horizontal, 9)
                                .padding(.vertical, 4)
                                .background(color.opacity(0.18), in: Capsule())
                                .foregroundStyle(color)
                                .help(m.detail)
                        }
                        if let et = appState.status?.easternTime, !et.isEmpty {
                            Text(et)
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                        Spacer()
                    }
                }

                // Paper Cash controls (only active in paper mode)
                if (appState.status?.brokerMode ?? "paper") == "paper" {
                    VStack(alignment: .leading, spacing: 12) {
                        HStack {
                            Text("Paper Cash")
                                .font(.headline)
                            Spacer()
                            if let s = appState.status {
                                Text(String(format: "Available: $%.2f  •  Equity: $%.2f", s.cashAvailable, s.equityTotal))
                                    .font(.subheadline.monospacedDigit())
                                    .foregroundStyle(.secondary)
                            }
                        }

                        HStack(spacing: 10) {
                            TextField("Amount ($)", text: $cashAmountText)
                                .textFieldStyle(.roundedBorder)
                                .frame(width: 140)
                            Button("Deposit") {
                                if let amt = Double(cashAmountText), amt > 0 {
                                    appState.adjustPaperCash(delta: amt)
                                }
                            }
                            .buttonStyle(.borderedProminent)
                            Button("Withdraw") {
                                if let amt = Double(cashAmountText), amt > 0 {
                                    appState.adjustPaperCash(delta: -amt)
                                }
                            }
                            .buttonStyle(.bordered)

                            Spacer()

                            TextField("Reset $", text: $resetAmountText)
                                .textFieldStyle(.roundedBorder)
                                .frame(width: 110)
                            Button("Reset Paper Account") {
                                showResetConfirm = true
                            }
                            .buttonStyle(.bordered)
                            .tint(.red)
                        }
                    }
                    .padding(16)
                    .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 12))
                }

                // Risk Guardrails editor
                VStack(alignment: .leading, spacing: 12) {
                    Text("Risk Guardrails")
                        .font(.headline)

                    Grid(alignment: .leading, horizontalSpacing: 16, verticalSpacing: 10) {
                        GridRow {
                            Text("Max % / Stock").foregroundStyle(.secondary)
                            TextField("10", text: $maxPctText).textFieldStyle(.roundedBorder).frame(width: 100)
                            Text("Min Order ($)").foregroundStyle(.secondary)
                            TextField("250", text: $minOrderText).textFieldStyle(.roundedBorder).frame(width: 100)
                        }
                        GridRow {
                            Text("Min Hold (hours)").foregroundStyle(.secondary)
                            TextField("4", text: $minHoldText).textFieldStyle(.roundedBorder).frame(width: 100)
                            Text("Max Hold (hours)").foregroundStyle(.secondary)
                            TextField("72", text: $maxHoldText).textFieldStyle(.roundedBorder).frame(width: 100)
                        }
                        GridRow {
                            Text("Paper Slippage (bps)").foregroundStyle(.secondary)
                            TextField("15", text: $slippageText).textFieldStyle(.roundedBorder).frame(width: 100)
                            Text("Min Daily Vol (%)").foregroundStyle(.secondary)
                            TextField("1.4", text: $minVolPctText).textFieldStyle(.roundedBorder).frame(width: 100)
                        }
                        GridRow {
                            Text("Max Open Positions").foregroundStyle(.secondary)
                            TextField("6", text: $maxPositionsText).textFieldStyle(.roundedBorder).frame(width: 100)
                            Text("Max New Buys / Day").foregroundStyle(.secondary)
                            TextField("2", text: $maxBuysDayText).textFieldStyle(.roundedBorder).frame(width: 100)
                        }
                        GridRow {
                            Text("Min Buy Score").foregroundStyle(.secondary)
                            TextField("35", text: $buyThresholdText).textFieldStyle(.roundedBorder).frame(width: 100)
                        }
                    }

                    HStack {
                        VStack(alignment: .leading, spacing: 6) {
                            Toggle("Include TSX (.TO) tickers", isOn: $includeTsx)
                            Toggle("Block paper trades when exchange is closed", isOn: $blockClosedMarketTrades)
                            Text("When off, overnight fills on closed exchanges (NYSE/TSX) execute with a warning against the latest Yahoo Finance quote.")
                                .font(.caption)
                                .foregroundStyle(.secondary)
                        }
                        Spacer()
                        Button("Save Guardrails") {
                            let req = RiskConfigSnapshot(
                                maxPctPerStock: max(0.01, (Double(maxPctText) ?? 10.0) / 100.0),
                                minOrderDollars: max(1.0, Double(minOrderText) ?? 250.0),
                                minHoldHours: max(0, Int(minHoldText) ?? 4),
                                maxHoldHours: max(1, Int(maxHoldText) ?? 72),
                                paperSlippageBps: max(0.0, Double(slippageText) ?? 15.0),
                                includeTsx: includeTsx,
                                minGkyzVol: max(0.0, (Double(minVolPctText) ?? 1.4) / 100.0),
                                maxOpenPositions: max(0, Int(maxPositionsText) ?? 6),
                                maxNewBuysPerDay: max(0, Int(maxBuysDayText) ?? 2),
                                buyEnterThreshold: max(10.0, min(90.0, Double(buyThresholdText) ?? 35.0)),
                                blockClosedMarketTrades: blockClosedMarketTrades
                            )
                            appState.saveRiskConfig(req)
                        }
                        .buttonStyle(.borderedProminent)
                    }
                }
                .padding(16)
                .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 12))

                Text("Open Positions")
                    .font(.headline)
                if let positions = appState.ledger?.positions, !positions.isEmpty {
                    Table(positions) {
                        TableColumn("Ticker", value: \.ticker)
                        TableColumn("Broker", value: \.broker)
                        TableColumn("Qty") { p in Text(String(format: "%.3f", p.qty)) }
                        TableColumn("Avg Entry") { p in Text(String(format: "$%.2f", p.avgEntry)) }
                        TableColumn("Stop") { p in Text(String(format: "$%.2f", p.stopPrice)) }
                        TableColumn("Target") { p in Text(String(format: "$%.2f", p.targetPrice)) }
                    }
                    .frame(minHeight: 160)
                } else {
                    Text("No open positions.")
                        .foregroundStyle(.secondary)
                }

                Text("Recent Trades")
                    .font(.headline)
                if let trades = appState.ledger?.trades, !trades.isEmpty {
                    Table(trades) {
                        TableColumn("Ticker", value: \.ticker)
                        TableColumn("Side", value: \.side)
                        TableColumn("Broker") { t in Text(t.isPaper ? "paper" : t.broker) }
                        TableColumn("Qty") { t in Text(String(format: "%.3f", t.qty)) }
                        TableColumn("Price") { t in Text(String(format: "$%.2f", t.price)) }
                        TableColumn("Fee/Slip") { t in Text(String(format: "$%.2f", t.fee)) }
                    }
                    .frame(minHeight: 160)
                } else {
                    Text("No trades executed yet.")
                        .foregroundStyle(.secondary)
                }
            }
            .padding(24)
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        .onAppear {
            if !loadedRisk {
                syncRisk()
                loadedRisk = true
            }
        }
        .onChange(of: appState.riskConfig) { _, _ in
            syncRisk()
        }
        .alert("Reset Paper Account?", isPresented: $showResetConfirm) {
            Button("Reset", role: .destructive) {
                let target = Double(resetAmountText) ?? 5000.0
                appState.resetPaperAccount(startingCash: target)
            }
            Button("Cancel", role: .cancel) {}
        } message: {
            Text("This clears all paper positions and trades and resets cash to $\(resetAmountText).")
        }
    }

    private func syncRisk() {
        guard let r = appState.riskConfig else { return }
        maxPctText = String(format: "%.0f", r.maxPctPerStock * 100.0)
        minOrderText = String(format: "%.0f", r.minOrderDollars)
        minHoldText = "\(r.minHoldHours ?? 4)"
        maxHoldText = "\(r.maxHoldHours)"
        slippageText = String(format: "%.0f", r.paperSlippageBps)
        minVolPctText = String(format: "%.1f", (r.minGkyzVol ?? 0.014) * 100.0)
        maxPositionsText = "\(r.maxOpenPositions ?? 6)"
        maxBuysDayText = "\(r.maxNewBuysPerDay ?? 2)"
        buyThresholdText = String(format: "%.0f", r.buyEnterThreshold ?? 35.0)
        includeTsx = r.includeTsx
        blockClosedMarketTrades = r.blockClosedMarketTrades ?? false
    }
}

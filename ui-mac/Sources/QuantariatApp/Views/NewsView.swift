import SwiftUI
import AppKit

struct NewsView: View {
    @Bindable var appState: AppState

    @State private var yahooEnabled: Bool = true
    @State private var rssEnabled: Bool = false
    @State private var includeGeneralMacro: Bool = true
    @State private var rssFeeds: [NewsFeedEntry] = []
    @State private var newFeedURL: String = ""
    @State private var newFeedTag: String = ""
    @State private var lookbackText: String = "48"
    @State private var maxPerTickerText: String = "5"
    @State private var maxMarketText: String = "5"
    @State private var charBudgetText: String = "6000"
    @State private var loadedOnce: Bool = false

    @State private var testStatusByUrl: [String: String] = [:]
    @State private var filterText: String = ""
    @State private var scopeFilter: String = "ALL" // ALL | MARKET | TICKER

    private var filteredHeadlines: [NewsHeadlineItem] {
        appState.newsHeadlines.filter { item in
            if scopeFilter == "MARKET" && item.ticker != "MARKET" { return false }
            if scopeFilter == "TICKER" && item.ticker == "MARKET" { return false }
            let q = filterText.trimmingCharacters(in: .whitespacesAndNewlines).uppercased()
            if !q.isEmpty {
                return item.ticker.uppercased().contains(q) ||
                       item.title.uppercased().contains(q) ||
                       item.source.uppercased().contains(q)
            }
            return true
        }
    }

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 18) {
                VStack(alignment: .leading, spacing: 4) {
                    Text("News Sources")
                        .font(.largeTitle.bold())
                    Text("Pull per-stock headlines from Yahoo Finance and general/macro news from RSS feeds (Reuters, BBC, CNBC, etc.). Headlines are injected into the LLM Gate inside <UNTRUSTED_NEWS_DATA> tags.")
                        .font(.callout)
                        .foregroundStyle(.secondary)
                }

                Divider()

                // Sources & prompt budget card
                VStack(alignment: .leading, spacing: 12) {
                    Text("Sources & Prompt Limits")
                        .font(.headline)

                    Toggle("Yahoo Finance News (per stock)", isOn: $yahooEnabled)
                    Toggle("Custom RSS Feeds (ticker-matched + general macro)", isOn: $rssEnabled)
                    Toggle("Include general [MARKET] macro headlines in LLM Gate", isOn: $includeGeneralMacro)

                    Grid(alignment: .leading, horizontalSpacing: 16, verticalSpacing: 10) {
                        GridRow {
                            Text("Lookback (hours)").foregroundStyle(.secondary)
                            TextField("48", text: $lookbackText)
                                .textFieldStyle(.roundedBorder)
                                .frame(width: 90)
                            Text("Max / ticker").foregroundStyle(.secondary)
                            TextField("5", text: $maxPerTickerText)
                                .textFieldStyle(.roundedBorder)
                                .frame(width: 90)
                        }
                        GridRow {
                            Text("Max [MARKET] macro").foregroundStyle(.secondary)
                            TextField("5", text: $maxMarketText)
                                .textFieldStyle(.roundedBorder)
                                .frame(width: 90)
                            Text("Prompt char budget").foregroundStyle(.secondary)
                            TextField("6000", text: $charBudgetText)
                                .textFieldStyle(.roundedBorder)
                                .frame(width: 90)
                        }
                    }
                    .padding(.top, 4)
                }
                .padding(16)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 12))

                // RSS feeds manager card
                VStack(alignment: .leading, spacing: 12) {
                    Text("RSS Feeds")
                        .font(.headline)

                    if !rssEnabled && !rssFeeds.isEmpty {
                        HStack(spacing: 8) {
                            Image(systemName: "exclamationmark.triangle.fill")
                                .foregroundStyle(.yellow)
                            Text("RSS feeds are saved, but the \"Custom RSS Feeds\" toggle above is OFF — turn it on and click Save Settings to fetch them.")
                                .font(.caption)
                                .foregroundStyle(.primary.opacity(0.9))
                        }
                        .padding(10)
                        .frame(maxWidth: .infinity, alignment: .leading)
                        .background(Color.yellow.opacity(0.14), in: RoundedRectangle(cornerRadius: 8))
                        .overlay(
                            RoundedRectangle(cornerRadius: 8)
                                .stroke(Color.yellow.opacity(0.4), lineWidth: 1)
                        )
                    }

                    HStack(spacing: 8) {
                        TextField("https://feeds.bbci.co.uk/news/business/rss.xml", text: $newFeedURL)
                            .textFieldStyle(.roundedBorder)
                        TextField("Tag (e.g. BBC Business)", text: $newFeedTag)
                            .textFieldStyle(.roundedBorder)
                            .frame(width: 170)
                        Button("Add Feed") {
                            let trimmed = newFeedURL.trimmingCharacters(in: .whitespacesAndNewlines)
                            let tag = newFeedTag.trimmingCharacters(in: .whitespacesAndNewlines)
                            guard trimmed.hasPrefix("http://") || trimmed.hasPrefix("https://") else {
                                appState.lastError = "RSS feed URL must start with http:// or https://"
                                return
                            }
                            if !rssFeeds.contains(where: { $0.url == trimmed }) {
                                rssFeeds.append(NewsFeedEntry(url: trimmed, tag: tag))
                            }
                            newFeedURL = ""
                            newFeedTag = ""
                        }
                        .buttonStyle(.borderedProminent)
                    }

                    if rssFeeds.isEmpty {
                        Text("No RSS feeds configured yet. Add any general or financial RSS feed (Reuters, BBC Business, CNBC, etc.) with an optional readable tag.")
                            .font(.caption)
                            .foregroundStyle(.secondary)
                    } else {
                        VStack(spacing: 8) {
                            ForEach($rssFeeds) { $feed in
                                VStack(alignment: .leading, spacing: 4) {
                                    HStack(spacing: 8) {
                                        TextField("Tag", text: $feed.tag)
                                            .textFieldStyle(.roundedBorder)
                                            .frame(width: 140)
                                        Text(feed.url)
                                            .font(.system(.caption, design: .monospaced))
                                            .lineLimit(1)
                                            .truncationMode(.middle)
                                        Spacer()
                                        Button("Test") {
                                            let url = feed.url
                                            testStatusByUrl[url] = "Testing…"
                                            appState.testRssFeed(url: url) { res in
                                                if res.ok {
                                                    let sample = res.sampleTitles.first ?? ""
                                                    testStatusByUrl[url] = "OK (\(res.itemCount) items)\(sample.isEmpty ? "" : " — \"\(sample)\"")"
                                                } else {
                                                    testStatusByUrl[url] = "Error: \(res.error)"
                                                }
                                            }
                                        }
                                        .buttonStyle(.bordered)
                                        .controlSize(.small)

                                        Button("Remove") {
                                            let url = feed.url
                                            rssFeeds.removeAll { $0.url == url }
                                            testStatusByUrl.removeValue(forKey: url)
                                        }
                                        .buttonStyle(.bordered)
                                        .controlSize(.small)
                                        .tint(.red)
                                    }
                                    if let msg = testStatusByUrl[feed.url] {
                                        Text(msg)
                                            .font(.caption2)
                                            .foregroundStyle(msg.hasPrefix("OK") ? .green : (msg.hasPrefix("Error") ? .red : .secondary))
                                    }
                                }
                                .padding(10)
                                .background(.black.opacity(0.18), in: RoundedRectangle(cornerRadius: 8))
                            }
                        }
                    }
                }
                .padding(16)
                .frame(maxWidth: .infinity, alignment: .leading)
                .background(.quaternary.opacity(0.35), in: RoundedRectangle(cornerRadius: 12))

                // Standalone action bar (outside the RSS Feeds box)
                HStack(spacing: 10) {
                    Button("Save Settings") {
                        let req = NewsConfigSnapshot(
                            yahooNewsEnabled: yahooEnabled,
                            rssEnabled: rssEnabled,
                            rssFeeds: rssFeeds,
                            includeGeneralMacro: includeGeneralMacro,
                            lookbackHours: max(1, Int(lookbackText) ?? 48),
                            maxHeadlinesPerTicker: max(1, Int(maxPerTickerText) ?? 5),
                            maxMarketHeadlines: max(0, Int(maxMarketText) ?? 5),
                            newsCharBudget: max(500, Int(charBudgetText) ?? 6000)
                        )
                        appState.saveNewsConfig(req)
                    }
                    .buttonStyle(.borderedProminent)

                    Button("Fetch News Now") {
                        appState.triggerJob("news-refresh")
                    }
                    .buttonStyle(.bordered)

                    Spacer()
                }

                // Cached headlines table
                VStack(alignment: .leading, spacing: 10) {
                    HStack {
                        Text("Recent Cached Headlines (\(filteredHeadlines.count))")
                            .font(.headline)
                        Spacer()
                        Picker("Scope", selection: $scopeFilter) {
                            Text("All").tag("ALL")
                            Text("Stocks").tag("TICKER")
                            Text("MARKET").tag("MARKET")
                        }
                        .pickerStyle(.segmented)
                        .labelsHidden()
                        .frame(width: 220)

                        TextField("Filter ticker or text…", text: $filterText)
                            .textFieldStyle(.roundedBorder)
                            .frame(width: 190)
                    }

                    if filteredHeadlines.isEmpty {
                        Text("No cached headlines yet. Click \"Fetch News Now\" or run an LLM Gate check.")
                            .foregroundStyle(.secondary)
                    } else {
                        Table(filteredHeadlines) {
                            TableColumn("Scope") { h in
                                Text(h.ticker)
                                    .font(.caption.bold())
                                    .padding(.horizontal, 6)
                                    .padding(.vertical, 2)
                                    .background((h.ticker == "MARKET" ? Color.orange : Color.blue).opacity(0.18), in: Capsule())
                                    .foregroundStyle(h.ticker == "MARKET" ? .orange : .blue)
                            }
                            .width(85)

                            TableColumn("Source") { h in
                                let display = h.source.hasPrefix("rss:")
                                    ? String(h.source.dropFirst(4))
                                    : h.source
                                Text(display)
                                    .font(.caption)
                                    .foregroundStyle(.secondary)
                                    .lineLimit(1)
                            }
                            .width(110)

                            TableColumn("Headline") { h in
                                Button {
                                    if let u = URL(string: h.url) {
                                        NSWorkspace.shared.open(u)
                                    }
                                } label: {
                                    Text(h.title)
                                        .lineLimit(1)
                                        .truncationMode(.tail)
                                }
                                .buttonStyle(.link)
                            }

                            TableColumn("Age") { h in
                                Text(relativeAge(h.publishedAt))
                                    .font(.caption)
                                    .foregroundStyle(.secondary)
                            }
                            .width(70)
                        }
                        .frame(minHeight: 220)
                    }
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
        .onChange(of: appState.newsConfig) { _, _ in
            syncFromState()
        }
    }

    private func syncFromState() {
        guard let cfg = appState.newsConfig else { return }
        yahooEnabled = cfg.yahooNewsEnabled
        rssEnabled = cfg.rssEnabled
        includeGeneralMacro = cfg.includeGeneralMacro
        rssFeeds = cfg.rssFeeds
        lookbackText = "\(cfg.lookbackHours)"
        maxPerTickerText = "\(cfg.maxHeadlinesPerTicker)"
        maxMarketText = "\(cfg.maxMarketHeadlines)"
        charBudgetText = "\(cfg.newsCharBudget)"
    }

    private func relativeAge(_ unixSec: Int64) -> String {
        let diff = max(0, Int64(Date().timeIntervalSince1970) - unixSec)
        if diff < 3600 { return "\(max(1, diff / 60))m ago" }
        if diff < 86400 { return "\(diff / 3600)h ago" }
        return "\(diff / 86400)d ago"
    }
}

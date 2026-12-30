import XCTest
@testable import QuantariatApp

final class QuantariatAppTests: XCTestCase {
    func testParseHttpResponse() throws {
        let raw = Data("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n{\"ok\":true}".utf8)
        let (code, body) = try DaemonClient.parseHttpResponse(raw)
        XCTAssertEqual(code, 200)
        XCTAssertEqual(String(data: body, encoding: .utf8), "{\"ok\":true}")
    }

    func testDecodeDaemonStatus() throws {
        let json = """
        {
          "running": true,
          "paused": false,
          "broker_mode": "paper",
          "cash_available": 5000.0,
          "equity_total": 5000.0,
          "universe_count": 18,
          "bar_count": 1800,
          "evaluation_count": 90,
          "open_positions": 0,
          "trades_count": 0,
          "rscript_ok": true,
          "rscript_version": "Rscript 4.4.2",
          "max_pct_per_stock": 0.10,
          "min_order_dollars": 250.0,
          "max_hold_hours": 72,
          "llm_mode": "single",
          "primary_provider": "gemini"
        }
        """.data(using: .utf8)!

        let decoded = try JSONDecoder().decode(DaemonStatus.self, from: json)
        XCTAssertTrue(decoded.running)
        XCTAssertFalse(decoded.paused)
        XCTAssertEqual(decoded.brokerMode, "paper")
        XCTAssertEqual(decoded.maxHoldHours, 72)
        XCTAssertEqual(decoded.primaryProvider, "gemini")
    }

    func testDecodeSecretsStatusNeverExposesValues() throws {
        let json = """
        {
          "backend": "macOS Keychain",
          "keys": {
            "GEMINI_API_KEY": "set",
            "ANTHROPIC_API_KEY": "missing"
          }
        }
        """.data(using: .utf8)!

        let decoded = try JSONDecoder().decode(SecretsStatusResponse.self, from: json)
        XCTAssertEqual(decoded.keys["GEMINI_API_KEY"], "set")
        XCTAssertEqual(decoded.keys["ANTHROPIC_API_KEY"], "missing")
    }

    func testDecodeLlmConfigSnapshot() throws {
        let json = """
        {
          "llm_mode": "consensus",
          "primary_provider": "agy",
          "reduced_llm_off_hours": true,
          "agy_enabled": true,
          "agy_path": "agy",
          "agy_found": true,
          "agy_resolved_path": "/Users/harsh/.local/bin/agy",
          "claude_enabled": true,
          "claude_path": "claude",
          "claude_found": false,
          "claude_resolved_path": "",
          "lmstudio_enabled": true,
          "lmstudio_endpoint": "http://127.0.0.1:1234",
          "lmstudio_models": ["qwen3.5-4b"]
        }
        """.data(using: .utf8)!

        let decoded = try JSONDecoder().decode(LlmConfigSnapshot.self, from: json)
        XCTAssertTrue(decoded.agyEnabled)
        XCTAssertTrue(decoded.agyFound)
        XCTAssertTrue(decoded.claudeEnabled)
        XCTAssertEqual(decoded.lmstudioEnabled, true)
        XCTAssertEqual(decoded.lmstudioEndpoint, "http://127.0.0.1:1234")
        XCTAssertEqual(decoded.lmstudioModels, ["qwen3.5-4b"])
        XCTAssertEqual(decoded.llmMode, "consensus")
        XCTAssertEqual(decoded.reducedLlmOffHours, true)
        XCTAssertEqual(decoded.agyResolvedPath, "/Users/harsh/.local/bin/agy")

        let lmsJson = """
        {
          "ok": true,
          "endpoint": "http://127.0.0.1:1234",
          "server_reachable": false,
          "source": "cli",
          "models": [
            {"id": "qwen3.5-4b", "display_name": "Qwen3.5 4B", "loaded": false, "quantization": "Q4_K_M"}
          ],
          "error": "LM Studio server is offline"
        }
        """.data(using: .utf8)!
        let lms = try JSONDecoder().decode(LmStudioModelsResponse.self, from: lmsJson)
        XCTAssertTrue(lms.ok)
        XCTAssertFalse(lms.serverReachable)
        XCTAssertEqual(lms.models.count, 1)
        XCTAssertEqual(lms.models[0].id, "qwen3.5-4b")
        XCTAssertEqual(lms.models[0].displayName, "Qwen3.5 4B")
        XCTAssertEqual(lms.models[0].quantization, "Q4_K_M")
    }

    func testDecodeUniverseAndRiskConfig() throws {
        let uJson = """
        [{"ticker":"SU.TO","exchange":"TSX","tier":"warm","avg_dollar_vol":50000000,"active":true,"last_polled_at":123}]
        """.data(using: .utf8)!
        let uItems = try JSONDecoder().decode([UniverseItem].self, from: uJson)
        XCTAssertEqual(uItems.count, 1)
        XCTAssertEqual(uItems[0].ticker, "SU.TO")
        XCTAssertEqual(uItems[0].exchange, "TSX")

        let rJson = """
        {"max_pct_per_stock":0.10,"min_order_dollars":250,"max_hold_hours":72,"paper_slippage_bps":15,"include_tsx":true,"block_closed_market_trades":true}
        """.data(using: .utf8)!
        let risk = try JSONDecoder().decode(RiskConfigSnapshot.self, from: rJson)
        XCTAssertEqual(risk.maxHoldHours, 72)
        XCTAssertTrue(risk.includeTsx)
        XCTAssertEqual(risk.blockClosedMarketTrades, true)
    }

    func testDecodeMarketHoursInStatus() throws {
        let json = """
        {
          "running": true,
          "paused": false,
          "broker_mode": "paper",
          "cash_available": 5000.0,
          "equity_total": 5000.0,
          "universe_count": 18,
          "bar_count": 100,
          "evaluation_count": 10,
          "open_positions": 0,
          "trades_count": 0,
          "rscript_ok": true,
          "rscript_version": "Rscript 4.4.2",
          "max_pct_per_stock": 0.10,
          "min_order_dollars": 250.0,
          "max_hold_hours": 72,
          "llm_mode": "single",
          "primary_provider": "agy",
          "block_closed_market_trades": false,
          "eastern_time": "Sun 2026-12-27 22:58 EST",
          "market_hours": [
            {"exchange":"NASDAQ","session":"EXTENDED_23_5","is_open":true,"is_regular":false,"detail":"23/5"},
            {"exchange":"NYSE","session":"CLOSED","is_open":false,"is_regular":false,"detail":"weekend"}
          ]
        }
        """.data(using: .utf8)!
        let decoded = try JSONDecoder().decode(DaemonStatus.self, from: json)
        XCTAssertEqual(decoded.marketHours?.count, 2)
        XCTAssertEqual(decoded.marketHours?[0].session, "EXTENDED_23_5")
        XCTAssertEqual(decoded.marketHours?[0].isOpen, true)
        XCTAssertEqual(decoded.marketHours?[1].isOpen, false)
    }

    func testDecodeNewsConfigAndHeadlines() throws {
        let cfgJson = """
        {
          "yahoo_news_enabled": true,
          "rss_enabled": true,
          "rss_feeds": [
            {"url": "https://feeds.bbci.co.uk/news/business/rss.xml", "tag": "BBC Business"},
            "https://www.cbc.ca/webfeed/rss/rss-business"
          ],
          "include_general_macro": true,
          "lookback_hours": 48,
          "max_headlines_per_ticker": 5,
          "max_market_headlines": 4,
          "news_char_budget": 6000
        }
        """.data(using: .utf8)!
        let cfg = try JSONDecoder().decode(NewsConfigSnapshot.self, from: cfgJson)
        XCTAssertTrue(cfg.yahooNewsEnabled)
        XCTAssertTrue(cfg.rssEnabled)
        XCTAssertEqual(cfg.rssFeeds.count, 2)
        XCTAssertEqual(cfg.rssFeeds[0].tag, "BBC Business")
        XCTAssertEqual(cfg.rssFeeds[1].url, "https://www.cbc.ca/webfeed/rss/rss-business")
        XCTAssertEqual(cfg.rssFeeds[1].tag, "")
        XCTAssertEqual(cfg.maxMarketHeadlines, 4)

        let hJson = """
        [{"ticker":"MARKET","source":"rss","title":"Fed holds rates","url":"https://example.com/1","published_at":100,"fetched_at":120}]
        """.data(using: .utf8)!
        let items = try JSONDecoder().decode([NewsHeadlineItem].self, from: hJson)
        XCTAssertEqual(items.count, 1)
        XCTAssertEqual(items[0].ticker, "MARKET")
        XCTAssertEqual(items[0].source, "rss")
    }

    func testDecodeOptionsAndSidebarSections() throws {
        let cfgJson = """
        {"enabled":true,"provider":"yahoo","interval_sec":1800,"max_tickers_per_run":15,"only_during_market_hours":true}
        """.data(using: .utf8)!
        let cfg = try JSONDecoder().decode(OptionsConfigSnapshot.self, from: cfgJson)
        XCTAssertTrue(cfg.enabled)
        XCTAssertEqual(cfg.provider, "yahoo")
        XCTAssertEqual(cfg.intervalSec, 1800)

        let snapJson = """
        [{"ticker":"NVDA","provider":"yahoo","snapshot_time":1798400000,"expiry_time":1799000000,"underlying_price":135.0,"call_volume":42100,"put_volume":19800,"call_oi":120500,"put_oi":88400,"put_call_ratio":0.47,"atm_iv":0.382}]
        """.data(using: .utf8)!
        let snaps = try JSONDecoder().decode([OptionsSnapshotItem].self, from: snapJson)
        XCTAssertEqual(snaps.count, 1)
        XCTAssertEqual(snaps[0].callVolume, 42100)
        XCTAssertEqual(snaps[0].putCallRatio, 0.47, accuracy: 1e-6)

        // Every SidebarTab must appear in exactly one SidebarSection.
        let grouped = SidebarSection.allCases.flatMap(\.tabs)
        XCTAssertEqual(grouped.count, SidebarTab.allCases.count)
        XCTAssertEqual(Set(grouped), Set(SidebarTab.allCases))

        let schedJson = """
        {
          "active_window_enabled": true,
          "active_window_start_et": "05:00",
          "active_window_end_et": "19:00",
          "active_window_weekdays_only": true,
          "in_active_window": true,
          "tier1_enabled": true, "tier1_interval_sec": 300,
          "tier2_enabled": true, "tier2_interval_sec": 3600,
          "tier3_am_enabled": true, "tier3_am_et": "08:30",
          "tier3_mid_enabled": true, "tier3_mid_et": "13:00",
          "news_schedule_enabled": true, "news_interval_sec": 3600,
          "options_enabled": true, "options_interval_sec": 1800,
          "llm_schedule_enabled": true, "llm_interval_sec": 3600,
          "publish_enabled": false, "publish_interval_sec": 1200
        }
        """.data(using: .utf8)!
        let sched = try JSONDecoder().decode(ScheduleConfigSnapshot.self, from: schedJson)
        XCTAssertTrue(sched.activeWindowEnabled)
        XCTAssertEqual(sched.activeWindowStartEt, "05:00")
        XCTAssertEqual(sched.activeWindowEndEt, "19:00")
        XCTAssertTrue(sched.activeWindowWeekdaysOnly)
        XCTAssertEqual(sched.inActiveWindow, true)
        XCTAssertEqual(sched.tier3AmEt, "08:30")
        XCTAssertEqual(sched.tier3MidEt, "13:00")
        XCTAssertEqual(sched.tier1IntervalSec, 300)
        XCTAssertTrue(sched.tier3AmEnabled)
        XCTAssertTrue(sched.tier3MidEnabled)
    }

    func testDaemonManagerBinaryResolution() throws {
        let tmp = FileManager.default.temporaryDirectory.appendingPathComponent("quantariat_dm_\(UUID().uuidString)")
        let helpers = tmp.appendingPathComponent("Contents/Helpers")
        try FileManager.default.createDirectory(at: helpers, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: tmp) }

        let fakeBin = helpers.appendingPathComponent("quantariat")
        try Data("#!/bin/sh\n".utf8).write(to: fakeBin)
        try FileManager.default.setAttributes([.posixPermissions: 0o755], ofItemAtPath: fakeBin.path)

        let resolved = DaemonManager.resolveDaemonBinary(bundleURL: tmp)
        XCTAssertEqual(resolved, fakeBin.path)
        XCTAssertTrue(DaemonManager.isLocalEndpoint("http://127.0.0.1:1234"))
        XCTAssertTrue(DaemonManager.isLocalEndpoint("http://localhost:1234"))
        XCTAssertFalse(DaemonManager.isLocalEndpoint("http://192.168.1.50:1234"))
    }
}

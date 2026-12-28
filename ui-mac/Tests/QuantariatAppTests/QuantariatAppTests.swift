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
          "agy_enabled": true,
          "agy_path": "agy",
          "agy_found": true,
          "agy_resolved_path": "/Users/harsh/.local/bin/agy",
          "claude_enabled": false,
          "claude_path": "claude",
          "claude_found": false,
          "claude_resolved_path": ""
        }
        """.data(using: .utf8)!

        let decoded = try JSONDecoder().decode(LlmConfigSnapshot.self, from: json)
        XCTAssertTrue(decoded.agyEnabled)
        XCTAssertTrue(decoded.agyFound)
        XCTAssertFalse(decoded.claudeEnabled)
        XCTAssertEqual(decoded.llmMode, "consensus")
        XCTAssertEqual(decoded.agyResolvedPath, "/Users/harsh/.local/bin/agy")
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
        {"max_pct_per_stock":0.10,"min_order_dollars":250,"max_hold_hours":72,"paper_slippage_bps":15,"include_tsx":true}
        """.data(using: .utf8)!
        let risk = try JSONDecoder().decode(RiskConfigSnapshot.self, from: rJson)
        XCTAssertEqual(risk.maxHoldHours, 72)
        XCTAssertTrue(risk.includeTsx)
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
    }
}

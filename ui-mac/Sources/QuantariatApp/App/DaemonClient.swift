import Foundation

public enum DaemonClientError: Error, LocalizedError {
    case socketCreateFailed
    case connectFailed(String)
    case invalidResponse
    case httpError(Int, String)

    public var errorDescription: String? {
        switch self {
        case .socketCreateFailed:
            return "Failed to create Unix domain socket"
        case .connectFailed(let path):
            return "Daemon not reachable at \(path)"
        case .invalidResponse:
            return "Invalid HTTP response from daemon"
        case .httpError(let code, let body):
            return "Daemon returned HTTP \(code): \(body)"
        }
    }
}

public struct DaemonClient: Sendable {
    public let socketPath: String

    public static var defaultSocketPath: String {
        let home = FileManager.default.homeDirectoryForCurrentUser.path
        return "\(home)/Library/Application Support/Quantariat/quantariat.sock"
    }

    public init(socketPath: String = DaemonClient.defaultSocketPath) {
        self.socketPath = socketPath
    }

    public func request(method: String, path: String, body: Data? = nil) throws -> (Int, Data) {
        var lastError: Error = DaemonClientError.connectFailed(socketPath)
        let retryDelaysUs: [useconds_t] = [50_000, 120_000, 0]

        for attempt in 0..<retryDelaysUs.count {
            let fd = Darwin.socket(AF_UNIX, SOCK_STREAM, 0)
            guard fd >= 0 else { throw DaemonClientError.socketCreateFailed }

            var noSigPipe: Int32 = 1
            _ = Darwin.setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &noSigPipe, socklen_t(MemoryLayout<Int32>.size))
            var rcvTv = timeval(tv_sec: 10, tv_usec: 0)
            var sndTv = timeval(tv_sec: 5, tv_usec: 0)
            _ = Darwin.setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &rcvTv, socklen_t(MemoryLayout<timeval>.size))
            _ = Darwin.setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &sndTv, socklen_t(MemoryLayout<timeval>.size))

            var addr = sockaddr_un()
            addr.sun_family = sa_family_t(AF_UNIX)
            let bytes = Array(socketPath.utf8)
            guard bytes.count < MemoryLayout.size(ofValue: addr.sun_path) else {
                Darwin.close(fd)
                throw DaemonClientError.connectFailed(socketPath)
            }
            withUnsafeMutableBytes(of: &addr.sun_path) { raw in
                for (idx, b) in bytes.enumerated() {
                    raw[idx] = b
                }
                raw[bytes.count] = 0
            }

            let connectRes = withUnsafePointer(to: &addr) { ptr in
                ptr.withMemoryRebound(to: sockaddr.self, capacity: 1) { sockPtr in
                    Darwin.connect(fd, sockPtr, socklen_t(MemoryLayout<sockaddr_un>.size))
                }
            }
            if connectRes != 0 {
                let err = errno
                Darwin.close(fd)
                lastError = DaemonClientError.connectFailed(socketPath)
                let transient = (err == EAGAIN || err == EINTR || err == ECONNREFUSED || err == ENOENT)
                if transient && attempt + 1 < retryDelaysUs.count {
                    usleep(retryDelaysUs[attempt])
                    continue
                }
                throw lastError
            }

            defer { Darwin.close(fd) }

            let payload = body ?? Data()
            var header = "\(method) \(path) HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n"
            if !payload.isEmpty {
                header += "Content-Type: application/json\r\nContent-Length: \(payload.count)\r\n"
            }
            header += "\r\n"

            var reqData = Data(header.utf8)
            reqData.append(payload)
            reqData.withUnsafeBytes { raw in
                guard let base = raw.baseAddress else { return }
                var written = 0
                while written < raw.count {
                    let w = Darwin.write(fd, base.advanced(by: written), raw.count - written)
                    if w < 0 {
                        if errno == EINTR { continue }
                        break
                    }
                    if w == 0 { break }
                    written += w
                }
            }

            var responseData = Data()
            var buffer = [UInt8](repeating: 0, count: 8192)
            while true {
                let n = Darwin.read(fd, &buffer, buffer.count)
                if n < 0 && errno == EINTR { continue }
                if n <= 0 { break }
                responseData.append(buffer, count: n)
            }

            do {
                return try Self.parseHttpResponse(responseData)
            } catch {
                lastError = error
                if attempt + 1 < retryDelaysUs.count {
                    usleep(retryDelaysUs[attempt])
                    continue
                }
                throw error
            }
        }
        throw lastError
    }

    public static func parseHttpResponse(_ raw: Data) throws -> (Int, Data) {
        let separator = Data("\r\n\r\n".utf8)
        guard let range = raw.range(of: separator) else {
            throw DaemonClientError.invalidResponse
        }
        let headerData = raw.subdata(in: 0..<range.lowerBound)
        let bodyData = raw.subdata(in: range.upperBound..<raw.count)
        guard let headerStr = String(data: headerData, encoding: .utf8),
              let firstLine = headerStr.components(separatedBy: "\r\n").first else {
            throw DaemonClientError.invalidResponse
        }
        let parts = firstLine.split(separator: " ")
        guard parts.count >= 2, let code = Int(parts[1]) else {
            throw DaemonClientError.invalidResponse
        }
        return (code, bodyData)
    }

    public func fetchStatus() throws -> DaemonStatus { try get("/status") }
    public func fetchJobs() throws -> [JobItem] { try get("/jobs") }
    public func fetchAlgos() throws -> [AlgoItem] { try get("/algos") }
    public func fetchShortlist() throws -> [ShortlistItem] { try get("/shortlist") }
    public func fetchLedger() throws -> LedgerSnapshot { try get("/ledger") }
    public func fetchUniverse() throws -> [UniverseItem] { try get("/universe") }
    public func fetchConfigBundle() throws -> (LlmConfigSnapshot, RiskConfigSnapshot, PublishConfigSnapshot) {
        let (code, data) = try request(method: "GET", path: "/config")
        guard (200..<300).contains(code) else {
            throw DaemonClientError.httpError(code, String(data: data, encoding: .utf8) ?? "")
        }
        let dec = JSONDecoder()
        return (
            try dec.decode(LlmConfigSnapshot.self, from: data),
            try dec.decode(RiskConfigSnapshot.self, from: data),
            try dec.decode(PublishConfigSnapshot.self, from: data)
        )
    }
    public func fetchConfig() throws -> LlmConfigSnapshot { try get("/config") }
    public func fetchRiskConfig() throws -> RiskConfigSnapshot { try get("/config") }
    public func fetchPublishConfig() throws -> PublishConfigSnapshot { try get("/config") }
    public func fetchSecretsStatus() throws -> SecretsStatusResponse { try get("/secrets/status") }
    public func fetchLogs() throws -> [String] { try get("/logs") }

    public func fetchNewsConfig() throws -> NewsConfigSnapshot { try get("/config/news") }

    public func saveNewsConfig(_ req: NewsConfigSnapshot) throws -> NewsConfigSnapshot {
        let body = try JSONEncoder().encode(req)
        return try post("/config/news", payload: body)
    }

    public func fetchNews(ticker: String? = nil) throws -> [NewsHeadlineItem] {
        if let t = ticker?.trimmingCharacters(in: .whitespacesAndNewlines), !t.isEmpty {
            return try get("/news?ticker=\(t.uppercased())")
        }
        return try get("/news")
    }

    public func testRssFeed(url: String) throws -> RssTestResponse {
        let body = try JSONSerialization.data(withJSONObject: ["url": url])
        return try post("/news/test", payload: body)
    }

    public func fetchOptions() throws -> [OptionsSnapshotItem] { try get("/options") }

    public func fetchOptionsConfig() throws -> OptionsConfigSnapshot { try get("/config/options") }

    public func saveOptionsConfig(_ req: OptionsConfigSnapshot) throws -> OptionsConfigSnapshot {
        let body = try JSONEncoder().encode(req)
        return try post("/config/options", payload: body)
    }

    public func fetchScheduleConfig() throws -> ScheduleConfigSnapshot { try get("/config/schedule") }

    public func saveScheduleConfig(_ req: ScheduleConfigSnapshot) throws -> ScheduleConfigSnapshot {
        let body = try JSONEncoder().encode(req)
        return try post("/config/schedule", payload: body)
    }

    public func savePublishConfig(_ req: PublishConfigSnapshot) throws -> PublishConfigSnapshot {
        let body = try JSONEncoder().encode(req)
        return try post("/config/publish", payload: body)
    }

    public func saveLlmConfig(_ req: LlmConfigUpdateRequest) throws -> LlmConfigSnapshot {
        let body = try JSONEncoder().encode(req)
        return try post("/config/llm", payload: body)
    }

    public func fetchLmStudioModels(endpoint: String? = nil) throws -> LmStudioModelsResponse {
        if let ep = endpoint?.trimmingCharacters(in: .whitespacesAndNewlines), !ep.isEmpty,
           let encoded = ep.addingPercentEncoding(withAllowedCharacters: .urlQueryAllowed) {
            return try get("/llm/lmstudio/models?endpoint=\(encoded)")
        }
        return try get("/llm/lmstudio/models")
    }

    public func startLmStudioServer(endpoint: String) throws -> LmStudioModelsResponse {
        let body = try JSONSerialization.data(withJSONObject: ["endpoint": endpoint])
        return try post("/llm/lmstudio/server/start", payload: body)
    }

    public func stopLmStudioServer(endpoint: String) throws -> LmStudioModelsResponse {
        let body = try JSONSerialization.data(withJSONObject: ["endpoint": endpoint])
        return try post("/llm/lmstudio/server/stop", payload: body)
    }

    public func runBacktest(_ req: BacktestRunRequest) throws -> BacktestRunResponse {
        let body = try JSONEncoder().encode(req)
        return try post("/backtest/run", payload: body)
    }

    public func fetchLatestBacktest() throws -> BacktestLatestResponse {
        try get("/backtest/latest")
    }

    public func saveRiskConfig(_ req: RiskConfigSnapshot) throws -> RiskConfigSnapshot {
        let body = try JSONEncoder().encode(req)
        return try post("/config/risk", payload: body)
    }

    public func addTickers(_ tickers: String, tier: String) throws -> SimpleOkResponse {
        let body = try JSONSerialization.data(withJSONObject: ["tickers": tickers, "tier": tier])
        return try post("/universe", payload: body)
    }

    public func removeTicker(_ ticker: String) throws -> SimpleOkResponse {
        let (code, data) = try request(method: "DELETE", path: "/universe/\(ticker)")
        guard (200..<300).contains(code) else {
            throw DaemonClientError.httpError(code, String(data: data, encoding: .utf8) ?? "")
        }
        return try JSONDecoder().decode(SimpleOkResponse.self, from: data)
    }

    public func refreshUniverse() throws -> SimpleOkResponse {
        try post("/universe/refresh", payload: Data())
    }

    public func importUniverseCsv(_ csvText: String, mode: String) throws -> SimpleOkResponse {
        let body = try JSONSerialization.data(withJSONObject: ["csv": csvText, "mode": mode])
        return try post("/universe/import", payload: body)
    }

    public func applyUniversePreset(_ preset: String) throws -> SimpleOkResponse {
        let body = try JSONSerialization.data(withJSONObject: ["preset": preset])
        return try post("/universe/preset", payload: body)
    }

    public func adjustPaperCash(delta: Double) throws -> SimpleOkResponse {
        let body = try JSONSerialization.data(withJSONObject: ["delta": delta])
        return try post("/ledger/paper/adjust", payload: body)
    }

    public func resetPaperAccount(startingCash: Double) throws -> SimpleOkResponse {
        let body = try JSONSerialization.data(withJSONObject: ["starting_cash": startingCash])
        return try post("/ledger/paper/reset", payload: body)
    }

    public func updateAlgo(id: String, enabled: Bool, weight: Double) throws -> SimpleOkResponse {
        let body = try JSONSerialization.data(withJSONObject: ["enabled": enabled, "weight": weight])
        return try post("/algos/\(id)", payload: body)
    }

    public func runJob(id: String) throws -> SimpleOkResponse {
        try post("/jobs/\(id)/run", payload: Data())
    }

    public func killJob(pid: Int) throws -> SimpleOkResponse {
        try post("/jobs/\(pid)/kill", payload: Data())
    }

    public func fetchJobLog(pid: Int) throws -> JobLogResponse {
        try get("/jobs/\(pid)/log")
    }

    public func clearFinishedJobs() throws -> SimpleOkResponse {
        try post("/jobs/clear", payload: Data())
    }

    public func clearEvaluations() throws -> SimpleOkResponse {
        try post("/evaluations/clear", payload: Data())
    }

    public func clearLogs() throws -> SimpleOkResponse {
        try post("/logs/clear", payload: Data())
    }

    public func setPaused(_ paused: Bool) throws -> SimpleOkResponse {
        try post(paused ? "/daemon/pause" : "/daemon/resume", payload: Data())
    }

    public func saveSecret(key: String, value: String) throws -> SimpleOkResponse {
        let body = try JSONSerialization.data(withJSONObject: ["key": key, "value": value])
        return try post("/secrets", payload: body)
    }

    private func get<T: Decodable>(_ path: String) throws -> T {
        let (code, data) = try request(method: "GET", path: path)
        guard (200..<300).contains(code) else {
            throw DaemonClientError.httpError(code, String(data: data, encoding: .utf8) ?? "")
        }
        return try JSONDecoder().decode(T.self, from: data)
    }

    private func post<T: Decodable>(_ path: String, payload: Data) throws -> T {
        let (code, data) = try request(method: "POST", path: path, body: payload)
        guard (200..<300).contains(code) else {
            throw DaemonClientError.httpError(code, String(data: data, encoding: .utf8) ?? "")
        }
        return try JSONDecoder().decode(T.self, from: data)
    }
}

import Foundation

public struct MarketSessionStatus: Codable, Equatable, Identifiable, Sendable {
    public var id: String { exchange }
    public let exchange: String
    public let session: String
    public let isOpen: Bool
    public let isRegular: Bool
    public let detail: String

    enum CodingKeys: String, CodingKey {
        case exchange, session, detail
        case isOpen = "is_open"
        case isRegular = "is_regular"
    }
}

public struct DaemonStatus: Codable, Equatable, Sendable {
    public let running: Bool
    public let paused: Bool
    public let brokerMode: String
    public let cashAvailable: Double
    public let equityTotal: Double
    public let universeCount: Int
    public let barCount: Int
    public let evaluationCount: Int
    public let openPositions: Int
    public let tradesCount: Int
    public let rscriptOk: Bool
    public let rscriptVersion: String
    public let maxPctPerStock: Double
    public let minOrderDollars: Double
    public let minHoldHours: Int?
    public let maxHoldHours: Int
    public let llmMode: String
    public let primaryProvider: String
    public let blockClosedMarketTrades: Bool?
    public let easternTime: String?
    public let marketHours: [MarketSessionStatus]?

    enum CodingKeys: String, CodingKey {
        case running, paused
        case brokerMode = "broker_mode"
        case cashAvailable = "cash_available"
        case equityTotal = "equity_total"
        case universeCount = "universe_count"
        case barCount = "bar_count"
        case evaluationCount = "evaluation_count"
        case openPositions = "open_positions"
        case tradesCount = "trades_count"
        case rscriptOk = "rscript_ok"
        case rscriptVersion = "rscript_version"
        case maxPctPerStock = "max_pct_per_stock"
        case minOrderDollars = "min_order_dollars"
        case minHoldHours = "min_hold_hours"
        case maxHoldHours = "max_hold_hours"
        case llmMode = "llm_mode"
        case primaryProvider = "primary_provider"
        case blockClosedMarketTrades = "block_closed_market_trades"
        case easternTime = "eastern_time"
        case marketHours = "market_hours"
    }
}

public struct JobItem: Codable, Identifiable, Equatable, Sendable {
    public let id: Int64
    public let jobName: String
    public let pid: Int
    public let startedAt: Int64
    public let finishedAt: Int64
    public let exitCode: Int
    public let status: String
    public let summary: String
    public let hasLog: Bool?

    enum CodingKeys: String, CodingKey {
        case id, pid, status, summary
        case jobName = "job_name"
        case startedAt = "started_at"
        case finishedAt = "finished_at"
        case exitCode = "exit_code"
        case hasLog = "has_log"
    }
}

public struct AlgoItem: Codable, Identifiable, Equatable, Sendable {
    public let id: String
    public let name: String
    public let path: String?
    public let horizon: String
    public let weight: Double
    public let enabled: Bool
}

public struct ShortlistItem: Codable, Identifiable, Equatable, Sendable {
    public var id: String { "\(ticker)-\(evalTime)" }
    public let ticker: String
    public let evalTime: Int64
    public let score: Double
    public let confidence: Double
    public let verdict: String
    public let consensusPct: Double
    public let gkyzVol: Double
    public let ouHalfLife: Double
    public let amihudShock: Double
    public let permEntropy: Double
    public let note: String

    enum CodingKeys: String, CodingKey {
        case ticker, score, confidence, verdict, note
        case evalTime = "eval_time"
        case consensusPct = "consensus_pct"
        case gkyzVol = "gkyz_vol"
        case ouHalfLife = "ou_half_life"
        case amihudShock = "amihud_shock"
        case permEntropy = "perm_entropy"
    }
}

public struct PositionItem: Codable, Identifiable, Equatable, Sendable {
    public let id: Int64
    public let ticker: String
    public let broker: String
    public let qty: Double
    public let avgEntry: Double
    public let openedAt: Int64
    public let stopPrice: Double
    public let targetPrice: Double

    enum CodingKeys: String, CodingKey {
        case id, ticker, broker, qty
        case avgEntry = "avg_entry"
        case openedAt = "opened_at"
        case stopPrice = "stop_price"
        case targetPrice = "target_price"
    }
}

public struct TradeItem: Codable, Identifiable, Equatable, Sendable {
    public var id: String { "\(t)-\(ticker)-\(side)-\(qty)" }
    public let t: Int64
    public let ticker: String
    public let side: String
    public let broker: String
    public let qty: Double
    public let price: Double
    public let fee: Double
    public let isPaper: Bool

    enum CodingKeys: String, CodingKey {
        case t, ticker, side, broker, qty, price, fee
        case isPaper = "is_paper"
    }
}

public struct LedgerSnapshot: Codable, Equatable, Sendable {
    public let activeMode: String
    public let cashAvailable: Double
    public let equityTotal: Double
    public let lastBrokerSyncAt: Int64
    public let lastSyncDrift: Double
    public let positions: [PositionItem]
    public let trades: [TradeItem]

    enum CodingKeys: String, CodingKey {
        case positions, trades
        case activeMode = "active_mode"
        case cashAvailable = "cash_available"
        case equityTotal = "equity_total"
        case lastBrokerSyncAt = "last_broker_sync_at"
        case lastSyncDrift = "last_sync_drift"
    }
}

public struct SecretsStatusResponse: Codable, Equatable, Sendable {
    public let backend: String
    public let keys: [String: String]
}

public struct SimpleOkResponse: Codable, Equatable, Sendable {
    public let ok: Bool
    public let error: String?
}

public struct JobLogResponse: Codable, Equatable, Sendable {
    public let pid: Int
    public let output: String
}

public struct LlmConfigSnapshot: Codable, Equatable, Sendable {
    public var llmMode: String
    public var primaryProvider: String
    public var traderModel: String?
    public var reducedLlmOffHours: Bool?
    public var agyEnabled: Bool
    public var agyPath: String
    public var agyFound: Bool
    public var agyResolvedPath: String
    public var agyModels: [String]?
    public var claudeEnabled: Bool
    public var claudePath: String
    public var claudeFound: Bool
    public var claudeResolvedPath: String
    public var claudeModels: [String]?
    public var lmstudioEnabled: Bool?
    public var lmstudioEndpoint: String?
    public var lmstudioModels: [String]?

    enum CodingKeys: String, CodingKey {
        case llmMode = "llm_mode"
        case primaryProvider = "primary_provider"
        case traderModel = "trader_model"
        case reducedLlmOffHours = "reduced_llm_off_hours"
        case agyEnabled = "agy_enabled"
        case agyPath = "agy_path"
        case agyFound = "agy_found"
        case agyResolvedPath = "agy_resolved_path"
        case agyModels = "agy_models"
        case claudeEnabled = "claude_enabled"
        case claudePath = "claude_path"
        case claudeFound = "claude_found"
        case claudeResolvedPath = "claude_resolved_path"
        case claudeModels = "claude_models"
        case lmstudioEnabled = "lmstudio_enabled"
        case lmstudioEndpoint = "lmstudio_endpoint"
        case lmstudioModels = "lmstudio_models"
    }
}

public struct LlmConfigUpdateRequest: Codable, Sendable {
    public let agyEnabled: Bool
    public let agyPath: String
    public let agyModels: [String]
    public let claudeEnabled: Bool
    public let claudePath: String
    public let claudeModels: [String]
    public let lmstudioEnabled: Bool
    public let lmstudioEndpoint: String
    public let lmstudioModels: [String]
    public let llmMode: String
    public let primaryProvider: String
    public let traderModel: String
    public let reducedLlmOffHours: Bool

    enum CodingKeys: String, CodingKey {
        case agyEnabled = "agy_enabled"
        case agyPath = "agy_path"
        case agyModels = "agy_models"
        case claudeEnabled = "claude_enabled"
        case claudePath = "claude_path"
        case claudeModels = "claude_models"
        case lmstudioEnabled = "lmstudio_enabled"
        case lmstudioEndpoint = "lmstudio_endpoint"
        case lmstudioModels = "lmstudio_models"
        case llmMode = "llm_mode"
        case primaryProvider = "primary_provider"
        case traderModel = "trader_model"
        case reducedLlmOffHours = "reduced_llm_off_hours"
    }
}

public struct LmStudioModelInfo: Codable, Identifiable, Equatable, Sendable {
    public let id: String
    public let displayName: String
    public let loaded: Bool
    public let quantization: String

    enum CodingKeys: String, CodingKey {
        case id, loaded, quantization
        case displayName = "display_name"
    }
}

public struct LmStudioModelsResponse: Codable, Equatable, Sendable {
    public let ok: Bool
    public let endpoint: String
    public let serverReachable: Bool
    public let source: String
    public let models: [LmStudioModelInfo]
    public let error: String

    enum CodingKeys: String, CodingKey {
        case ok, endpoint, source, models, error
        case serverReachable = "server_reachable"
    }
}

public struct UniverseItem: Codable, Identifiable, Equatable, Sendable {
    public var id: String { ticker }
    public let ticker: String
    public let exchange: String
    public let tier: String
    public let avgDollarVol: Double
    public let active: Bool
    public let lastPolledAt: Int64

    enum CodingKeys: String, CodingKey {
        case ticker, exchange, tier, active
        case avgDollarVol = "avg_dollar_vol"
        case lastPolledAt = "last_polled_at"
    }
}

public struct RiskConfigSnapshot: Codable, Equatable, Sendable {
    public var maxPctPerStock: Double
    public var minOrderDollars: Double
    public var minHoldHours: Int?
    public var maxHoldHours: Int
    public var paperSlippageBps: Double
    public var includeTsx: Bool
    public var minGkyzVol: Double?
    public var maxOpenPositions: Int?
    public var maxNewBuysPerDay: Int?
    public var buyEnterThreshold: Double?
    public var blockClosedMarketTrades: Bool?
    public var universeSource: String?

    enum CodingKeys: String, CodingKey {
        case maxPctPerStock = "max_pct_per_stock"
        case minOrderDollars = "min_order_dollars"
        case minHoldHours = "min_hold_hours"
        case maxHoldHours = "max_hold_hours"
        case paperSlippageBps = "paper_slippage_bps"
        case includeTsx = "include_tsx"
        case minGkyzVol = "min_gkyz_vol"
        case maxOpenPositions = "max_open_positions"
        case maxNewBuysPerDay = "max_new_buys_per_day"
        case buyEnterThreshold = "buy_enter_threshold"
        case blockClosedMarketTrades = "block_closed_market_trades"
        case universeSource = "universe_source"
    }
}

public struct PublishConfigSnapshot: Codable, Equatable, Sendable {
    public var publishEnabled: Bool
    public var gitRepoPath: String
    public var publishSubfolder: String

    enum CodingKeys: String, CodingKey {
        case publishEnabled = "publish_enabled"
        case gitRepoPath = "git_repo_path"
        case publishSubfolder = "publish_subfolder"
    }
}

public struct NewsFeedEntry: Codable, Equatable, Identifiable, Sendable {
    public var id: String { url }
    public var url: String
    public var tag: String

    public init(url: String, tag: String = "") {
        self.url = url
        self.tag = tag
    }

    public init(from decoder: Decoder) throws {
        if let single = try? decoder.singleValueContainer(),
           let str = try? single.decode(String.self) {
            self.url = str
            self.tag = ""
            return
        }
        let container = try decoder.container(keyedBy: CodingKeys.self)
        self.url = try container.decode(String.self, forKey: .url)
        self.tag = (try? container.decodeIfPresent(String.self, forKey: .tag)) ?? ""
    }

    enum CodingKeys: String, CodingKey {
        case url, tag
    }
}

public struct NewsConfigSnapshot: Codable, Equatable, Sendable {
    public var yahooNewsEnabled: Bool
    public var rssEnabled: Bool
    public var rssFeeds: [NewsFeedEntry]
    public var includeGeneralMacro: Bool
    public var lookbackHours: Int
    public var maxHeadlinesPerTicker: Int
    public var maxMarketHeadlines: Int
    public var newsCharBudget: Int

    enum CodingKeys: String, CodingKey {
        case yahooNewsEnabled = "yahoo_news_enabled"
        case rssEnabled = "rss_enabled"
        case rssFeeds = "rss_feeds"
        case includeGeneralMacro = "include_general_macro"
        case lookbackHours = "lookback_hours"
        case maxHeadlinesPerTicker = "max_headlines_per_ticker"
        case maxMarketHeadlines = "max_market_headlines"
        case newsCharBudget = "news_char_budget"
    }
}

public struct NewsHeadlineItem: Codable, Equatable, Identifiable, Sendable {
    public var id: String { "\(ticker)-\(url)-\(publishedAt)" }
    public let ticker: String
    public let source: String
    public let title: String
    public let url: String
    public let publishedAt: Int64
    public let fetchedAt: Int64

    enum CodingKeys: String, CodingKey {
        case ticker, source, title, url
        case publishedAt = "published_at"
        case fetchedAt = "fetched_at"
    }
}

public struct RssTestResponse: Codable, Equatable, Sendable {
    public let ok: Bool
    public let itemCount: Int
    public let sampleTitles: [String]
    public let error: String

    enum CodingKeys: String, CodingKey {
        case ok, error
        case itemCount = "item_count"
        case sampleTitles = "sample_titles"
    }
}

public struct OptionsSnapshotItem: Codable, Equatable, Identifiable, Sendable {
    public var id: String { "\(ticker)-\(snapshotTime)" }
    public let ticker: String
    public let provider: String
    public let snapshotTime: Int64
    public let expiryTime: Int64
    public let underlyingPrice: Double
    public let callVolume: Int64
    public let putVolume: Int64
    public let callOi: Int64
    public let putOi: Int64
    public let putCallRatio: Double
    public let atmIv: Double

    enum CodingKeys: String, CodingKey {
        case ticker, provider
        case snapshotTime = "snapshot_time"
        case expiryTime = "expiry_time"
        case underlyingPrice = "underlying_price"
        case callVolume = "call_volume"
        case putVolume = "put_volume"
        case callOi = "call_oi"
        case putOi = "put_oi"
        case putCallRatio = "put_call_ratio"
        case atmIv = "atm_iv"
    }
}

public struct OptionsConfigSnapshot: Codable, Equatable, Sendable {
    public var enabled: Bool
    public var provider: String
    public var intervalSec: Int
    public var maxTickersPerRun: Int
    public var onlyDuringMarketHours: Bool

    enum CodingKeys: String, CodingKey {
        case enabled, provider
        case intervalSec = "interval_sec"
        case maxTickersPerRun = "max_tickers_per_run"
        case onlyDuringMarketHours = "only_during_market_hours"
    }
}

public struct ScheduleConfigSnapshot: Codable, Equatable, Sendable {
    public var activeWindowEnabled: Bool
    public var activeWindowStartEt: String
    public var activeWindowEndEt: String
    public var activeWindowWeekdaysOnly: Bool
    public var inActiveWindow: Bool?
    public var tier1Enabled: Bool
    public var tier1IntervalSec: Int
    public var tier2Enabled: Bool
    public var tier2IntervalSec: Int
    public var tier3AmEnabled: Bool
    public var tier3AmEt: String
    public var tier3MidEnabled: Bool
    public var tier3MidEt: String
    public var newsScheduleEnabled: Bool
    public var newsIntervalSec: Int
    public var optionsEnabled: Bool
    public var optionsIntervalSec: Int
    public var llmScheduleEnabled: Bool
    public var llmIntervalSec: Int
    public var publishEnabled: Bool
    public var publishIntervalSec: Int

    public init(
        activeWindowEnabled: Bool = true,
        activeWindowStartEt: String = "05:00",
        activeWindowEndEt: String = "19:00",
        activeWindowWeekdaysOnly: Bool = true,
        inActiveWindow: Bool? = nil,
        tier1Enabled: Bool,
        tier1IntervalSec: Int,
        tier2Enabled: Bool,
        tier2IntervalSec: Int,
        tier3AmEnabled: Bool,
        tier3AmEt: String,
        tier3MidEnabled: Bool,
        tier3MidEt: String,
        newsScheduleEnabled: Bool,
        newsIntervalSec: Int,
        optionsEnabled: Bool,
        optionsIntervalSec: Int,
        llmScheduleEnabled: Bool,
        llmIntervalSec: Int,
        publishEnabled: Bool,
        publishIntervalSec: Int
    ) {
        self.activeWindowEnabled = activeWindowEnabled
        self.activeWindowStartEt = activeWindowStartEt
        self.activeWindowEndEt = activeWindowEndEt
        self.activeWindowWeekdaysOnly = activeWindowWeekdaysOnly
        self.inActiveWindow = inActiveWindow
        self.tier1Enabled = tier1Enabled
        self.tier1IntervalSec = tier1IntervalSec
        self.tier2Enabled = tier2Enabled
        self.tier2IntervalSec = tier2IntervalSec
        self.tier3AmEnabled = tier3AmEnabled
        self.tier3AmEt = tier3AmEt
        self.tier3MidEnabled = tier3MidEnabled
        self.tier3MidEt = tier3MidEt
        self.newsScheduleEnabled = newsScheduleEnabled
        self.newsIntervalSec = newsIntervalSec
        self.optionsEnabled = optionsEnabled
        self.optionsIntervalSec = optionsIntervalSec
        self.llmScheduleEnabled = llmScheduleEnabled
        self.llmIntervalSec = llmIntervalSec
        self.publishEnabled = publishEnabled
        self.publishIntervalSec = publishIntervalSec
    }

    enum CodingKeys: String, CodingKey {
        case activeWindowEnabled = "active_window_enabled"
        case activeWindowStartEt = "active_window_start_et"
        case activeWindowEndEt = "active_window_end_et"
        case activeWindowWeekdaysOnly = "active_window_weekdays_only"
        case inActiveWindow = "in_active_window"
        case tier1Enabled = "tier1_enabled"
        case tier1IntervalSec = "tier1_interval_sec"
        case tier2Enabled = "tier2_enabled"
        case tier2IntervalSec = "tier2_interval_sec"
        case tier3AmEnabled = "tier3_am_enabled"
        case tier3AmEt = "tier3_am_et"
        case tier3MidEnabled = "tier3_mid_enabled"
        case tier3MidEt = "tier3_mid_et"
        case newsScheduleEnabled = "news_schedule_enabled"
        case newsIntervalSec = "news_interval_sec"
        case optionsEnabled = "options_enabled"
        case optionsIntervalSec = "options_interval_sec"
        case llmScheduleEnabled = "llm_schedule_enabled"
        case llmIntervalSec = "llm_interval_sec"
        case publishEnabled = "publish_enabled"
        case publishIntervalSec = "publish_interval_sec"
    }

    public init(from decoder: Decoder) throws {
        let c = try decoder.container(keyedBy: CodingKeys.self)
        activeWindowEnabled = try c.decodeIfPresent(Bool.self, forKey: .activeWindowEnabled) ?? true
        activeWindowStartEt = try c.decodeIfPresent(String.self, forKey: .activeWindowStartEt) ?? "05:00"
        activeWindowEndEt = try c.decodeIfPresent(String.self, forKey: .activeWindowEndEt) ?? "19:00"
        activeWindowWeekdaysOnly = try c.decodeIfPresent(Bool.self, forKey: .activeWindowWeekdaysOnly) ?? true
        inActiveWindow = try c.decodeIfPresent(Bool.self, forKey: .inActiveWindow)
        tier1Enabled = try c.decodeIfPresent(Bool.self, forKey: .tier1Enabled) ?? true
        tier1IntervalSec = try c.decodeIfPresent(Int.self, forKey: .tier1IntervalSec) ?? 300
        tier2Enabled = try c.decodeIfPresent(Bool.self, forKey: .tier2Enabled) ?? true
        tier2IntervalSec = try c.decodeIfPresent(Int.self, forKey: .tier2IntervalSec) ?? 3600
        tier3AmEnabled = try c.decodeIfPresent(Bool.self, forKey: .tier3AmEnabled) ?? true
        tier3AmEt = try c.decodeIfPresent(String.self, forKey: .tier3AmEt) ?? "08:30"
        tier3MidEnabled = try c.decodeIfPresent(Bool.self, forKey: .tier3MidEnabled) ?? true
        tier3MidEt = try c.decodeIfPresent(String.self, forKey: .tier3MidEt) ?? "13:00"
        newsScheduleEnabled = try c.decodeIfPresent(Bool.self, forKey: .newsScheduleEnabled) ?? true
        newsIntervalSec = try c.decodeIfPresent(Int.self, forKey: .newsIntervalSec) ?? 3600
        optionsEnabled = try c.decodeIfPresent(Bool.self, forKey: .optionsEnabled) ?? true
        optionsIntervalSec = try c.decodeIfPresent(Int.self, forKey: .optionsIntervalSec) ?? 1800
        llmScheduleEnabled = try c.decodeIfPresent(Bool.self, forKey: .llmScheduleEnabled) ?? true
        llmIntervalSec = try c.decodeIfPresent(Int.self, forKey: .llmIntervalSec) ?? 3600
        publishEnabled = try c.decodeIfPresent(Bool.self, forKey: .publishEnabled) ?? false
        publishIntervalSec = try c.decodeIfPresent(Int.self, forKey: .publishIntervalSec) ?? 1200
    }
}

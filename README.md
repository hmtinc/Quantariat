<p align="center">
  <img src="ui-mac/Sources/QuantariatApp/Resources/quantariat-icon-1024.png" alt="Quantariat" width="128" />
</p>

<h1 align="center">Quantariat</h1>

<p align="center">
  A local-first C++20 quantitative paper-trading engine, drop-in R algorithm runner, native macOS companion app, and static web snapshot publisher.
</p>

---

## What Is Quantariat?

Quantariat scans a configurable universe of US and Canadian equities (NASDAQ, NYSE, and TSX `.TO`), evaluates each stock through drop-in single-stock **R** algorithms, filters candidates with an optional local CLI **LLM Gate** (`agy` or `claude`), executes **paper trades** under strict risk guardrails in **CAD** (converting US equities via live Yahoo Finance `CAD=X` FX rates), and optionally publishes a strictly allowlisted, read-only monochrome web dashboard to a Git repository.

Key design principles:
- **Local-first:** Engine, SQLite database, R scripts, and SwiftUI macOS UI all run locally on your machine.
- **Paper trading only (default):** No live brokerage keys are required; paper executions track slippage/fees, realized/unrealized P&L, and hold durations.
- **Market-hours aware:** Tracks Eastern Time (`EST`/`EDT`) with DST and US/CA holidays — **NASDAQ 23/5**, **NYSE 09:30–16:00 ET**, and **TSX 09:30–16:00 ET**.
- **Public-safe publishing:** Published JSON snapshots are strictly allowlisted and screened so API keys, tokens, and raw LLM prompts are never written to Git.

---

## Repository Structure

```text
.
├── configs/
│   └── default.toml           # Default non-secret engine configuration
├── algos/                     # Drop-in single-stock R scripts (_template.R, signals, helpers)
├── engine/                    # C++20 engine, daemon, local Unix socket API, and CTest suite
├── ui-mac/                    # Native SwiftUI macOS app (packages the daemon + runtime files)
│   ├── build-app.sh           # Builds, bundles, and ad-hoc signs ui-mac/build/Quantariat.app
│   └── update-daemon.sh       # Fast-refresh helper for the bundled daemon binary
├── web/
│   └── index.html             # Monochrome read-only dashboard template copied on publish
├── default_tickers.csv        # Starter ticker list (Limited Default)
└── full_list.csv              # Curated NYSE / NASDAQ / TSX ticker universe (Full Default)
```

Runtime data is stored outside the repo at:
- **macOS:** `~/Library/Application Support/Quantariat/` (`quantariat.db`, `quantariat.sock`, `logs/`, `*_config.json`)
- **Linux:** `~/.local/share/quantariat/`

---

## Prerequisites

- **macOS 14+** (for the SwiftUI companion app; the C++ engine builds on macOS/Linux)
- **CMake 3.20+** and **Ninja** (or Xcode)
- **SQLite3**
- **R 4.x** (`Rscript` available on `PATH` — verified on startup)
- **Swift 5.10+ / Xcode Command Line Tools** (for `ui-mac/`)
- Optional: local **`agy`** (Google Antigravity CLI) or **`claude`** (Claude Code CLI) for the LLM Gate

---

## Building & Running Tests

### 1. Build the C++ Engine & Run CTest

```bash
cd engine
cmake -B build/debug -G Ninja
cmake --build build/debug -j 8
ctest --test-dir build/debug --output-on-failure
```

### 2. Run SwiftUI Tests & Package `Quantariat.app`

```bash
cd ui-mac
swift test
./build-app.sh
```

This produces a signed macOS app bundle at `ui-mac/build/Quantariat.app` containing the compiled `quantariat` daemon and runtime assets (`configs/`, `algos/`, `web/`, and ticker CSVs).

Launch the app:
```bash
open ui-mac/build/Quantariat.app
```

When opened, **Quantariat.app** prompts to start the local daemon if it isn't already running, and stops the managed daemon cleanly when you quit.

---

## Feature Setup Guides

### Universe Selection (`Universe` tab)
Choose one of three universe modes (persisted in `universe_config.json`):
- **Limited Default:** Loads `default_tickers.csv` from disk on daemon startup.
- **Full Default:** Loads `full_list.csv` (balanced NYSE, NASDAQ, and TSX `.TO` list) on daemon startup.
- **Custom:** Lets you add/remove individual tickers or import a CSV (**Merge** or **Overwrite**). In Custom mode, the SQLite database is the source of truth and is not overwritten on restart.

> **Note:** Manually adding or removing tickers switches the universe to `Custom` mode.

### Algorithms (`Algorithms (R)` tab)
- Every `.R` file in `algos/` (excluding helpers starting with `_`) is automatically discovered.
- Toggle scripts on/off, adjust their voting **weight**, or open them directly in **Finder** or **RStudio**.
- Use `algos/_template.R` as a starting point for new single-stock signals.

### News & Tagged RSS Feeds (`News` tab)
Quantariat pulls **both** per-stock news and general macro headlines, injected into the LLM Gate inside `<UNTRUSTED_NEWS_DATA>` tags (sanitized, truncated to 160 chars, and deduplicated):

1. **Sources & Prompt Limits:**
   - **Yahoo Finance News (per stock):** Queries recent headlines for each shortlisted ticker.
   - **Custom RSS Feeds:** Turn this toggle **ON** to fetch your configured RSS feeds (general news like Reuters, BBC, CBC, NYT, etc.).
   - **Include general `[MARKET]` macro headlines:** Routes RSS headlines that don't match a specific ticker to `[MARKET]` so macro/geopolitical news is preserved without crowding out stock news.
   - Tune **Lookback (hours)**, **Max / ticker**, **Max `[MARKET]` macro**, and **Prompt char budget** (round-robin enforced so top tickers don't starve others).
2. **Adding & Tagging RSS Feeds:**
   - Paste any `http://` or `https://` RSS feed URL and an optional readable **Tag** (e.g. `CBC Business`, `BBC World`).
   - Tagged headlines appear as `rss:<Tag>` in the LLM Gate prompt and cleanly as `<Tag>` in the **News** tab and published `index.html`.
   - Click **Test** on any feed row to verify it returns valid items.
   - Click **Save Settings** to persist to `news_config.json`.
3. **Refresh Schedule:**
   - Runs automatically **on daemon startup**, **every hour** (`news_interval_sec = 3600`), right before each **LLM Gate** run, and anytime via **Fetch News Now** (in the **News** tab or the menu bar dropdown).

### Options Flow (`Options` tab)
- Uses **Yahoo Finance (`v7/finance/options`)** behind an abstract `IOptionsSource` interface (no API key required; swappable to Polygon.io / ThetaData / Databento later).
- Polls nearest-expiry aggregate **call/put volume**, **open interest**, **put/call ratio**, and **ATM implied volatility** every **30 minutes** (`interval_sec = 1800`) for top shortlisted US tickers during regular US market hours (TSX `.TO` tickers are skipped cleanly).
- Snapshots under 24 hours old are injected inline into the **LLM Gate** shortlist prompt; trigger on-demand anytime via **Refresh Options Now** in the **Options** tab or menu bar dropdown.

### LLM Gate (`LLM Gate` tab)
Uses local CLI agents — **no API keys required**:
- Choose **1 active CLI provider** at a time: **`agy`** (Google Antigravity CLI) or **`claude`** (Claude Code CLI).
- Enable one or more models under your active provider:
  - **Single:** Only your selected `TRADER` model reviews the shortlist (1 call).
  - **Consensus:** Every enabled model votes independently; all must approve.
  - **Critic:** Your selected `TRADER` model proposes trades; all remaining enabled models act as skeptical critics and can veto (or fail-safe block).
- **Trader Model:** Pick which enabled model acts as the green `TRADER` in `Single` / `Critic` modes.
- **Reduced LLM gates in off hours:** Outside regular `09:30–16:00 ET` hours, drops to `single` mode using only your `TRADER` model and skips closed-exchange tickers to conserve quota.

> **Quota note:** R-script scans run 100% locally at zero cost. Running the LLM Gate consumes your personal quota on your AI service plan.

### Paper Trading, Market Hours & Risk Guardrails (`Broker & Risk` tab)
- Base currency is **CAD**; US tickers are converted using live Yahoo Finance `CAD=X` rates.
- Live exchange session pills show current Eastern Time status for **NASDAQ** (`OPEN` / `23/5` / `CLOSED`), **NYSE**, and **TSX**.
- Configurable guardrails (persisted in `risk_config.json`):
  - **Max % / Stock** and **Min Order ($)**
  - **Min Hold (hours)** (default `4` — blocks discretionary LLM sells until elapsed)
  - **Max Hold (hours)** (default `72` — automatic time-based exit)
  - **Paper Slippage (bps)**
  - **Include TSX (`.TO`) tickers**
  - **Block paper trades when exchange is closed** (when off, fills still execute against the latest Yahoo quote with a warning)
- Deposit, withdraw, or reset paper cash anytime while in `paper` mode.

> **Fractional vs. whole shares:** `PaperBroker` supports fractional shares for flexible sizing on smaller paper accounts. Future live broker adapters (`IBKR` / `Questrade`) must round down to **whole shares** (`floor(dollars / price)`), leave the remainder in cash, and skip orders where `qty < 1`.

### Auto-Publish Static Web Dashboard (`Publish` tab)
Quantariat can automatically commit and push a read-only monochrome snapshot (`index.html` + strictly allowlisted JSON files under `data/`) every **20 minutes** (`publish_interval_sec = 1200`).

1. **Configure Git authentication first:** Ensure your local Git client can run `git push` non-interactively (e.g., via an SSH deploy key or credential helper). Exact steps vary by Git provider.
2. **Set the target in the `Publish` tab:**
   - **Git Repo Path:** Local clone path (click **Browse…** to pick a folder).
   - **Subfolder:** Relative folder inside that repo where `index.html` and `data/` will be written.
   - Flip the **Auto-publish** toggle **ON** (auto-saves immediately) and click **Save Publish Config** if you edited the path or subfolder.
3. **Trigger manually anytime:** Click **Publish Now** in the **Publish** tab or **Publish Website Now** in the menu bar dropdown.

Published files (`data/`):
- `status.json`, `portfolio.json`, `evaluated.json`, `trades.json`, `llm_log.json`, `news_highlights.json`
- `index.html` displays CAD equity/cash/invested KPIs, total & unrealized profit, live USD/CAD FX rate, **EST/EDT** timestamps, live **Hold** duration & time remaining on open positions, collapsible sections, and **General News Highlights**.

---

## Default Schedule

Defined in [configs/default.toml](configs/default.toml):

| Job | Default Interval |
| --- | --- |
| `scan-tier1` | Every 5 minutes (`300s`) |
| `scan-tier2` | Every 1 hour (`3600s`) |
| `news-refresh` | On startup + every 1 hour (`3600s`) + manual |
| `options-refresh` | Every 30 minutes (`1800s`, US market hours) + manual |
| `llm-gate` | Every 1 hour (`3600s`, paper mode) |
| `publish` | Every 20 minutes (`1200s`, when enabled) |

---

## Menu Bar Utility

**Quantariat.app** installs a monochrome menu bar icon with quick actions:
- **Open Quantariat** / **Hide to Menu Bar** (dynamically shows only the relevant option)
- **Run Tier-1 Scan**
- **Fetch News Now**
- **Publish Website Now**
- **Quit Quantariat**

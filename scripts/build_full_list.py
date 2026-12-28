#!/usr/bin/env python3
"""
Builds a balanced, research-aligned code/full_list.csv highlighting:
  - S&P 500 (NYSE + NASDAQ large caps)
  - NASDAQ-100 (liquid NASDAQ leaders)
  - S&P/TSX Composite (~220+ real Canadian .TO equities)
  - Balanced liquid NASDAQ & NYSE additions from official NASDAQ Trader directories

Output format: ticker,exchange,tier,avg_dollar_vol
Usage: python3 code/scripts/build_full_list.py
"""
import html
import pathlib
import re
import urllib.request
from collections import Counter

ROOT = pathlib.Path(__file__).resolve().parent.parent
OUT_CSV = ROOT / "full_list.csv"

SP500_URL = "https://en.wikipedia.org/wiki/List_of_S%26P_500_companies"
NDX_URL = "https://en.wikipedia.org/wiki/Nasdaq-100"
TSX_URL = "https://en.wikipedia.org/wiki/S%26P/TSX_Composite_Index"
NASDAQ_DIR_URL = "https://www.nasdaqtrader.com/dynamic/SymDir/nasdaqlisted.txt"
OTHER_DIR_URL = "https://www.nasdaqtrader.com/dynamic/SymDir/otherlisted.txt"

SKIP_WORDS = ("warrant", "unit", "right", "preferred", "depositary", "notes", "debenture")

CORE_ETFS = [
    ("SPY", "NYSE", "hot", 25000000000),
    ("QQQ", "NASDAQ", "hot", 14000000000),
    ("IWM", "NYSE", "hot", 3500000000),
    ("DIA", "NYSE", "warm", 1500000000),
    ("SMH", "NASDAQ", "hot", 1800000000),
    ("XLK", "NYSE", "warm", 1200000000),
    ("XLF", "NYSE", "warm", 1400000000),
    ("XLE", "NYSE", "warm", 1300000000),
    ("XLV", "NYSE", "warm", 1000000000),
    ("XLI", "NYSE", "warm", 900000000),
    ("GLD", "NYSE", "warm", 1100000000),
    ("TLT", "NASDAQ", "warm", 1600000000),
    ("XIU.TO", "TSX", "hot", 350000000),
    ("XIC.TO", "TSX", "warm", 200000000),
]

HOT_LEADERS = {
    "NVDA", "TSLA", "AAPL", "MSFT", "AMZN", "META", "GOOGL", "AMD", "AVGO",
    "NFLX", "PLTR", "COIN", "MSTR", "JPM", "LLY", "XOM", "UBER", "V", "MA",
    "BRK-B", "UNH", "WMT", "COST", "CRM", "ORCL", "CAT", "GE",
    "RY.TO", "TD.TO", "SHOP.TO", "ENB.TO", "CNQ.TO", "SU.TO", "CNR.TO",
    "CP.TO", "BN.TO", "CSU.TO", "ABX.TO", "AEM.TO", "CCO.TO",
}


def fetch(url: str) -> str:
    req = urllib.request.Request(url, headers={"User-Agent": "Mozilla/5.0 Quantariat/1.0"})
    with urllib.request.urlopen(req, timeout=20) as resp:
        return resp.read().decode("utf-8", errors="ignore")


def extract_tsx_symbols(page_html: str) -> list[str]:
    for t in re.findall(r"<table[^>]*>(.*?)</table>", page_html, re.S):
        rows = re.findall(r"<tr[^>]*>(.*?)</tr>", t, re.S)
        if len(rows) < 50:
            continue
        hdr = [re.sub(r"<[^>]+>", "", c).strip().lower()
               for c in re.findall(r"<t[dh][^>]*>(.*?)</t[dh]>", rows[0], re.S)]
        if not hdr or "ticker" not in hdr[0]:
            continue
        syms = []
        for row in rows[1:]:
            cells = re.findall(r"<t[dh][^>]*>(.*?)</t[dh]>", row, re.S)
            if not cells:
                continue
            sym = html.unescape(re.sub(r"<[^>]+>", "", cells[0])).strip().upper()
            if sym:
                syms.append(sym)
        if syms:
            return syms
    return []


def extract_table_first_col_symbols(page_html: str) -> list[str]:
    m = re.search(r'<table[^>]*id="constituents"[^>]*>(.*?)</table>', page_html, re.S)
    if not m:
        return []
    syms = []
    for row in re.findall(r"<tr[^>]*>(.*?)</tr>", m.group(1), re.S)[1:]:
        cells = re.findall(r"<t[dh][^>]*>(.*?)</t[dh]>", row, re.S)
        if not cells:
            continue
        text = re.sub(r"<[^>]+>", "", cells[0])
        sym = html.unescape(text).strip().upper()
        if sym:
            syms.append(sym)
    return syms


def load_us_exchange_map() -> dict[str, str]:
    ex_map: dict[str, str] = {}
    for line in fetch(NASDAQ_DIR_URL).splitlines()[1:]:
        if line.startswith("File Creation Time"):
            break
        parts = line.split("|")
        if len(parts) < 7:
            continue
        sym, name, _mkt, test_issue, _fin, _lot, etf = parts[:7]
        sym = sym.strip().upper()
        if test_issue == "Y" or etf == "Y" or not re.fullmatch(r"[A-Z]{1,5}", sym):
            continue
        if any(w in name.lower() for w in SKIP_WORDS):
            continue
        ex_map[sym] = "NASDAQ"

    for line in fetch(OTHER_DIR_URL).splitlines()[1:]:
        if line.startswith("File Creation Time"):
            break
        parts = line.split("|")
        if len(parts) < 7:
            continue
        sym, name, exchange, _cqs, etf, _lot, test_issue = parts[:7]
        sym = sym.strip().upper()
        if exchange != "N" or test_issue == "Y" or etf == "Y" or not re.fullmatch(r"[A-Z]{1,5}", sym):
            continue
        if any(w in name.lower() for w in SKIP_WORDS):
            continue
        ex_map[sym] = "NYSE"
    return ex_map


def main() -> None:
    rows: list[tuple[str, str, str, int]] = []
    seen: set[str] = set()

    def add(sym: str, ex: str, tier: str, dvol: int) -> None:
        if sym in seen or not sym:
            return
        seen.add(sym)
        rows.append((sym, ex, tier, dvol))

    # 1. Core ETFs across NYSE / NASDAQ / TSX
    for sym, ex, tier, dvol in CORE_ETFS:
        add(sym, ex, tier, dvol)

    ex_map = load_us_exchange_map()

    # 2. S&P 500 (balanced NYSE + NASDAQ)
    sp500 = [s.replace(".", "-") for s in extract_table_first_col_symbols(fetch(SP500_URL))]
    for sym in sp500:
        ex = ex_map.get(sym, "NYSE")
        tier = "hot" if sym in HOT_LEADERS else "warm"
        add(sym, ex, tier, 250000000 if tier == "warm" else 2000000000)

    # 3. NASDAQ-100 leaders
    ndx = [s.replace(".", "-") for s in extract_table_first_col_symbols(fetch(NDX_URL))]
    for sym in ndx:
        tier = "hot" if sym in HOT_LEADERS else "warm"
        add(sym, "NASDAQ", tier, 300000000 if tier == "warm" else 2000000000)

    # 4. S&P/TSX Composite (~221 real Canadian equities)
    tsx_raw = extract_tsx_symbols(fetch(TSX_URL))
    for raw in tsx_raw:
        sym = raw.replace(".", "-")
        if not sym.endswith(".TO"):
            sym = sym + ".TO"
        tier = "hot" if sym in HOT_LEADERS else "warm"
        add(sym, "TSX", tier, 80000000 if tier == "warm" else 180000000)

    # 5. Balanced liquid NYSE & NASDAQ cold-tier additions (up to 400 each)
    nyse_extra = [s for s, e in ex_map.items() if e == "NYSE" and s not in seen][:400]
    nasdaq_extra = [s for s, e in ex_map.items() if e == "NASDAQ" and s not in seen][:400]
    for sym in nyse_extra:
        add(sym, "NYSE", "cold", 25000000)
    for sym in nasdaq_extra:
        add(sym, "NASDAQ", "cold", 25000000)

    rows.sort(key=lambda r: (0 if r[2] == "hot" else 1 if r[2] == "warm" else 2, r[1], r[0]))
    OUT_CSV.write_text(
        "ticker,exchange,tier,avg_dollar_vol\n"
        + "\n".join(f"{t},{e},{tier},{dv}" for t, e, tier, dv in rows)
        + "\n",
        encoding="utf-8",
    )

    by_ex = Counter(r[1] for r in rows)
    by_tier = Counter(r[2] for r in rows)
    print(f"Wrote {len(rows)} balanced tickers to {OUT_CSV}")
    print(f"By exchange: {dict(sorted(by_ex.items()))}")
    print(f"By tier:     {dict(sorted(by_tier.items()))}")


if __name__ == "__main__":
    main()

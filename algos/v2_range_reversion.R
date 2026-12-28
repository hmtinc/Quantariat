# @name: V2 Range Reversion
# @horizon: 1d
# @weight: 0.50
# @enabled: false
#
# Symmetric base-R port of trade-confidence v2 1d reversion scoring:
# 3rd-lowest low support & 3rd-highest high resistance over up to 56 bars,
# SMA10/SMA30 pullback distance, RSI(14), volume & ATR(14) regime. Disabled by
# default for A/B benchmarking alongside month_dip.R.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

clamp100 <- function(x) max(0, min(100, q_safe_num(x, 50)))

score_stock <- function(ticker, horizon, bars) {
  n <- nrow(bars)
  if (n < 35L) {
    lc <- if (n > 0L) q_safe_num(tail(bars$c, 1), 0) else 0
    return(list(
      score = 0, confidence = 0.1, side = "hold",
      stop = max(0, lc * 0.95), target = lc * 1.05,
      diagnostics = list(range_pos = 0.5, rsi14 = 50, score_0_100 = 50),
      note = "Insufficient bars (<35) for v2_range_reversion"
    ))
  }

  win_n <- min(n, 56L)
  w <- tail(bars, win_n)
  closes <- pmax(w$c, 1e-6)
  vols <- pmax(w$v, 0)
  lc <- tail(closes, 1)
  bar_move <- 0.025

  lows_sorted <- sort(w$l)
  highs_sorted <- sort(w$h, decreasing = TRUE)
  support <- min(lows_sorted[3L], lc * (1 - bar_move * 0.4))
  resistance <- max(highs_sorted[3L], lc * (1 + bar_move * 0.4))
  span <- resistance - support
  pos <- if (is.finite(span) && span > 1e-6) max(0, min(1, (lc - support) / span)) else 0.5

  sma10 <- mean(tail(closes, 10L))
  sma30 <- mean(tail(closes, 30L))
  rsi14 <- q_wilder_rsi(closes, 14L)
  atr14 <- q_atr(w, 14L)
  atr_pct <- if (lc > 1e-6) (atr14 / lc) * 100 else 0

  v20 <- mean(tail(vols, 20L))
  vol_ratio <- if (is.finite(v20) && v20 > 1e-6) mean(tail(vols, 5L)) / v20 else 1.0

  trend_up <- clamp100(50 + ((lc / sma10 - 1) + (sma10 / sma30 - 1)) * (12 / bar_move))
  rsi_up <- clamp100((rsi14 - 30) * 2.5)

  f_sr <- clamp100(100 - pos * 100)
  f_trend <- clamp100(100 - trend_up)
  f_mom <- clamp100(100 - rsi_up)
  f_vol <- clamp100(vol_ratio * 60)
  f_vola <- clamp100(100 - abs(atr_pct - bar_move * 70) * 60)

  score_0_100 <- 0.30 * f_sr + 0.25 * f_trend + 0.25 * f_mom + 0.10 * f_vol + 0.10 * f_vola
  raw <- (score_0_100 - 50) * 2
  # Keep borderline 48..52 scores strictly inside neutral [-4, +4]
  if (abs(raw) < 12) raw <- max(-4, min(4, raw / 3))

  score <- max(-100, min(100, raw))
  conf <- if (abs(score) > 5) min(0.90, 0.35 + min(0.50, abs(score) / 160)) else 0.20
  side <- if (score >= 22) "long" else if (score <= -22) "short" else "hold"

  stop_px <- max(0.01, support - 0.5 * max(atr14, lc * 0.01))
  target_px <- max(lc * 1.01, resistance)

  list(
    score = round(score, 2),
    confidence = round(conf, 3),
    side = side,
    stop = round(stop_px, 4),
    target = round(target_px, 4),
    diagnostics = list(
      range_pos = round(pos, 3),
      rsi14 = round(rsi14, 2),
      score_0_100 = round(score_0_100, 2),
      atr_pct = round(atr_pct, 3)
    ),
    note = sprintf("pos=%.0f%%, RSI14=%.1f, v2=%.1f/100", pos * 100, rsi14, score_0_100)
  )
}

q_run_algo(score_stock)

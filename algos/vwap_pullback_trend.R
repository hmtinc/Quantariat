# @name: VWAP Pullback Trend
# @horizon: 1d
# @weight: 1.00
# @enabled: true
#
# Bridges trend quality and tactical dip buying: computes rolling 20-bar and
# 60-bar dollar-weighted VWAP, firing bullish only on controlled pullbacks
# near VWAP_20 inside an intact institutional uptrend (VWAP_20 > VWAP_60).

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_stock <- function(ticker, horizon, bars) {
  n <- nrow(bars)
  lc <- if (n > 0L) q_safe_num(tail(bars$c, 1), 0) else 0
  atr14 <- q_atr(bars, 14L)
  if (!is.finite(atr14) || atr14 <= 1e-6) atr14 <- max(lc * 0.015, 0.01)

  if (n < 60L) {
    return(list(
      score = 0, confidence = 0.1, side = "hold",
      stop = max(0.01, lc - 2.0 * atr14), target = lc + 3.5 * atr14,
      diagnostics = list(z_vwap20 = 0, vwap_spread = 0),
      note = "Insufficient bars (<60) for vwap_pullback_trend"
    ))
  }

  w60 <- tail(bars, 60L)
  tp60 <- (w60$h + w60$l + w60$c) / 3
  v60 <- pmax(w60$v, 0)
  sv60 <- sum(v60)
  vwap60 <- if (sv60 > 1e-6) sum(tp60 * v60) / sv60 else mean(tp60)

  tp20 <- tail(tp60, 20L)
  v20 <- tail(v60, 20L)
  sv20 <- sum(v20)
  vwap20 <- if (sv20 > 1e-6) sum(tp20 * v20) / sv20 else mean(tp20)

  spread <- (vwap20 / max(vwap60, 1e-6)) - 1
  z_vwap20 <- (lc - vwap20) / max(atr14, 1e-6)
  hl <- max(w60$h[60L] - w60$l[60L], 1e-6)
  ibs <- (w60$c[60L] - w60$l[60L]) / hl

  raw <- 0
  # Bullish: intact VWAP uptrend + controlled pullback to/just below VWAP_20
  if (spread >= 0.01 && lc >= vwap60 * 0.985) {
    if (z_vwap20 >= -1.8 && z_vwap20 <= 0.35) {
      depth_bonus <- max(0, min(1, (0.35 - z_vwap20) / 1.8))
      trend_bonus <- min(1.0, spread / 0.06)
      stab_bonus <- if (ibs >= 0.35) 1.0 else 0.55
      raw <- (24 + 42 * depth_bonus + 22 * trend_bonus) * stab_bonus
    } else if (z_vwap20 > 0.35 && z_vwap20 <= 1.2) {
      raw <- 3.5
    }
  } else if (spread <= -0.01 && lc <= vwap60 * 1.015) {
    # Bearish: dead-cat bounce into falling VWAP_20 below VWAP_60
    if (z_vwap20 >= -0.35 && z_vwap20 <= 1.8) {
      bounce_bonus <- max(0, min(1, (z_vwap20 + 0.35) / 1.8))
      trend_bonus <- min(1.0, abs(spread) / 0.06)
      stab_bonus <- if (ibs <= 0.65) 1.0 else 0.55
      raw <- -(24 + 42 * bounce_bonus + 22 * trend_bonus) * stab_bonus
    } else if (z_vwap20 < -0.35 && z_vwap20 >= -1.2) {
      raw <- -3.5
    }
  }

  score <- max(-100, min(100, raw))
  conf <- if (abs(score) > 5) min(0.88, 0.38 + min(0.45, abs(score) / 160)) else 0.16
  side <- if (score >= 22) "long" else if (score <= -22) "short" else "hold"

  if (side == "short") {
    stop_px <- max(vwap20, lc) + 2.0 * atr14
    target_px <- max(0.01, lc - 3.5 * atr14)
  } else {
    stop_px <- max(0.01, min(vwap60, lc) - 1.8 * atr14)
    target_px <- lc + 3.5 * atr14
  }

  list(
    score = round(score, 2),
    confidence = round(conf, 3),
    side = side,
    stop = round(stop_px, 4),
    target = round(target_px, 4),
    diagnostics = list(
      z_vwap20 = round(z_vwap20, 3),
      vwap_spread = round(spread, 4),
      ibs = round(ibs, 3)
    ),
    note = sprintf("VWAP20/60=%+.1f%%, z20=%.2f ATR, IBS=%.2f", spread * 100, z_vwap20, ibs)
  )
}

q_run_algo(score_stock)

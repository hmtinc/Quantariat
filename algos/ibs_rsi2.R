# @name: IBS + RSI(2) Swing Reversion
# @horizon: 1d
# @weight: 0.65
# @enabled: true
#
# Short-horizon 1-3 day swing mean reversion combining 1-day/2-day Internal
# Bar Strength (IBS) with Wilder RSI(2) and ATR(14) volatility confidence.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_stock <- function(ticker, horizon, bars) {
  n <- nrow(bars)
  if (n < 16L) {
    lc <- if (n > 0L) q_safe_num(tail(bars$c, 1), 0) else 0
    return(list(
      score = 0, confidence = 0.1, side = "hold",
      stop = max(0, lc * 0.96), target = lc * 1.05,
      diagnostics = list(ibs1 = 0.5, ibs2 = 0.5, rsi2 = 50, atr_pct = 0),
      note = "Insufficient bars (<16) for ibs_rsi2"
    ))
  }

  closes <- pmax(bars$c, 1e-6)
  lc <- closes[n]
  bar_ibs <- function(idx) {
    rng <- bars$h[idx] - bars$l[idx]
    if (!is.finite(rng) || rng <= 1e-6) return(0.5)
    max(0, min(1, (closes[idx] - bars$l[idx]) / rng))
  }

  ibs1 <- bar_ibs(n)
  ibs2 <- mean(c(ibs1, bar_ibs(n - 1L)))
  rsi2 <- q_wilder_rsi(closes, 2L)
  atr14 <- q_atr(bars, 14L)
  atr_pct <- if (lc > 1e-6) atr14 / lc else 0

  if (!is.finite(atr14) || atr14 <= 1e-6 || atr_pct < 1e-4) {
    return(list(
      score = 0, confidence = 0.1, side = "hold",
      stop = max(0.01, lc * 0.97), target = lc * 1.03,
      diagnostics = list(ibs1 = round(ibs1, 3), ibs2 = round(ibs2, 3),
                         rsi2 = round(rsi2, 2), atr_pct = round(atr_pct, 4)),
      note = "Flat / dead range (atr_pct ~ 0)"
    ))
  }

  raw <- 0
  if (ibs1 < 0.20 && rsi2 < 15) {
    ibs_strength <- (0.20 - ibs1) / 0.20
    rsi_strength <- (15 - rsi2) / 15
    ibs2_bonus <- if (ibs2 < 0.30) 15 else 0
    raw <- 35 + 30 * ibs_strength + 25 * rsi_strength + ibs2_bonus
  } else if (ibs1 > 0.80 && rsi2 > 85) {
    ibs_strength <- (ibs1 - 0.80) / 0.20
    rsi_strength <- (rsi2 - 85) / 15
    ibs2_bonus <- if (ibs2 > 0.70) 15 else 0
    raw <- -(35 + 30 * ibs_strength + 25 * rsi_strength + ibs2_bonus)
  } else {
    # Non-firing neutral zone strictly within [-4, +4]
    raw <- max(-4, min(4, (0.5 - ibs1) * 6))
  }

  score <- max(-100, min(100, raw))
  # Scale confidence by atr_pct so ultra-dead ranges receive lower weight
  vol_scale <- max(0.35, min(1.0, atr_pct / 0.015))
  conf <- if (abs(score) > 5) min(0.92, (0.35 + min(0.55, abs(score) / 145)) * vol_scale) else 0.18
  side <- if (score >= 22) "long" else if (score <= -22) "short" else "hold"

  if (side == "short") {
    stop_px <- lc + 2.0 * atr14
    target_px <- max(0.01, lc - 2.5 * atr14)
  } else {
    stop_px <- max(0.01, lc - 2.0 * atr14)
    target_px <- lc + 2.5 * atr14
  }

  list(
    score = round(score, 2),
    confidence = round(conf, 3),
    side = side,
    stop = round(stop_px, 4),
    target = round(target_px, 4),
    diagnostics = list(
      ibs1 = round(ibs1, 3),
      ibs2 = round(ibs2, 3),
      rsi2 = round(rsi2, 2),
      atr_pct = round(atr_pct, 4)
    ),
    note = sprintf("IBS1=%.2f (2d=%.2f), RSI2=%.1f, ATR=%.2f%%",
                   ibs1, ibs2, rsi2, atr_pct * 100)
  )
}

q_run_algo(score_stock)

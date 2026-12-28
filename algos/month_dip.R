# @name: Month Dip Baseline
# @horizon: 1d
# @weight: 1.0
# @enabled: true
#
# Single-stock baseline ported from trade-confidence's claude-month-dip concept.
# Scores pullbacks vs the 20-bar high when the broader trend isn't broken.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_stock <- function(ticker, horizon, bars) {
  n <- nrow(bars)
  if (n < 22) {
    last_c <- if (n > 0) tail(bars$c, 1) else 0
    return(list(
      score = 0, confidence = 0.1, side = "hold",
      stop = last_c * 0.96, target = last_c * 1.05,
      diagnostics = list(drawdown_20 = 0),
      note = "Insufficient bars (<22) for month_dip"
    ))
  }

  closes <- bars$c
  last_c <- tail(closes, 1)
  high_20 <- max(tail(bars$h, 21)[1:20])
  dd_20 <- (last_c - high_20) / high_20 # negative when pulled back
  ret_1 <- (last_c - closes[n - 1]) / closes[n - 1]
  sma_50 <- if (n >= 50) mean(tail(closes, 50)) else mean(closes)
  trend_ok <- last_c >= sma_50 * 0.90

  # Sweet spot: 4% to 14% pullback with stabilization (non-crash last bar)
  raw <- 0
  if (dd_20 <= -0.04 && dd_20 >= -0.18) {
    depth_score <- min(1, abs(dd_20) / 0.12) * 75
    stabilize <- if (ret_1 >= -0.005) 20 else -10
    trend_adj <- if (trend_ok) 15 else -25
    raw <- depth_score + stabilize + trend_adj
  } else if (dd_20 > -0.02) {
    raw <- -10
  } else {
    raw <- -20
  }

  score <- max(-100, min(100, raw))
  conf <- min(0.95, 0.35 + min(0.5, abs(score) / 150))
  side <- if (score >= 22) "long" else if (score <= -22) "short" else "hold"

  list(
    score = round(score, 2),
    confidence = round(conf, 2),
    side = side,
    stop = round(last_c * 0.95, 4),
    target = round(last_c * 1.07, 4),
    diagnostics = list(drawdown_20 = round(dd_20, 4), ret_1 = round(ret_1, 4)),
    note = sprintf("20-bar dd=%.1f%%, 1-bar ret=%.1f%%, trend_ok=%s", dd_20 * 100, ret_1 * 100, trend_ok)
  )
}

q_run_algo(score_stock)

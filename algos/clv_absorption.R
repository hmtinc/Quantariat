# @name: CLV Volume Absorption
# @horizon: 1d
# @weight: 0.00
# @enabled: false
#
# Close Location Value (CLV) & dollar-volume Chaikin Money Flow (CMF_14)
# divergence detector. Fires bullish when price falls over 12 bars while CMF_14
# stays strongly positive (accumulation/absorption); bearish on distribution.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_stock <- function(ticker, horizon, bars) {
  n <- nrow(bars)
  if (n < 25L) {
    lc <- if (n > 0L) q_safe_num(tail(bars$c, 1), 0) else 0
    return(list(
      score = 0, confidence = 0.1, side = "hold",
      stop = max(0, lc * 0.95), target = lc * 1.06,
      diagnostics = list(cmf_14 = 0, clv_last = 0, ret_12 = 0),
      note = "Insufficient bars (<25) for clv_absorption"
    ))
  }

  closes <- pmax(bars$c, 1e-6)
  vols <- pmax(bars$v, 0)
  lc <- closes[n]
  atr14 <- q_atr(bars, 14L)
  if (!is.finite(atr14) || atr14 <= 1e-6) atr14 <- lc * 0.015

  rng <- bars$h - bars$l
  clv <- ifelse(is.finite(rng) & rng > 1e-6, ((closes - bars$l) - (bars$h - closes)) / rng, 0)
  clv <- pmax(-1, pmin(1, clv))

  dvol <- closes * vols
  win_dvol <- tail(dvol, 14L)
  win_clv <- tail(clv, 14L)
  tot_dvol <- sum(win_dvol)
  ret_12 <- (lc / closes[n - 12L]) - 1

  if (!is.finite(tot_dvol) || tot_dvol <= 1e-6) {
    return(list(
      score = 0, confidence = 0.1, side = "hold",
      stop = max(0.01, lc - 2.5 * atr14), target = lc + 3.5 * atr14,
      diagnostics = list(cmf_14 = 0, clv_last = round(tail(clv, 1), 3), ret_12 = round(ret_12, 4)),
      note = "Zero dollar volume in 14-bar window"
    ))
  }

  cmf_14 <- sum(win_clv * win_dvol) / tot_dvol
  clv_last <- tail(clv, 1)

  raw <- 0
  if (ret_12 <= -0.02 && cmf_14 > 0.15) {
    # Bullish absorption divergence: price down, dollar-weighted closes near highs
    flow_part <- min(65, 25 + (cmf_14 - 0.15) * 140)
    div_part <- min(35, (-ret_12 - 0.02) * 350)
    raw <- flow_part + div_part
  } else if (ret_12 >= 0.02 && cmf_14 < -0.15) {
    # Bearish distribution divergence: price up, dollar-weighted closes near lows
    flow_part <- min(65, 25 + (-cmf_14 - 0.15) * 140)
    div_part <- min(35, (ret_12 - 0.02) * 350)
    raw <- -(flow_part + div_part)
  } else {
    # Non-firing neutral zone strictly within [-4, +4]
    raw <- max(-4, min(4, cmf_14 * 8))
  }

  score <- max(-100, min(100, raw))
  conf <- if (abs(score) > 5) min(0.90, 0.35 + min(0.50, abs(score) / 150)) else 0.18
  side <- if (score >= 22) "long" else if (score <= -22) "short" else "hold"

  if (side == "short") {
    stop_px <- lc + 2.5 * atr14
    target_px <- max(0.01, lc - 3.5 * atr14)
  } else {
    stop_px <- max(0.01, lc - 2.5 * atr14)
    target_px <- lc + 3.5 * atr14
  }

  list(
    score = round(score, 2),
    confidence = round(conf, 3),
    side = side,
    stop = round(stop_px, 4),
    target = round(target_px, 4),
    diagnostics = list(
      cmf_14 = round(cmf_14, 4),
      clv_last = round(clv_last, 3),
      ret_12 = round(ret_12, 4)
    ),
    note = sprintf("CMF14=%.2f, CLV=%.2f, 12b ret=%.1f%%", cmf_14, clv_last, ret_12 * 100)
  )
}

q_run_algo(score_stock)

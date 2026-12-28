# @name: Month Dip Vol-Normalized
# @horizon: 1d
# @weight: 0.75
# @enabled: true
#
# Upgraded 20-bar dip reversion aligned with trade-confidence's claude-month-dip:
# 70% raw 20-bar drop + 30% volatility-normalized log-return z-score, mild
# crash-day stabilization damper (no lagging 50-SMA gate), ATR(14) 3x/4x levels.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_stock <- function(ticker, horizon, bars) {
  n <- nrow(bars)
  if (n < 22L) {
    last_c <- if (n > 0L) tail(bars$c, 1) else 0
    return(list(
      score = 0, confidence = 0.1, side = "hold",
      stop = last_c * 0.95, target = last_c * 1.07,
      diagnostics = list(drop_20 = 0, z_20 = 0, ret_1 = 0, atr14 = 0),
      note = "Insufficient bars (<22) for month_dip"
    ))
  }

  closes <- pmax(bars$c, 1e-6)
  last_c <- closes[n]
  base_20 <- closes[n - 20L]
  drop_20 <- (last_c / base_20) - 1
  ret_1 <- (last_c / closes[n - 1L]) - 1

  # Log-return volatility over available bars (up to 60)
  win_c <- tail(closes, min(n, 61L))
  log_rets <- diff(log(win_c))
  sd_ret <- if (length(log_rets) >= 5L) sd(log_rets) else 0
  if (!is.finite(sd_ret) || sd_ret < 1e-6) {
    atr14 <- max(q_atr(bars, 14L), last_c * 0.01)
    return(list(
      score = 0, confidence = 0.1, side = "hold",
      stop = max(0, last_c - 3 * atr14), target = last_c + 4 * atr14,
      diagnostics = list(drop_20 = round(drop_20, 4), z_20 = 0, ret_1 = round(ret_1, 4), atr14 = round(atr14, 4)),
      note = "Flat series (sd_ret ~ 0)"
    ))
  }

  z_20 <- log(max(1e-6, 1 + drop_20)) / (sd_ret * sqrt(20))
  atr14 <- q_atr(bars, 14L)
  if (!is.finite(atr14) || atr14 <= 1e-6) atr14 <- last_c * max(sd_ret, 0.01)

  # 70% raw 20-bar drop (-5% -> 0, -15% -> 100; symmetric negative for >= +8% surges)
  # + 30% volatility-normalized z-score (-z_20 * 35)
  raw <- 0
  if (drop_20 <= -0.05) {
    raw_drop <- min(100, max(0, (-drop_20 - 0.05) / 0.10 * 100))
    z_comp <- max(0, min(100, -z_20 * 35))
    raw <- 0.70 * raw_drop + 0.30 * z_comp
    # Mild crash-day stabilization damper (replaces lagging 50-SMA gate)
    if (ret_1 < -0.06) {
      raw <- raw * 0.55
    }
  } else if (drop_20 >= 0.08 && z_20 >= 1.4) {
    raw_surge <- min(100, max(0, (drop_20 - 0.08) / 0.12 * 100))
    z_comp <- max(0, min(100, z_20 * 35))
    raw <- -(0.70 * raw_surge + 0.30 * z_comp)
    if (ret_1 > 0.06) {
      raw <- raw * 0.55
    }
  } else {
    # Non-firing neutral zone strictly within [-4, +4]
    raw <- max(-4, min(4, -z_20 * 2))
  }

  score <- max(-100, min(100, raw))
  conf <- if (abs(score) > 5) min(0.95, 0.38 + min(0.52, abs(score) / 145)) else 0.20
  side <- if (score >= 22) "long" else if (score <= -22) "short" else "hold"

  if (side == "short") {
    stop_px <- last_c + 3 * atr14
    target_px <- max(0.01, last_c - 4 * atr14)
  } else {
    stop_px <- max(0.01, last_c - 3 * atr14)
    target_px <- last_c + 4 * atr14
  }

  list(
    score = round(score, 2),
    confidence = round(conf, 3),
    side = side,
    stop = round(stop_px, 4),
    target = round(target_px, 4),
    diagnostics = list(
      drop_20 = round(drop_20, 4),
      z_20 = round(z_20, 3),
      ret_1 = round(ret_1, 4),
      atr14 = round(atr14, 4)
    ),
    note = sprintf("20b drop=%.1f%%, z=%.2f, 1b=%.1f%%%s",
                   drop_20 * 100, z_20, ret_1 * 100,
                   if (ret_1 < -0.06) " (crash dampened)" else "")
  )
}

q_run_algo(score_stock)

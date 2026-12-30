# @name: Frog-in-the-Pan Trend Quality
# @horizon: 1d
# @weight: 1.20
# @enabled: true
#
# Da-Gurun-Warachka (2014) continuous momentum over up to 60 daily bars.
# Scores smooth, steady trends (information discreteness ID < -0.10) in the
# trend direction while keeping choppy or single-day-jump moves near zero.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_stock <- function(ticker, horizon, bars) {
  n <- nrow(bars)
  if (n < 45L) {
    lc <- if (n > 0L) q_safe_num(tail(bars$c, 1), 0) else 0
    return(list(
      score = 0, confidence = 0.1, side = "hold",
      stop = max(0, lc * 0.94), target = lc * 1.08,
      diagnostics = list(ret_win = 0, fip_id = 0, pct_pos = 0.5, pct_neg = 0.5),
      note = "Insufficient bars (<45) for fip_trend_quality"
    ))
  }

  closes <- pmax(bars$c, 1e-6)
  lc <- closes[n]
  win <- min(n - 1L, 60L)
  base_c <- closes[n - win]
  ret_win <- (lc / base_c) - 1

  sub_c <- closes[(n - win):n]
  rets <- diff(sub_c) / sub_c[-length(sub_c)]
  rets[!is.finite(rets)] <- 0
  sd_r <- sd(rets)

  atr14 <- q_atr(bars, 14L)
  if (!is.finite(atr14) || atr14 <= 1e-6) atr14 <- lc * 0.015

  if (!is.finite(sd_r) || sd_r < 1e-6) {
    return(list(
      score = 0, confidence = 0.1, side = "hold",
      stop = max(0.01, lc - 2.5 * atr14), target = lc + 4.0 * atr14,
      diagnostics = list(ret_win = round(ret_win, 4), fip_id = 0, pct_pos = 0, pct_neg = 0),
      note = "Flat series (sd_r ~ 0)"
    ))
  }

  pct_pos <- mean(rets > 0)
  pct_neg <- mean(rets < 0)
  dir <- if (ret_win > 1e-6) 1 else if (ret_win < -1e-6) -1 else 0
  fip_id <- dir * (pct_neg - pct_pos)

  raw <- 0
  if (dir != 0 && fip_id < -0.10 && abs(ret_win) >= 0.04) {
    # Smooth trend: higher magnitude & more negative ID = cleaner continuous drift
    smooth_part <- min(60, 22 + (-fip_id - 0.10) * 160)
    ret_part <- min(40, (abs(ret_win) - 0.04) * 180)
    raw <- dir * min(100, smooth_part + ret_part)
  } else if (fip_id > 0) {
    # Choppy / discrete one-day-jump move -> neutral hold
    raw <- 0
  } else {
    # Non-firing gentle zone strictly within [-4, +4]
    raw <- max(-4, min(4, dir * max(0, -fip_id) * 20))
  }

  score <- max(-100, min(100, raw))
  conf <- if (abs(score) > 5) min(0.90, 0.38 + min(0.48, abs(score) / 155)) else 0.18
  side <- if (score >= 22) "long" else if (score <= -22) "short" else "hold"

  if (side == "short") {
    stop_px <- lc + 2.5 * atr14
    target_px <- max(0.01, lc - 4.0 * atr14)
  } else {
    stop_px <- max(0.01, lc - 2.5 * atr14)
    target_px <- lc + 4.0 * atr14
  }

  list(
    score = round(score, 2),
    confidence = round(conf, 3),
    side = side,
    stop = round(stop_px, 4),
    target = round(target_px, 4),
    diagnostics = list(
      ret_win = round(ret_win, 4),
      fip_id = round(fip_id, 4),
      pct_pos = round(pct_pos, 3),
      pct_neg = round(pct_neg, 3)
    ),
    note = sprintf("%db ret=%.1f%%, ID=%.3f (%s)",
                   win, ret_win * 100, fip_id,
                   if (fip_id < -0.10) "smooth" else "choppy")
  )
}

q_run_algo(score_stock)

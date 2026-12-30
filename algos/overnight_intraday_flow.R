# @name: Overnight vs Intraday Flow
# @horizon: 1d
# @weight: 0.50
# @enabled: true
#
# Decomposes daily bars into overnight gaps log(O_t / C_{t-1}) vs intraday
# session flow log(C_t / O_t). Bullish on persistent intraday accumulation
# absorbing negative overnight gaps; bearish on gap-up intraday distribution.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_stock <- function(ticker, horizon, bars) {
  n <- nrow(bars)
  if (n < 22L) {
    lc <- if (n > 0L) q_safe_num(tail(bars$c, 1), 0) else 0
    return(list(
      score = 0, confidence = 0.1, side = "hold",
      stop = max(0, lc * 0.95), target = lc * 1.06,
      diagnostics = list(z_id = 0, z_on = 0, sum_id_10 = 0, sum_on_10 = 0),
      note = "Insufficient bars (<22) for overnight_intraday_flow"
    ))
  }

  o <- pmax(bars$o, 1e-6)
  c_px <- pmax(bars$c, 1e-6)
  lc <- c_px[n]
  idx <- 2L:n

  r_on <- log(o[idx] / c_px[idx - 1L])
  r_id <- log(c_px[idx] / o[idx])

  win_sd <- min(length(r_id), 20L)
  sd_id <- sd(tail(r_id, win_sd))
  sd_on <- sd(tail(r_on, win_sd))
  atr14 <- q_atr(bars, 14L)
  if (!is.finite(atr14) || atr14 <= 1e-6) atr14 <- lc * 0.015

  if (!is.finite(sd_id) || sd_id < 1e-6) {
    return(list(
      score = 0, confidence = 0.1, side = "hold",
      stop = max(0.01, lc - 2.5 * atr14), target = lc + 3.5 * atr14,
      diagnostics = list(z_id = 0, z_on = 0, sum_id_10 = 0, sum_on_10 = 0),
      note = "Flat intraday flow (sd_id ~ 0)"
    ))
  }

  sum_id_10 <- sum(tail(r_id, 10L))
  sum_on_10 <- sum(tail(r_on, 10L))
  z_id <- sum_id_10 / (sd_id * sqrt(10))
  z_on <- if (is.finite(sd_on) && sd_on >= 1e-6) sum_on_10 / (sd_on * sqrt(10)) else 0

  raw <- 0
  if (z_id > 1.0) {
    base <- 25 + (z_id - 1.0) * 35
    # Extra conviction when intraday buyers are absorbing negative overnight gaps
    absorb_bonus <- if (z_on < 0) min(25, abs(z_on) * 14) else 0
    raw <- min(100, base + absorb_bonus)
  } else if (z_id < -1.0 && z_on > 0) {
    base <- 25 + (-z_id - 1.0) * 35
    dist_bonus <- min(25, z_on * 14)
    raw <- -min(100, base + dist_bonus)
  } else if (z_id < -1.35) {
    raw <- -min(85, 25 + (-z_id - 1.35) * 32)
  } else {
    # Non-firing neutral zone strictly within [-4, +4]
    raw <- max(-4, min(4, z_id * 2.5))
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
      z_id = round(z_id, 3),
      z_on = round(z_on, 3),
      sum_id_10 = round(sum_id_10, 4),
      sum_on_10 = round(sum_on_10, 4)
    ),
    note = sprintf("z_id=%.2f, z_on=%.2f (10b id=%.1f%%, on=%.1f%%)",
                   z_id, z_on, sum_id_10 * 100, sum_on_10 * 100)
  )
}

q_run_algo(score_stock)

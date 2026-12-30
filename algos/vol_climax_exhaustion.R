# @name: Volume Climax Exhaustion
# @horizon: 1d
# @weight: 0.00
# @enabled: false
#
# Event-driven capitulation flush & parabolic blow-off detector. Requires
# simultaneous range expansion (TR >= 2.0x ATR20), volume surge (>= 2.2x median
# 20b volume), and >= 40% rejection wick opposite prior 5-bar move. Returns 0/hold
# on ordinary days so it stays silent unless an exhaustion climax occurs.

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
      diagnostics = list(tr_ratio = 0, vol_ratio = 0, lower_wick_pct = 0, upper_wick_pct = 0, ret_5_prev = 0),
      note = "Insufficient bars (<25) for vol_climax_exhaustion"
    ))
  }

  closes <- pmax(bars$c, 1e-6)
  lc <- closes[n]
  o_now <- bars$o[n]
  h_now <- bars$h[n]
  l_now <- bars$l[n]
  v_now <- max(0, q_safe_num(bars$v[n], 0))

  atr20 <- q_atr(bars[seq_len(n - 1L), , drop = FALSE], 20L)
  tr_now <- max(h_now - l_now, abs(h_now - closes[n - 1L]), abs(l_now - closes[n - 1L]))
  med_v20 <- median(pmax(tail(bars$v[seq_len(n - 1L)], 20L), 0))
  rng <- h_now - l_now
  ret_5_prev <- (closes[n - 1L] / closes[n - 6L]) - 1

  if (!is.finite(atr20) || atr20 <= 1e-6 || !is.finite(med_v20) || med_v20 <= 1e-6 || !is.finite(rng) || rng <= 1e-6) {
    fallback_atr <- max(q_safe_num(atr20, 0), lc * 0.015)
    return(list(
      score = 0, confidence = 0.1, side = "hold",
      stop = max(0.01, lc - 2.0 * fallback_atr), target = lc + 3.0 * fallback_atr,
      diagnostics = list(tr_ratio = 0, vol_ratio = 0, lower_wick_pct = 0,
                         upper_wick_pct = 0, ret_5_prev = round(ret_5_prev, 4)),
      note = "Flat range or zero volume baseline"
    ))
  }

  tr_ratio <- tr_now / atr20
  vol_ratio <- v_now / med_v20
  lower_wick_pct <- max(0, min(1, (min(o_now, lc) - l_now) / rng))
  upper_wick_pct <- max(0, min(1, (h_now - max(o_now, lc)) / rng))

  raw <- 0
  if (tr_ratio >= 2.0 && vol_ratio >= 2.2 && lower_wick_pct >= 0.40 && ret_5_prev < 0) {
    raw <- min(100, 45 + (tr_ratio - 2.0) * 18 + (vol_ratio - 2.2) * 10 + (lower_wick_pct - 0.40) * 60)
  } else if (tr_ratio >= 2.0 && vol_ratio >= 2.2 && upper_wick_pct >= 0.40 && ret_5_prev > 0) {
    raw <- -min(100, 45 + (tr_ratio - 2.0) * 18 + (vol_ratio - 2.2) * 10 + (upper_wick_pct - 0.40) * 60)
  } else {
    raw <- 0
  }

  score <- max(-100, min(100, raw))
  conf <- if (abs(score) > 5) min(0.92, 0.42 + min(0.46, abs(score) / 160)) else 0.15
  side <- if (score >= 22) "long" else if (score <= -22) "short" else "hold"

  if (side == "short") {
    stop_px <- h_now + 0.5 * atr20
    target_px <- max(0.01, lc - 3.0 * atr20)
  } else {
    stop_px <- max(0.01, l_now - 0.5 * atr20)
    target_px <- lc + 3.0 * atr20
  }

  list(
    score = round(score, 2),
    confidence = round(conf, 3),
    side = side,
    stop = round(stop_px, 4),
    target = round(target_px, 4),
    diagnostics = list(
      tr_ratio = round(tr_ratio, 3),
      vol_ratio = round(vol_ratio, 3),
      lower_wick_pct = round(lower_wick_pct, 3),
      upper_wick_pct = round(upper_wick_pct, 3),
      ret_5_prev = round(ret_5_prev, 4)
    ),
    note = sprintf("TR=%.2fx, vol=%.2fx, wick L=%.0f%%/U=%.0f%%, prev5=%.1f%%",
                   tr_ratio, vol_ratio, lower_wick_pct * 100, upper_wick_pct * 100, ret_5_prev * 100)
  )
}

q_run_algo(score_stock)

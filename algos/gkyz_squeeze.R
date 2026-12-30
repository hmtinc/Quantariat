# @name: GKYZ Volatility Squeeze
# @horizon: 1d
# @weight: 0.001
# @enabled: true
#
# Garman-Klass-Yang-Zhang drift/gap-robust OHLC volatility estimator & squeeze signal.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

gkyz_var <- function(o, h, l, c, prev_c) {
  log_oc <- log(pmax(o, 1e-6) / pmax(prev_c, 1e-6))^2
  log_hl <- log(pmax(h, 1e-6) / pmax(l, 1e-6))^2
  log_co <- log(pmax(c, 1e-6) / pmax(o, 1e-6))^2
  pmax(0, log_oc + 0.5 * log_hl - (2 * log(2) - 1) * log_co)
}

score_stock <- function(ticker, horizon, bars) {
  n <- nrow(bars)
  if (n < 25) {
    lc <- if (n > 0) tail(bars$c, 1) else 0
    return(list(score = 0, confidence = 0.1, side = "hold",
                stop = lc * 0.95, target = lc * 1.05,
                diagnostics = list(gkyz_vol = 0.02),
                note = "Insufficient bars (<25) for gkyz_squeeze"))
  }

  idx <- 2:n
  gv <- gkyz_var(bars$o[idx], bars$h[idx], bars$l[idx], bars$c[idx], bars$c[idx - 1])
  vol_short <- sqrt(mean(tail(gv, 5)))
  vol_long <- sqrt(mean(tail(gv, min(length(gv), 40))))
  ratio <- if (vol_long > 1e-6) vol_short / vol_long else 1.0

  mom <- (tail(bars$c, 1) - bars$c[n - 5]) / bars$c[n - 5]
  dir <- if (mom >= 0) 1 else -1

  # Compression (ratio < 0.8) scores in direction of nascent breakout
  raw <- if (ratio < 0.85) (0.95 - ratio) * 140 * dir else 0
  score <- max(-100, min(100, raw))
  conf <- min(0.9, 0.35 + max(0, 0.9 - ratio) * 0.5)
  side <- if (score >= 22) "long" else if (score <= -22) "short" else "hold"
  lc <- tail(bars$c, 1)

  list(
    score = round(score, 2),
    confidence = round(conf, 2),
    side = side,
    stop = round(lc * (1 - 2 * vol_short), 4),
    target = round(lc * (1 + 3 * vol_short), 4),
    diagnostics = list(gkyz_vol = round(vol_short, 5), vol_ratio = round(ratio, 3)),
    note = sprintf("GKYZ vol=%.2f%% (ratio=%.2f vs 40b)", vol_short * 100, ratio)
  )
}

q_run_algo(score_stock)

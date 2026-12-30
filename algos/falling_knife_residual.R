# @name: Falling Knife Residual
# @horizon: 1d
# @weight: 0.00
# @enabled: false
#
# Batch-aware idiosyncratic washout & blow-off detector. Subtracts the batch
# median 1-day return (when >= 5 tickers) to isolate single-stock dislocations
# from broad market beta, weighted by dollar volume and close-off-low stability.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_batch <- function(items) {
  k <- length(items)
  r1_vec <- rep(NA_real_, k)

  for (i in seq_len(k)) {
    bars <- items[[i]]$bars
    n <- nrow(bars)
    if (n >= 22L && is.finite(bars$c[n]) && is.finite(bars$c[n - 1L]) && bars$c[n - 1L] > 1e-6) {
      r1_vec[i] <- (bars$c[n] / bars$c[n - 1L]) - 1
    }
  }

  valid_r1 <- r1_vec[is.finite(r1_vec)]
  mkt_r1 <- if (length(valid_r1) >= 5L) median(valid_r1) else 0

  lapply(seq_len(k), function(i) {
    tk <- items[[i]]$ticker
    bars <- items[[i]]$bars
    n <- nrow(bars)
    if (n < 22L || !is.finite(r1_vec[i])) {
      lc <- if (n > 0L) q_safe_num(tail(bars$c, 1), 0) else 0
      return(list(
        ticker = tk, score = 0, confidence = 0.1, side = "hold",
        stop = max(0, lc * 0.95), target = lc * 1.07,
        diagnostics = list(r1 = 0, mkt_r1 = round(mkt_r1, 4), res_r1 = 0, z_res = 0, ibs = 0.5),
        note = "Insufficient bars (<22) for falling_knife_residual"
      ))
    }

    closes <- pmax(bars$c, 1e-6)
    lc <- closes[n]
    r1 <- r1_vec[i]
    res_r1 <- r1 - mkt_r1

    log_rets <- diff(log(tail(closes, 21L)))
    sd_20 <- if (length(log_rets) >= 5L) sd(log_rets) else 0
    atr14 <- q_atr(bars, 14L)
    if (!is.finite(atr14) || atr14 <= 1e-6) atr14 <- lc * max(q_safe_num(sd_20, 0.01), 0.01)

    if (!is.finite(sd_20) || sd_20 < 1e-6) {
      return(list(
        ticker = tk, score = 0, confidence = 0.1, side = "hold",
        stop = max(0.01, lc - 3 * atr14), target = lc + 4 * atr14,
        diagnostics = list(r1 = round(r1, 4), mkt_r1 = round(mkt_r1, 4),
                           res_r1 = round(res_r1, 4), z_res = 0, ibs = 0.5),
        note = "Flat series (sd_20 ~ 0)"
      ))
    }

    z_res <- res_r1 / sd_20
    rng <- bars$h[n] - bars$l[n]
    ibs <- if (is.finite(rng) && rng > 1e-6) max(0, min(1, (lc - bars$l[n]) / rng)) else 0.5
    off_high <- 1 - ibs

    avg_dvol10 <- mean(pmax(tail(closes * pmax(bars$v, 0), 10L), 0))
    liq_mult <- if (is.finite(avg_dvol10) && avg_dvol10 > 0) {
      max(0.55, min(1.0, (log10(avg_dvol10) - 5.5) / 2.5))
    } else {
      0.55
    }

    raw <- 0
    if (res_r1 <= -0.045 && z_res <= -2.0) {
      mag <- min(100, 35 + (-res_r1 - 0.045) * 650 + (-z_res - 2.0) * 14)
      stab_mult <- if (ibs >= 0.25) 1.0 else 0.65
      raw <- mag * liq_mult * stab_mult
    } else if (res_r1 >= 0.06 && z_res >= 2.5) {
      mag <- min(100, 35 + (res_r1 - 0.06) * 550 + (z_res - 2.5) * 14)
      stab_mult <- if (off_high >= 0.25) 1.0 else 0.65
      raw <- -(mag * liq_mult * stab_mult)
    } else {
      raw <- max(-4, min(4, -z_res * 1.5))
    }

    score <- max(-100, min(100, raw))
    conf <- if (abs(score) > 5) min(0.92, 0.35 + min(0.50, abs(score) / 140) * liq_mult) else 0.20
    side <- if (score >= 22) "long" else if (score <= -22) "short" else "hold"

    if (side == "short") {
      stop_px <- lc + 3 * atr14
      target_px <- max(0.01, lc - 4 * atr14)
    } else {
      stop_px <- max(0.01, lc - 3 * atr14)
      target_px <- lc + 4 * atr14
    }

    list(
      ticker = tk,
      score = round(score, 2),
      confidence = round(conf, 3),
      side = side,
      stop = round(stop_px, 4),
      target = round(target_px, 4),
      diagnostics = list(
        r1 = round(r1, 4),
        mkt_r1 = round(mkt_r1, 4),
        res_r1 = round(res_r1, 4),
        z_res = round(z_res, 3),
        ibs = round(ibs, 3)
      ),
      note = sprintf("res_r1=%.1f%% (mkt=%.1f%%), z=%.2f, ibs=%.2f",
                     res_r1 * 100, mkt_r1 * 100, z_res, ibs)
    )
  })
}

q_run_batch_algo(score_batch)

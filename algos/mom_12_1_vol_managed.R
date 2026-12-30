# @name: Vol-Managed 12-1m Momentum
# @horizon: 1d
# @weight: 1.00
# @enabled: true
#
# Jegadeesh-Titman (1993) skip-month momentum scaled inversely by trailing
# 60-bar realized volatility (Barroso & Santa-Clara 2015), ranked cross-sectionally
# across the scanned universe. Uses up to 252 bars (falls back cleanly to 150+).

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_batch <- function(items) {
  k <- length(items)
  vmom_vec <- rep(NA_real_, k)
  ret_vec <- rep(0, k)
  vol_vec <- rep(0, k)

  for (i in seq_len(k)) {
    bars <- items[[i]]$bars
    n <- nrow(bars)
    if (n >= 150L) {
      cs <- pmax(bars$c, 1e-6)
      start_idx <- max(1L, n - 252L)
      end_idx <- n - 21L
      if (end_idx > start_idx + 40L) {
        ret_skip <- cs[end_idx] / cs[start_idx] - 1
        # Annualize linearly to comparable 11-month horizon if window < 252
        span_days <- end_idx - start_idx
        ann_ret <- log(1 + max(-0.95, ret_skip)) * (231 / span_days)
        lr60 <- diff(log(tail(cs, 61L)))
        sd60 <- sd(lr60)
        if (is.finite(sd60) && sd60 >= 1e-6 && is.finite(ann_ret)) {
          ann_vol <- max(sd60 * sqrt(252), 0.12)
          vm <- ann_ret / ann_vol
          if (is.finite(vm)) {
            vmom_vec[i] <- vm
            ret_vec[i] <- ret_skip
            vol_vec[i] <- ann_vol
          }
        }
      }
    }
  }

  fin_idx <- which(is.finite(vmom_vec))
  use_cs <- length(fin_idx) >= 5L
  pct_vec <- rep(0.5, k)
  if (use_cs) {
    ranks <- rank(vmom_vec[fin_idx], ties.method = "average")
    pct_vec[fin_idx] <- (ranks - 1) / (length(fin_idx) - 1)
  }

  lapply(seq_len(k), function(i) {
    tk <- items[[i]]$ticker
    bars <- items[[i]]$bars
    n <- nrow(bars)
    lc <- if (n > 0L) q_safe_num(tail(bars$c, 1), 0) else 0
    atr14 <- q_atr(bars, 14L)
    if (!is.finite(atr14) || atr14 <= 1e-6) atr14 <- max(lc * 0.015, 0.01)

    if (!is.finite(vmom_vec[i])) {
      return(list(
        ticker = tk, score = 0, confidence = 0.1, side = "hold",
        stop = max(0.01, lc - 2.5 * atr14), target = lc + 4.0 * atr14,
        diagnostics = list(vmom = 0, vmom_pct = 0.5, ret_12_1 = 0),
        note = "Insufficient bars (<150) for mom_12_1_vol_managed"
      ))
    }

    vm <- vmom_vec[i]
    p <- pct_vec[i]
    raw <- 0
    if (use_cs) {
      if (p >= 0.80) {
        raw <- 25 + (p - 0.80) / 0.20 * 65
      } else if (p <= 0.20) {
        raw <- -(25 + (0.20 - p) / 0.20 * 65)
      } else if (p >= 0.35 && p <= 0.65) {
        raw <- 0
      } else if (p > 0.65) {
        raw <- (p - 0.65) / 0.15 * 4
      } else {
        raw <- -((0.35 - p) / 0.15 * 4)
      }
    } else {
      if (vm >= 1.2) {
        raw <- min(90, 25 + (vm - 1.2) * 30)
      } else if (vm <= -1.2) {
        raw <- -min(90, 25 + (-vm - 1.2) * 30)
      } else {
        raw <- max(-4, min(4, vm * 3))
      }
    }

    score <- max(-100, min(100, raw))
    conf <- if (abs(score) > 5) min(0.90, 0.40 + min(0.45, abs(score) / 160)) else 0.18
    side <- if (score >= 22) "long" else if (score <= -22) "short" else "hold"

    if (side == "short") {
      stop_px <- lc + 2.5 * atr14
      target_px <- max(0.01, lc - 4.0 * atr14)
    } else {
      stop_px <- max(0.01, lc - 2.5 * atr14)
      target_px <- lc + 4.0 * atr14
    }

    list(
      ticker = tk,
      score = round(score, 2),
      confidence = round(conf, 3),
      side = side,
      stop = round(stop_px, 4),
      target = round(target_px, 4),
      diagnostics = list(
        vmom = round(vm, 3),
        vmom_pct = round(p, 3),
        ret_12_1 = round(ret_vec[i], 4),
        ann_vol = round(vol_vec[i], 4)
      ),
      note = sprintf("12-1m=%+.0f%%, vol=%.0f%%, pct=%.0f%%", ret_vec[i] * 100, vol_vec[i] * 100, p * 100)
    )
  })
}

q_run_batch_algo(score_batch)

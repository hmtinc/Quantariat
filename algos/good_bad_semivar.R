# @name: Contrarian Signed Semivariance
# @horizon: 1d
# @weight: 0.00
# @enabled: false
#
# Refined Bollerslev-Li-Zhao (2020) Signed Jump Variation (-RSJ): cross-sectional
# contrarian semivariance over trailing 15 bars. Empirical 1,537-ticker IC
# confirmed the academic contrarian sign: stocks with acute upside jump froth
# (high RSJ) underperform over 1-5d, while oversold downside-vol spikes (low RSJ)
# mean-revert.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_batch <- function(items) {
  k <- length(items)
  rsj_vec <- rep(NA_real_, k)

  for (i in seq_len(k)) {
    bars <- items[[i]]$bars
    n <- nrow(bars)
    if (n >= 18L) {
      w <- tail(bars, 16L)
      cs <- pmax(w$c, 1e-6)
      os <- pmax(w$o[-1L], 1e-6)
      hs <- pmax(w$h[-1L], os)
      ls <- pmax(pmin(w$l[-1L], os), 1e-6)
      lr <- diff(log(cs))
      rs_pos <- sum(pmax(lr, 0)^2 + 0.5 * log(hs / os)^2)
      rs_neg <- sum(pmin(lr, 0)^2 + 0.5 * log(os / ls)^2)
      tot <- rs_pos + rs_neg
      if (is.finite(tot) && tot > 1e-12) {
        rsj_vec[i] <- (rs_pos - rs_neg) / tot
      }
    }
  }

  fin_idx <- which(is.finite(rsj_vec))
  use_cs <- length(fin_idx) >= 5L
  pct_vec <- rep(0.5, k)
  if (use_cs) {
    ranks <- rank(rsj_vec[fin_idx], ties.method = "average")
    pct_vec[fin_idx] <- (ranks - 1) / (length(fin_idx) - 1)
  }

  lapply(seq_len(k), function(i) {
    tk <- items[[i]]$ticker
    bars <- items[[i]]$bars
    n <- nrow(bars)
    lc <- if (n > 0L) q_safe_num(tail(bars$c, 1), 0) else 0
    atr14 <- q_atr(bars, 14L)
    if (!is.finite(atr14) || atr14 <= 1e-6) atr14 <- max(lc * 0.015, 0.01)

    if (!is.finite(rsj_vec[i])) {
      return(list(
        ticker = tk, score = 0, confidence = 0.1, side = "hold",
        stop = max(0.01, lc - 2.5 * atr14), target = lc + 3.5 * atr14,
        diagnostics = list(rsj = 0, rsj_pct = 0.5),
        note = "Insufficient bars (<18) for good_bad_semivar"
      ))
    }

    rsj <- rsj_vec[i]
    p <- pct_vec[i]
    raw <- 0

    if (use_cs) {
      # Contrarian sign (-RSJ): bottom 15% (oversold bad-vol) -> long; top 15% (frothy jump) -> short.
      if (p <= 0.15) {
        raw <- 24 + (0.15 - p) / 0.15 * 58
      } else if (p >= 0.85) {
        raw <- -(24 + (p - 0.85) / 0.15 * 58)
      } else if (p <= 0.30) {
        raw <- (0.30 - p) / 0.15 * 4
      } else if (p >= 0.70) {
        raw <- -((p - 0.70) / 0.15 * 4)
      } else {
        raw <- 0
      }
    } else {
      if (rsj <= -0.35) {
        raw <- min(80, 24 + (-rsj - 0.35) * 90)
      } else if (rsj >= 0.35) {
        raw <- -min(80, 24 + (rsj - 0.35) * 90)
      } else {
        raw <- max(-4, min(4, -rsj * 10))
      }
    }

    score <- max(-100, min(100, raw))
    conf <- if (abs(score) > 5) min(0.84, 0.34 + min(0.45, abs(score) / 170)) else 0.15
    side <- if (score >= 22) "long" else if (score <= -22) "short" else "hold"

    if (side == "short") {
      stop_px <- lc + 2.5 * atr14
      target_px <- max(0.01, lc - 3.5 * atr14)
    } else {
      stop_px <- max(0.01, lc - 2.5 * atr14)
      target_px <- lc + 3.5 * atr14
    }

    list(
      ticker = tk,
      score = round(score, 2),
      confidence = round(conf, 3),
      side = side,
      stop = round(stop_px, 4),
      target = round(target_px, 4),
      diagnostics = list(
        rsj = round(rsj, 3),
        rsj_pct = round(p, 3)
      ),
      note = sprintf("Contrarian RSJ=%+.2f (pct=%.0f%%)", rsj, p * 100)
    )
  })
}

q_run_batch_algo(score_batch)

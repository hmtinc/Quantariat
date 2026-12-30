# @name: Lottery MAX Tail Filter
# @horizon: 1d
# @weight: 0.50
# @enabled: true
#
# Refined Bali-Cakici-Whitelaw (2011) MAX lottery demand & extreme blowup filter.
# Smoothly rewards low-MAX steady compounders (bottom 35%) and penalizes ONLY
# the extreme top 8% lottery/event-shock blowups so healthy momentum leaders are
# not falsely vetoed by SignalCombiner's consensus gate.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_batch <- function(items) {
  k <- length(items)
  max5_vec <- rep(NA_real_, k)
  absmax_vec <- rep(NA_real_, k)
  comp_vec <- rep(NA_real_, k)

  for (i in seq_len(k)) {
    bars <- items[[i]]$bars
    n <- nrow(bars)
    if (n >= 22L) {
      cs <- pmax(tail(bars$c, 22L), 1e-6)
      rets <- cs[-1L] / cs[-length(cs)] - 1
      rets <- rets[is.finite(rets)]
      if (length(rets) >= 15L) {
        top5 <- mean(tail(sort(rets), 5L))
        abs_m <- max(abs(rets))
        max5_vec[i] <- top5
        absmax_vec[i] <- abs_m
        comp_vec[i] <- 0.70 * top5 + 0.30 * abs_m
      }
    }
  }

  fin_idx <- which(is.finite(comp_vec))
  use_cs <- length(fin_idx) >= 5L
  pct_vec <- rep(0.5, k)
  if (use_cs) {
    ranks <- rank(comp_vec[fin_idx], ties.method = "average")
    pct_vec[fin_idx] <- (ranks - 1) / (length(fin_idx) - 1)
  }

  lapply(seq_len(k), function(i) {
    tk <- items[[i]]$ticker
    bars <- items[[i]]$bars
    n <- nrow(bars)
    lc <- if (n > 0L) q_safe_num(tail(bars$c, 1), 0) else 0
    atr14 <- q_atr(bars, 14L)
    if (!is.finite(atr14) || atr14 <= 1e-6) atr14 <- max(lc * 0.015, 0.01)

    if (!is.finite(comp_vec[i])) {
      return(list(
        ticker = tk, score = 0, confidence = 0.1, side = "hold",
        stop = max(0.01, lc - 2.5 * atr14), target = lc + 3.5 * atr14,
        diagnostics = list(max5 = 0, abs_max = 0, max_pct = 0.5),
        note = "Insufficient bars (<22) for lottery_max_filter"
      ))
    }

    p <- pct_vec[i]
    m5 <- max5_vec[i]
    am <- absmax_vec[i]
    raw <- 0

    if (use_cs) {
      # Reward calm bottom-35% low-MAX compounders; penalize ONLY extreme top 8% blowups.
      if (p <= 0.35) {
        raw <- 18 + (0.35 - p) / 0.35 * 52
      } else if (p >= 0.92) {
        raw <- -(35 + (p - 0.92) / 0.08 * 55)
      } else if (p <= 0.50) {
        raw <- (0.50 - p) / 0.15 * 4
      } else if (p >= 0.80) {
        raw <- -((p - 0.80) / 0.12 * 4)
      } else {
        raw <- 0
      }
    } else {
      if (am >= 0.15 || m5 >= 0.065) {
        raw <- -min(85, 35 + am * 250)
      } else if (m5 <= 0.020) {
        raw <- 35
      } else {
        raw <- 0
      }
    }

    score <- max(-100, min(100, raw))
    conf <- if (abs(score) > 5) min(0.85, 0.38 + min(0.42, abs(score) / 170)) else 0.15
    side <- if (score >= 22) "long" else if (score <= -22) "short" else "hold"

    list(
      ticker = tk,
      score = round(score, 2),
      confidence = round(conf, 3),
      side = side,
      stop = round(max(0.01, lc - 2.5 * atr14), 4),
      target = round(lc + 3.5 * atr14, 4),
      diagnostics = list(
        max5 = round(m5, 4),
        abs_max = round(am, 4),
        max_pct = round(p, 3)
      ),
      note = sprintf("MAX5=%.1f%%, absMax=%.1f%%, pct=%.0f%%", m5 * 100, am * 100, p * 100)
    )
  })
}

q_run_batch_algo(score_batch)

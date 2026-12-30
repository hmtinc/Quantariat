# @name: Cross-Sectional Short Reversal
# @horizon: 1d
# @weight: 1.20
# @enabled: true
#
# Batch-aware cross-sectional 5d/20d volatility-scaled reversal. Ranks blended
# z-returns across the scanned batch into percentiles (with single-stock fallback
# when batch size < 5), firing only on bottom/top extremes.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_batch <- function(items) {
  k <- length(items)
  blend_vec <- rep(NA_real_, k)
  s5_vec <- rep(0, k)
  s20_vec <- rep(0, k)

  for (i in seq_len(k)) {
    bars <- items[[i]]$bars
    n <- nrow(bars)
    if (n >= 25L) {
      closes <- pmax(bars$c, 1e-6)
      log_rets <- diff(log(tail(closes, 21L)))
      sd_20 <- if (length(log_rets) >= 5L) sd(log_rets) else 0
      if (is.finite(sd_20) && sd_20 >= 1e-6) {
        ret_5 <- (closes[n] / closes[n - 5L]) - 1
        ret_20 <- (closes[n] / closes[n - 20L]) - 1
        s5 <- ret_5 / (sd_20 * sqrt(5))
        s20 <- ret_20 / (sd_20 * sqrt(20))
        b <- 0.6 * s5 + 0.4 * s20
        if (is.finite(b)) {
          s5_vec[i] <- s5
          s20_vec[i] <- s20
          blend_vec[i] <- b
        }
      }
    }
  }

  valid_idx <- which(is.finite(blend_vec))
  use_cs <- length(valid_idx) >= 5L
  pct_vec <- rep(0.5, k)
  if (use_cs) {
    ranks <- rank(blend_vec[valid_idx], ties.method = "average")
    pct_vec[valid_idx] <- (ranks - 1) / (length(valid_idx) - 1)
  }

  lapply(seq_len(k), function(i) {
    tk <- items[[i]]$ticker
    bars <- items[[i]]$bars
    n <- nrow(bars)
    lc <- if (n > 0L) q_safe_num(tail(bars$c, 1), 0) else 0
    atr14 <- q_atr(bars, 14L)
    if (!is.finite(atr14) || atr14 <= 1e-6) atr14 <- max(lc * 0.015, 0.01)

    if (n < 25L || !is.finite(blend_vec[i])) {
      return(list(
        ticker = tk, score = 0, confidence = 0.1, side = "hold",
        stop = max(0.01, lc - 2.5 * atr14), target = lc + 3.5 * atr14,
        diagnostics = list(cs_pct = 0.5, blend_z = 0, s5 = 0, s20 = 0),
        note = if (n < 25L) "Insufficient bars (<25) for cs_short_reversal" else "Flat series (sd_20 ~ 0)"
      ))
    }

    b <- blend_vec[i]
    p <- pct_vec[i]
    raw <- 0

    if (use_cs) {
      if (p <= 0.15) {
        raw <- 28 + (0.15 - p) / 0.15 * 62
      } else if (p >= 0.85) {
        raw <- -(28 + (p - 0.85) / 0.15 * 62)
      } else if (p >= 0.30 && p <= 0.70) {
        raw <- 0
      } else if (p < 0.30) {
        # Gentle transition kept inside neutral [-4, +4] band
        raw <- (0.30 - p) / 0.15 * 4
      } else {
        raw <- -((p - 0.70) / 0.15 * 4)
      }
    } else {
      # Single-stock / tiny-batch z-score fallback
      if (b <= -1.4) {
        raw <- min(90, 28 + (-b - 1.4) * 30)
      } else if (b >= 1.4) {
        raw <- -min(90, 28 + (b - 1.4) * 30)
      } else {
        raw <- max(-4, min(4, -b * 2.5))
      }
    }

    score <- max(-100, min(100, raw))
    conf <- if (abs(score) > 5) min(0.90, (if (use_cs) 0.42 else 0.30) + min(0.45, abs(score) / 160)) else 0.18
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
        cs_pct = round(p, 3),
        blend_z = round(b, 3),
        s5 = round(s5_vec[i], 3),
        s20 = round(s20_vec[i], 3)
      ),
      note = if (use_cs) {
        sprintf("CS rank=%.0f%% (n=%d), blend_z=%.2f", p * 100, length(valid_idx), b)
      } else {
        sprintf("Single-stock fallback (n=%d), blend_z=%.2f", length(valid_idx), b)
      }
    )
  })
}

q_run_batch_algo(score_batch)

# @name: Volume-Weighted Institutional Drift
# @horizon: 1d
# @weight: 0.00
# @enabled: false
#
# Refined Gervais-Kaniel-Mingelgrin (2001) volume-confirmed trend drift:
# batch-ranks 20-bar volume-weighted cumulative log return (days with above-median
# dollar volume carry heavier weight) scaled by realized volatility and positive
# close-location conviction, targeting persistent 5-15d institutional accumulation.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_batch <- function(items) {
  k <- length(items)
  metric_vec <- rep(NA_real_, k)
  vrat_vec <- rep(1, k)

  for (i in seq_len(k)) {
    bars <- items[[i]]$bars
    n <- nrow(bars)
    if (n >= 55L) {
      w <- tail(bars, 55L)
      cs <- pmax(w$c, 1e-6)
      dvol <- cs * pmax(w$v, 0)
      med_dv <- median(dvol[1:35])
      if (is.finite(med_dv) && med_dv > 1e-6) {
        # Last 20 bars: weight daily log-returns by log1p(vol / median_vol)
        cs21 <- tail(cs, 21L)
        lr20 <- diff(log(cs21))
        dv20 <- tail(dvol, 20L)
        v_wt <- log1p(pmin(dv20 / med_dv, 6.0))
        sd20 <- sd(lr20)
        if (is.finite(sd20) && sd20 >= 1e-6) {
          hl20 <- pmax(tail(w$h, 20L) - tail(w$l, 20L), 1e-6)
          clv20 <- ((tail(w$c, 20L) - tail(w$l, 20L)) - (tail(w$h, 20L) - tail(w$c, 20L))) / hl20
          # Combine volume-weighted return z-score with volume-weighted CLV
          vw_ret <- sum(lr20 * v_wt) / (sum(v_wt) * sd20)
          vw_clv <- sum(clv20 * v_wt) / sum(v_wt)
          m_val <- vw_ret * 2.5 + vw_clv
          if (is.finite(m_val)) {
            metric_vec[i] <- m_val
            vrat_vec[i] <- mean(tail(dv20, 5L)) / med_dv
          }
        }
      }
    }
  }

  fin_idx <- which(is.finite(metric_vec))
  use_cs <- length(fin_idx) >= 5L
  pct_vec <- rep(0.5, k)
  if (use_cs) {
    ranks <- rank(metric_vec[fin_idx], ties.method = "average")
    pct_vec[fin_idx] <- (ranks - 1) / (length(fin_idx) - 1)
  }

  lapply(seq_len(k), function(i) {
    tk <- items[[i]]$ticker
    bars <- items[[i]]$bars
    n <- nrow(bars)
    lc <- if (n > 0L) q_safe_num(tail(bars$c, 1), 0) else 0
    atr14 <- q_atr(bars, 14L)
    if (!is.finite(atr14) || atr14 <= 1e-6) atr14 <- max(lc * 0.015, 0.01)

    if (!is.finite(metric_vec[i])) {
      return(list(
        ticker = tk, score = 0, confidence = 0.1, side = "hold",
        stop = max(0.01, lc - 2.5 * atr14), target = lc + 3.5 * atr14,
        diagnostics = list(vw_drift = 0, drift_pct = 0.5, vol_ratio = 1),
        note = "Insufficient bars (<55) for high_volume_drift"
      ))
    }

    mv <- metric_vec[i]
    p <- pct_vec[i]
    raw <- 0
    if (use_cs) {
      if (p >= 0.80) {
        raw <- 24 + (p - 0.80) / 0.20 * 60
      } else if (p <= 0.20) {
        raw <- -(24 + (0.20 - p) / 0.20 * 60)
      } else if (p >= 0.35 && p <= 0.65) {
        raw <- 0
      } else if (p > 0.65) {
        raw <- (p - 0.65) / 0.15 * 4
      } else {
        raw <- -((0.35 - p) / 0.15 * 4)
      }
    } else {
      raw <- max(-85, min(85, mv * 40))
      if (abs(raw) < 12) raw <- max(-4, min(4, raw / 3))
    }

    score <- max(-100, min(100, raw))
    conf <- if (abs(score) > 5) min(0.86, 0.36 + min(0.45, abs(score) / 160)) else 0.16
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
        vw_drift = round(mv, 3),
        drift_pct = round(p, 3),
        vol_ratio = round(vrat_vec[i], 2)
      ),
      note = sprintf("VW-Drift pct=%.0f%%, vol=%.2fx", p * 100, vrat_vec[i])
    )
  })
}

q_run_batch_algo(score_batch)

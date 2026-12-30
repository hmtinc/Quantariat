# @name: 52-Week High Proximity
# @horizon: 1d
# @weight: 1.50
# @enabled: true
#
# George & Hwang (2004) 52-week high anchoring momentum: ranks C / max(H_252)
# cross-sectionally across the scanned universe, damped by trailing 21-bar MAX5
# to prefer steady institutional climbers over vertical parabolic spikes.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_batch <- function(items) {
  k <- length(items)
  near_vec <- rep(NA_real_, k)
  adj_vec <- rep(NA_real_, k)
  max5_vec <- rep(0, k)

  for (i in seq_len(k)) {
    bars <- items[[i]]$bars
    n <- nrow(bars)
    if (n >= 160L) {
      win_n <- min(n, 252L)
      hs <- pmax(tail(bars$h, win_n), 1e-6)
      lc <- q_safe_num(tail(bars$c, 1), 0)
      hi52 <- max(hs)
      if (is.finite(hi52) && hi52 > 1e-6 && lc > 0) {
        near <- max(0.01, min(1.0, lc / hi52))
        cs22 <- pmax(tail(bars$c, 22L), 1e-6)
        r21 <- cs22[-1L] / cs22[-length(cs22)] - 1
        m5 <- mean(tail(sort(r21[is.finite(r21)]), 5L))
        if (!is.finite(m5)) m5 <- 0
        # Slight penalty for extreme lottery spikes when near 52w high
        adj <- near - 0.5 * max(0, m5 - 0.045)
        near_vec[i] <- near
        max5_vec[i] <- m5
        adj_vec[i] <- adj
      }
    }
  }

  fin_idx <- which(is.finite(adj_vec))
  use_cs <- length(fin_idx) >= 5L
  pct_vec <- rep(0.5, k)
  if (use_cs) {
    ranks <- rank(adj_vec[fin_idx], ties.method = "average")
    pct_vec[fin_idx] <- (ranks - 1) / (length(fin_idx) - 1)
  }

  lapply(seq_len(k), function(i) {
    tk <- items[[i]]$ticker
    bars <- items[[i]]$bars
    n <- nrow(bars)
    lc <- if (n > 0L) q_safe_num(tail(bars$c, 1), 0) else 0
    atr14 <- q_atr(bars, 14L)
    if (!is.finite(atr14) || atr14 <= 1e-6) atr14 <- max(lc * 0.015, 0.01)

    if (!is.finite(near_vec[i])) {
      return(list(
        ticker = tk, score = 0, confidence = 0.1, side = "hold",
        stop = max(0.01, lc - 2.5 * atr14), target = lc + 4.0 * atr14,
        diagnostics = list(near_52w = 0, near_pct = 0.5),
        note = "Insufficient bars (<160) for high_52w_proximity"
      ))
    }

    near <- near_vec[i]
    p <- pct_vec[i]
    raw <- 0

    if (use_cs) {
      if (p >= 0.80 && near >= 0.88) {
        raw <- 26 + (p - 0.80) / 0.20 * 64
      } else if (p <= 0.20 && near <= 0.72) {
        raw <- -(26 + (0.20 - p) / 0.20 * 64)
      } else if (p >= 0.35 && p <= 0.65) {
        raw <- 0
      } else if (p > 0.65) {
        raw <- (p - 0.65) / 0.15 * 4
      } else {
        raw <- -((0.35 - p) / 0.15 * 4)
      }
    } else {
      if (near >= 0.94) {
        raw <- min(85, 30 + (near - 0.94) * 800)
      } else if (near <= 0.65) {
        raw <- -min(85, 30 + (0.65 - near) * 200)
      } else {
        raw <- 0
      }
    }

    score <- max(-100, min(100, raw))
    conf <- if (abs(score) > 5) min(0.90, 0.42 + min(0.45, abs(score) / 160)) else 0.18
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
        near_52w = round(near, 4),
        near_pct = round(p, 3),
        max5 = round(max5_vec[i], 4)
      ),
      note = sprintf("52w=%.1f%% of high (pct=%.0f%%)", near * 100, p * 100)
    )
  })
}

q_run_batch_algo(score_batch)

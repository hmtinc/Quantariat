# @name: Cross-Sectional Residual Momentum
# @horizon: 1d
# @weight: 1.20
# @enabled: true
#
# Blitz-Huij-Martens (2011) residual momentum adapted for daily OHLCV batches.
# Regresses each stock's trailing 60-bar daily log-returns on the batch median
# market return (closed-form OLS), then ranks the skip-week (t-60..t-5)
# idiosyncratic residual Sharpe ratio cross-sectionally.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_batch <- function(items) {
  k <- length(items)
  win_n <- 60L
  skip_n <- 5L
  eval_n <- win_n - skip_n

  # Build aligned 60-bar daily log-return matrix for tickers with >= 65 bars.
  ret_mat <- matrix(NA_real_, nrow = win_n, ncol = k)
  has_bars <- logical(k)
  for (i in seq_len(k)) {
    bars <- items[[i]]$bars
    n <- nrow(bars)
    if (n >= (win_n + 2L)) {
      cs <- pmax(bars$c[(n - win_n):n], 1e-6)
      lr <- diff(log(cs))
      if (length(lr) == win_n && all(is.finite(lr))) {
        ret_mat[, i] <- lr
        has_bars[i] <- TRUE
      }
    }
  }

  valid_cols <- which(has_bars)
  use_mkt <- length(valid_cols) >= 5L
  mkt_ret <- if (use_mkt) {
    apply(ret_mat[, valid_cols, drop = FALSE], 1L, median, na.rm = TRUE)
  } else {
    rep(0, win_n)
  }
  mkt_mean <- mean(mkt_ret)
  mkt_dm <- mkt_ret - mkt_mean
  mkt_var <- sum(mkt_dm * mkt_dm)

  ir_vec <- rep(NA_real_, k)
  beta_vec <- rep(0, k)
  for (i in valid_cols) {
    r <- ret_mat[, i]
    if (use_mkt && mkt_var > 1e-12) {
      r_mean <- mean(r)
      beta <- sum((r - r_mean) * mkt_dm) / mkt_var
      beta <- max(-3, min(3, beta))
      resid <- r - beta * mkt_ret
      beta_vec[i] <- beta
    } else {
      resid <- r
    }
    # Skip most recent 5 bars to stay orthogonal to short-term reversal algos.
    sub_res <- resid[seq_len(eval_n)]
    sd_res <- sd(sub_res)
    if (is.finite(sd_res) && sd_res >= 1e-6) {
      ir <- sum(sub_res) / (sd_res * sqrt(eval_n))
      if (is.finite(ir)) ir_vec[i] <- ir
    }
  }

  fin_idx <- which(is.finite(ir_vec))
  use_cs <- length(fin_idx) >= 5L
  pct_vec <- rep(0.5, k)
  if (use_cs) {
    ranks <- rank(ir_vec[fin_idx], ties.method = "average")
    pct_vec[fin_idx] <- (ranks - 1) / (length(fin_idx) - 1)
  }

  lapply(seq_len(k), function(i) {
    tk <- items[[i]]$ticker
    bars <- items[[i]]$bars
    n <- nrow(bars)
    lc <- if (n > 0L) q_safe_num(tail(bars$c, 1), 0) else 0
    atr14 <- q_atr(bars, 14L)
    if (!is.finite(atr14) || atr14 <= 1e-6) atr14 <- max(lc * 0.015, 0.01)

    if (!is.finite(ir_vec[i])) {
      return(list(
        ticker = tk, score = 0, confidence = 0.1, side = "hold",
        stop = max(0.01, lc - 2.5 * atr14), target = lc + 4.0 * atr14,
        diagnostics = list(resid_ir = 0, resid_pct = 0.5, beta = 0),
        note = "Insufficient bars (<62) for cs_residual_momentum"
      ))
    }

    ir <- ir_vec[i]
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
      if (ir >= 1.2) {
        raw <- min(90, 25 + (ir - 1.2) * 30)
      } else if (ir <= -1.2) {
        raw <- -min(90, 25 + (-ir - 1.2) * 30)
      } else {
        raw <- max(-4, min(4, ir * 3))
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
        resid_ir = round(ir, 3),
        resid_pct = round(p, 3),
        beta = round(beta_vec[i], 3)
      ),
      note = sprintf("ResidMom pct=%.0f%%, IR=%.2f, beta=%.2f", p * 100, ir, beta_vec[i])
    )
  })
}

q_run_batch_algo(score_batch)

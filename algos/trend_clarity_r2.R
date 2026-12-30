# @name: Trend Clarity R2 (Vol-Scaled)
# @horizon: 1d
# @weight: 0.50
# @enabled: true
#
# Clenow / Barroso-Santa-Clara inspired smooth trend quality: fits closed-form
# linear regression to log(close) over 60 bars and scores risk-adjusted slope
# multiplied by R^2, damping vertical parabolic extensions (>3 ATR above fit).

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_stock <- function(ticker, horizon, bars) {
  n <- nrow(bars)
  lc <- if (n > 0L) q_safe_num(tail(bars$c, 1), 0) else 0
  atr14 <- q_atr(bars, 14L)
  if (!is.finite(atr14) || atr14 <= 1e-6) atr14 <- max(lc * 0.015, 0.01)

  if (n < 60L) {
    return(list(
      score = 0, confidence = 0.1, side = "hold",
      stop = max(0.01, lc - 2.5 * atr14), target = lc + 4.0 * atr14,
      diagnostics = list(clarity = 0, r2 = 0, ann_slope = 0),
      note = "Insufficient bars (<60) for trend_clarity_r2"
    ))
  }

  win_n <- 60L
  cs <- pmax(tail(bars$c, win_n), 1e-6)
  y <- log(cs)
  x <- seq_len(win_n)
  mx <- (win_n + 1) / 2
  my <- mean(y)
  dx <- x - mx
  dy <- y - my
  sxx <- sum(dx * dx)
  syy <- sum(dy * dy)
  sxy <- sum(dx * dy)

  if (!is.finite(syy) || syy <= 1e-12 || sxx <= 1e-12) {
    return(list(
      score = 0, confidence = 0.1, side = "hold",
      stop = max(0.01, lc - 2.5 * atr14), target = lc + 4.0 * atr14,
      diagnostics = list(clarity = 0, r2 = 0, ann_slope = 0),
      note = "Flat log-price series"
    ))
  }

  slope <- sxy / sxx
  intercept <- my - slope * mx
  r2 <- max(0, min(1, (sxy * sxy) / (sxx * syy)))

  lr <- diff(y)
  sd_daily <- sd(lr)
  if (!is.finite(sd_daily) || sd_daily <= 1e-6) sd_daily <- 0.01

  # Annualized risk-adjusted trend clarity = (ann_slope / ann_vol) * R^2
  ann_slope <- slope * 252
  ann_vol <- sd_daily * sqrt(252)
  clarity <- (ann_slope / max(ann_vol, 0.12)) * r2

  # Penalize vertical overextension far above/below the regression line.
  fit_last <- exp(intercept + slope * win_n)
  ext_atr <- (lc - fit_last) / max(atr14, 1e-6)
  damper <- 1.0
  if (clarity > 0 && ext_atr > 3.0) {
    damper <- max(0.25, 1.0 - (ext_atr - 3.0) * 0.25)
  } else if (clarity < 0 && ext_atr < -3.0) {
    damper <- max(0.25, 1.0 - (-ext_atr - 3.0) * 0.25)
  }

  raw <- clarity * 42.0 * damper
  # Keep weak/choppy R^2 (< 0.20) inside neutral [-4, +4].
  if (r2 < 0.20 || abs(raw) < 10) {
    raw <- max(-4, min(4, raw * 0.3))
  }

  score <- max(-100, min(100, raw))
  conf <- if (abs(score) > 5) min(0.92, 0.35 + 0.55 * r2) else 0.18
  side <- if (score >= 22) "long" else if (score <= -22) "short" else "hold"

  if (side == "short") {
    stop_px <- lc + 2.5 * atr14
    target_px <- max(0.01, lc - 4.0 * atr14)
  } else {
    stop_px <- max(0.01, lc - 2.5 * atr14)
    target_px <- lc + 4.0 * atr14
  }

  list(
    score = round(score, 2),
    confidence = round(conf, 3),
    side = side,
    stop = round(stop_px, 4),
    target = round(target_px, 4),
    diagnostics = list(
      clarity = round(clarity, 3),
      r2 = round(r2, 3),
      ann_slope = round(ann_slope, 3),
      ext_atr = round(ext_atr, 2)
    ),
    note = sprintf("R2=%.2f, slope=%.0f%%/yr, clarity=%.2f", r2, ann_slope * 100, clarity)
  )
}

q_run_algo(score_stock)

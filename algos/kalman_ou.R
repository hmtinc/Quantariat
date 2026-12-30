# @name: Kalman OU Mean Reversion
# @horizon: 1d
# @weight: 0.00
# @enabled: false
#
# AR(1) / Ornstein-Uhlenbeck half-life & stationarity-gated mean reversion.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_stock <- function(ticker, horizon, bars) {
  n <- nrow(bars)
  if (n < 30) {
    lc <- if (n > 0) tail(bars$c, 1) else 0
    return(list(score = 0, confidence = 0.1, side = "hold",
                stop = lc * 0.95, target = lc * 1.05,
                diagnostics = list(ou_half_life = 999),
                note = "Insufficient bars (<30) for kalman_ou"))
  }

  lp <- log(pmax(bars$c, 1e-6))
  win <- tail(lp, min(n, 60))
  mu <- mean(win)
  sd_w <- sd(win)
  if (!is.finite(sd_w) || sd_w < 1e-6) {
    lc <- tail(bars$c, 1)
    return(list(score = 0, confidence = 0.1, side = "hold",
                stop = lc * 0.96, target = lc * 1.04,
                diagnostics = list(ou_half_life = 999),
                note = "Flat series"))
  }

  x_lag <- win[-length(win)] - mu
  x_cur <- win[-1] - mu
  phi <- sum(x_lag * x_cur) / sum(x_lag * x_lag)
  half_life <- if (is.finite(phi) && phi > 0.01 && phi < 0.999) -log(2) / log(phi) else 999
  z <- (tail(win, 1) - mu) / sd_w

  # Only mean-revert when series is stationary (half-life 1..25 bars); keep non-stationary within [-4, +4]
  stationary <- (half_life >= 1 && half_life <= 25)
  raw <- if (stationary) -z * 42 else max(-4, min(4, -z * 2))
  score <- max(-100, min(100, raw))
  conf <- if (stationary) min(0.9, 0.45 + 0.45 * exp(-abs(half_life - 6) / 10)) else 0.2
  side <- if (score >= 22) "long" else if (score <= -22) "short" else "hold"
  lc <- tail(bars$c, 1)

  list(
    score = round(score, 2),
    confidence = round(conf, 2),
    side = side,
    stop = round(lc * 0.95, 4),
    target = round(exp(mu), 4),
    diagnostics = list(ou_half_life = round(half_life, 2), ou_z = round(z, 3)),
    note = sprintf("OU half-life=%.1f bars, z=%.2f, stationary=%s", half_life, z, stationary)
  )
}

q_run_algo(score_stock)

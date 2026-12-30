# @name: Bandt-Pompe Permutation Entropy
# @horizon: 1d
# @weight: 0.00
# @enabled: false
#
# Structured-vs-random-chop regime metric (lower entropy = cleaner structure).

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

perm_entropy_m3 <- function(x) {
  n <- length(x)
  if (n < 6) return(1.0)
  patterns <- vapply(1:(n - 2), function(i) {
    paste(order(x[i:(i + 2)]), collapse = "")
  }, character(1))
  p <- as.numeric(table(patterns)) / length(patterns)
  -sum(p * log(p)) / log(factorial(3))
}

score_stock <- function(ticker, horizon, bars) {
  n <- nrow(bars)
  if (n < 25) {
    lc <- if (n > 0) tail(bars$c, 1) else 0
    return(list(score = 0, confidence = 0.1, side = "hold",
                stop = lc * 0.95, target = lc * 1.05,
                diagnostics = list(perm_entropy = 1.0),
                note = "Insufficient bars (<25) for perm_entropy"))
  }

  win_c <- tail(bars$c, min(n, 40))
  lc <- tail(bars$c, 1)
  sd_c <- sd(win_c)
  if (!is.finite(sd_c) || sd_c < 1e-6) {
    return(list(score = 0, confidence = 0.1, side = "hold",
                stop = round(lc * 0.95, 4), target = round(lc * 1.05, 4),
                diagnostics = list(perm_entropy = 1.0),
                note = "Flat series (sd ~ 0)"))
  }

  pe <- perm_entropy_m3(win_c)
  mom <- (lc - bars$c[n - 5]) / max(bars$c[n - 5], 1e-6)
  dir <- if (mom >= 0) 1 else -1

  # Low entropy (<0.80) hints at non-random structure; near 1.0 is pure chop
  raw <- if (pe < 0.82) (0.85 - pe) * 120 * dir else 0

  list(
    score = round(max(-100, min(100, raw)), 2),
    confidence = round(max(0.1, 1.0 - pe * 0.7), 2),
    side = "hold",
    stop = round(lc * 0.95, 4),
    target = round(lc * 1.05, 4),
    diagnostics = list(perm_entropy = round(pe, 4)),
    note = sprintf("Permutation entropy=%.3f (%s)", pe, if (pe < 0.82) "structured" else "choppy")
  )
}

q_run_algo(score_stock)

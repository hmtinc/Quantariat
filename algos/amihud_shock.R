# @name: Amihud Illiquidity Shock Filter
# @horizon: 1d
# @weight: 0.001
# @enabled: true
#
# Measures thin-book air pockets via |return| / dollar_volume shock vs 20-bar baseline.

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_stock <- function(ticker, horizon, bars) {
  n <- nrow(bars)
  if (n < 22) {
    lc <- if (n > 0) tail(bars$c, 1) else 0
    return(list(score = 0, confidence = 0.2, side = "hold",
                stop = lc * 0.95, target = lc * 1.05,
                diagnostics = list(amihud_shock = 1.0),
                note = "Insufficient bars (<22) for amihud_shock"))
  }

  ret <- abs(diff(bars$c) / pmax(bars$c[-n], 1e-6))
  dvol <- pmax(bars$c[-1] * bars$v[-1], 1.0)
  illiq <- ret / dvol

  cur <- tail(illiq, 1)
  med <- median(tail(illiq, 21)[1:20])
  shock <- if (is.finite(med) && med > 0) cur / med else 1.0

  # Negative score when illiquidity spikes sharply (warns combiner / LLM gate);
  # keep normal liquid days inside neutral [-4, +4] band so it doesn't cast a bull vote.
  raw <- if (shock >= 3.0) -min(90, (shock - 1.0) * 20) else if (shock < 1.0) 3 else 0
  lc <- tail(bars$c, 1)

  list(
    score = round(raw, 2),
    confidence = 0.7,
    side = if (shock >= 3.0) "hold" else "hold",
    stop = round(lc * 0.95, 4),
    target = round(lc * 1.05, 4),
    diagnostics = list(amihud_shock = round(shock, 3)),
    note = sprintf("Amihud shock=%.2fx median%s", shock, if (shock >= 3.0) " (VETO)" else "")
  )
}

q_run_algo(score_stock)

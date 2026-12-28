# @name: Template Algorithm
# @horizon: 1d
# @weight: 1.0
# @enabled: false

.args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .args, value = TRUE)
.script_dir <- if (length(.file_arg) > 0) dirname(sub("^--file=", "", .file_arg[[1]])) else "algos"
source(file.path(.script_dir, "_json_io.R"))

score_stock <- function(ticker, horizon, bars) {
  last_close <- if (nrow(bars) > 0) tail(bars$c, 1) else 0
  list(
    score = 0,
    confidence = 0,
    side = "hold",
    stop = last_close * 0.96,
    target = last_close * 1.06,
    diagnostics = list(),
    note = "Template algorithm (no signal)"
  )
}

q_run_algo(score_stock)

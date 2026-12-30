# Pure base-R point-in-time historical replay driver (zero CRAN packages).
# Prefixed with '_' so AlgoRegistry ignores it automatically.
#
# Usage:
#   Rscript --vanilla _backtest_driver.R <algo_path> <bars_csv> <out_csv> <start_ts> <end_ts> [window_bars]
#
# Guarantees zero look-ahead bias: on each date t, every algorithm (including
# cross-sectional batch scripts) only sees bars with timestamp <= t.

args <- commandArgs(trailingOnly = TRUE)
if (length(args) < 5L) {
  stop("Usage: _backtest_driver.R <algo_path> <bars_csv> <out_csv> <start_ts> <end_ts> [window_bars]")
}

algo_path <- normalizePath(args[[1L]], mustWork = TRUE)
bars_csv <- normalizePath(args[[2L]], mustWork = TRUE)
out_csv <- args[[3L]]
start_ts <- as.numeric(args[[4L]])
end_ts <- as.numeric(args[[5L]])
window_bars <- if (length(args) >= 6L) as.integer(args[[6L]]) else 120L
if (!is.finite(window_bars) || window_bars < 10L) window_bars <- 120L

# Locate and load shared JSON/math helpers from the script directory.
.full_args <- commandArgs(trailingOnly = FALSE)
.file_arg <- grep("^--file=", .full_args, value = TRUE)
.driver_dir <- if (length(.file_arg) > 0L) dirname(sub("^--file=", "", .file_arg[[1L]])) else dirname(algo_path)
.json_io_path <- file.path(.driver_dir, "_json_io.R")
if (!file.exists(.json_io_path)) {
  .json_io_path <- file.path(dirname(algo_path), "_json_io.R")
}

# Build isolated environment for the target algorithm script.
algo_env <- new.env(parent = globalenv())
sys.source(.json_io_path, envir = algo_env)

captured_mode <- NULL
captured_fn <- NULL

# Override q_run_algo / q_run_batch_algo inside algo_env so sourcing the
# algorithm captures its scoring function verbatim without touching stdin/stdout.
algo_env$q_run_algo <- function(score_fn) {
  captured_mode <<- "single"
  captured_fn <<- score_fn
  invisible(NULL)
}
algo_env$q_run_batch_algo <- function(batch_fn) {
  captured_mode <<- "batch"
  captured_fn <<- batch_fn
  invisible(NULL)
}

# Intercept source() calls to "_json_io.R" inside the algorithm script so they
# do not overwrite our captured q_run_algo / q_run_batch_algo hooks.
algo_env$source <- function(file, local = FALSE, ...) {
  if (is.character(file) && length(file) == 1L && grepl("_json_io\\.R$", file)) {
    return(invisible(NULL))
  }
  base::source(file, local = algo_env, ...)
}

# Override commandArgs() inside algo_env so --file= resolves to algo_path.
algo_env$commandArgs <- function(trailingOnly = FALSE) {
  if (isTRUE(trailingOnly)) return(character(0))
  c(paste0("--file=", algo_path))
}

sys.source(algo_path, envir = algo_env)

if (is.null(captured_mode) || is.null(captured_fn)) {
  stop(paste0("Algorithm did not call q_run_algo or q_run_batch_algo: ", algo_path))
}

# Read historical OHLCV panel once via C-level read.csv.
df_all <- read.csv(bars_csv, stringsAsFactors = FALSE)
if (nrow(df_all) == 0L) {
  writeLines("t,ticker,score,confidence,side,stop,target,gkyz_vol,ou_half_life,amihud_shock,perm_entropy", out_csv)
  quit(save = "no", status = 0L)
}

df_all$t <- as.numeric(df_all$t)
df_all$o <- as.numeric(df_all$o)
df_all$h <- as.numeric(df_all$h)
df_all$l <- as.numeric(df_all$l)
df_all$c <- as.numeric(df_all$c)
df_all$v <- as.numeric(df_all$v)
df_all <- df_all[order(df_all$ticker, df_all$t), , drop = FALSE]

# Pre-split bars per ticker and build timestamp -> row-index lookup.
tickers <- unique(df_all$ticker)
tk_data <- vector("list", length(tickers))
names(tk_data) <- tickers
for (i in seq_along(tickers)) {
  tk <- tickers[[i]]
  sub_df <- df_all[df_all$ticker == tk, c("t", "o", "h", "l", "c", "v"), drop = FALSE]
  rownames(sub_df) <- NULL
  tk_data[[i]] <- list(
    ticker = tk,
    bars = sub_df,
    ts = sub_df$t,
    n = nrow(sub_df)
  )
}

all_dates <- sort(unique(df_all$t))
eval_dates <- all_dates[all_dates >= start_ts & all_dates <= end_ts]
if (length(eval_dates) == 0L) {
  writeLines("t,ticker,score,confidence,side,stop,target,gkyz_vol,ou_half_life,amihud_shock,perm_entropy", out_csv)
  quit(save = "no", status = 0L)
}

# Helper to pull a named finite diagnostic or NA_real_.
get_diag <- function(diag_list, key) {
  if (is.null(diag_list) || !is.list(diag_list)) return(NA_real_)
  val <- diag_list[[key]]
  if (is.null(val) || length(val) != 1L) return(NA_real_)
  num <- suppressWarnings(as.numeric(val))
  if (!is.finite(num)) return(NA_real_)
  num
}

# Track current pointer per ticker for O(1) chronological advancing.
ptrs <- integer(length(tickers))

con <- file(out_csv, open = "wt")
on.exit(close(con), add = TRUE)
writeLines("t,ticker,score,confidence,side,stop,target,gkyz_vol,ou_half_life,amihud_shock,perm_entropy", con)

sanitize <- algo_env$q_sanitize_result

# Collect output in per-date chunks to minimize write overhead.
for (d in eval_dates) {
  active_idx <- integer(0)
  for (i in seq_along(tickers)) {
    td <- tk_data[[i]]
    p <- ptrs[[i]]
    while (p < td$n && td$ts[[p + 1L]] <= d) {
      p <- p + 1L
    }
    ptrs[[i]] <- p
    if (p > 0L && td$ts[[p]] == d) {
      active_idx <- c(active_idx, i)
    }
  }
  if (length(active_idx) == 0L) next

  if (captured_mode == "single") {
    n_act <- length(active_idx)
    res_list <- vector("list", n_act)
    for (j in seq_len(n_act)) {
      i <- active_idx[[j]]
      td <- tk_data[[i]]
      end_i <- ptrs[[i]]
      start_i <- max(1L, end_i - window_bars + 1L)
      sub_bars <- td$bars[start_i:end_i, , drop = FALSE]
      raw_r <- captured_fn(td$ticker, "1d", sub_bars)
      res_list[[j]] <- sanitize(td$ticker, raw_r)
    }
  } else {
    n_act <- length(active_idx)
    items <- vector("list", n_act)
    for (j in seq_len(n_act)) {
      i <- active_idx[[j]]
      td <- tk_data[[i]]
      end_i <- ptrs[[i]]
      start_i <- max(1L, end_i - window_bars + 1L)
      items[[j]] <- list(
        ticker = td$ticker,
        horizon = "1d",
        bars = td$bars[start_i:end_i, , drop = FALSE]
      )
    }
    raw_batch <- captured_fn(items)
    res_list <- vector("list", n_act)
    for (j in seq_len(n_act)) {
      r <- if (j <= length(raw_batch)) raw_batch[[j]] else list(
        score = 0, confidence = 0.1, side = "hold", stop = 0, target = 0,
        diagnostics = list(), note = "Missing batch result"
      )
      tk_name <- if (!is.null(r$ticker) && nzchar(as.character(r$ticker))) r$ticker else items[[j]]$ticker
      res_list[[j]] <- sanitize(tk_name, r)
    }
  }

  # Emit CSV lines for date d.
  lines <- character(length(res_list))
  for (j in seq_along(res_list)) {
    r <- res_list[[j]]
    dg <- r$diagnostics
    fmt_opt <- function(x) if (is.finite(x)) sprintf("%.8g", x) else ""
    lines[[j]] <- paste(
      sprintf("%.0f", d),
      r$ticker,
      sprintf("%.4g", r$score),
      sprintf("%.4g", r$confidence),
      r$side,
      sprintf("%.6g", r$stop),
      sprintf("%.6g", r$target),
      fmt_opt(get_diag(dg, "gkyz_vol")),
      fmt_opt(get_diag(dg, "ou_half_life")),
      fmt_opt(get_diag(dg, "amihud_shock")),
      fmt_opt(get_diag(dg, "perm_entropy")),
      sep = ","
    )
  }
  writeLines(lines, con)
}

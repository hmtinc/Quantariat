# Pure base-R JSON I/O helper (no CRAN packages required).
# Ignored by AlgoRegistry because filename starts with '_'.

.q_skip_ws <- function(s, i, n) {
  while (i <= n) {
    ch <- substr(s, i, i)
    if (ch == " " || ch == "\t" || ch == "\n" || ch == "\r") {
      i <- i + 1L
    } else {
      break
    }
  }
  i
}

.q_parse_string <- function(s, i, n) {
  i <- i + 1L # skip opening '"'
  out <- character(0)
  while (i <= n) {
    ch <- substr(s, i, i)
    if (ch == "\"") {
      return(list(val = paste0(out, collapse = ""), pos = i + 1L))
    }
    if (ch == "\\") {
      i <- i + 1L
      esc <- substr(s, i, i)
      out <- c(out, switch(esc,
        "\"" = "\"",
        "\\" = "\\",
        "/" = "/",
        "n" = "\n",
        "r" = "\r",
        "t" = "\t",
        esc
      ))
      i <- i + 1L
    } else {
      out <- c(out, ch)
      i <- i + 1L
    }
  }
  stop("Unterminated JSON string")
}

.q_parse_value <- function(s, i, n) {
  i <- .q_skip_ws(s, i, n)
  ch <- substr(s, i, i)
  if (ch == "{") {
    i <- .q_skip_ws(s, i + 1L, n)
    obj <- list()
    if (substr(s, i, i) == "}") return(list(val = obj, pos = i + 1L))
    repeat {
      i <- .q_skip_ws(s, i, n)
      k <- .q_parse_string(s, i, n)
      i <- .q_skip_ws(s, k$pos, n) + 1L # skip ':'
      v <- .q_parse_value(s, i, n)
      obj[[k$val]] <- v$val
      i <- .q_skip_ws(s, v$pos, n)
      sep <- substr(s, i, i)
      i <- i + 1L
      if (sep == "}") break
    }
    return(list(val = obj, pos = i))
  }
  if (ch == "[") {
    i <- .q_skip_ws(s, i + 1L, n)
    arr <- list()
    if (substr(s, i, i) == "]") return(list(val = arr, pos = i + 1L))
    idx <- 1L
    repeat {
      v <- .q_parse_value(s, i, n)
      arr[[idx]] <- v$val
      idx <- idx + 1L
      i <- .q_skip_ws(s, v$pos, n)
      sep <- substr(s, i, i)
      i <- i + 1L
      if (sep == "]") break
    }
    return(list(val = arr, pos = i))
  }
  if (ch == "\"") return(.q_parse_string(s, i, n))
  if (substr(s, i, i + 3L) == "true") return(list(val = TRUE, pos = i + 4L))
  if (substr(s, i, i + 4L) == "false") return(list(val = FALSE, pos = i + 5L))
  if (substr(s, i, i + 3L) == "null") return(list(val = NULL, pos = i + 4L))

  start <- i
  while (i <= n) {
    c2 <- substr(s, i, i)
    if (grepl("[0-9eE+\\-\\.]", c2)) {
      i <- i + 1L
    } else {
      break
    }
  }
  list(val = as.numeric(substr(s, start, i - 1L)), pos = i)
}

q_json_escape <- function(x) {
  x <- gsub("\\\\", "\\\\\\\\", as.character(x))
  x <- gsub("\"", "\\\\\"", x)
  x <- gsub("\n", "\\\\n", x)
  x <- gsub("\r", "\\\\r", x)
  x <- gsub("\t", "\\\\t", x)
  x
}

q_to_json <- function(x) {
  if (is.null(x)) return("null")
  if (is.logical(x) && length(x) == 1L) return(if (isTRUE(x)) "true" else "false")
  if (is.numeric(x) && length(x) == 1L) {
    if (!is.finite(x)) return("null")
    return(sprintf("%.8g", x))
  }
  if (is.character(x) && length(x) == 1L) {
    return(paste0("\"", q_json_escape(x), "\""))
  }
  if (is.list(x)) {
    nms <- names(x)
    if (!is.null(nms)) {
      parts <- vapply(seq_along(x), function(idx) {
        paste0("\"", q_json_escape(nms[[idx]]), "\":", q_to_json(x[[idx]]))
      }, character(1))
      return(paste0("{", paste(parts, collapse = ","), "}"))
    }
    parts <- vapply(x, q_to_json, character(1))
    return(paste0("[", paste(parts, collapse = ","), "]"))
  }
  "null"
}

q_read_batch <- function() {
  raw <- paste(readLines(file("stdin"), warn = FALSE), collapse = "\n")
  if (!nzchar(trimws(raw))) return(list())
  .q_parse_value(raw, 1L, nchar(raw))$val
}

q_write_results <- function(results) {
  cat(q_to_json(results), "\n", sep = "")
}

q_safe_num <- function(x, fallback = 0) {
  v <- suppressWarnings(as.numeric(x))
  if (length(v) != 1L || !is.finite(v)) return(fallback)
  v
}

q_sanitize_diagnostics <- function(diag) {
  if (is.null(diag) || !is.list(diag) || length(diag) == 0L) return(list())
  out <- list()
  nms <- names(diag)
  for (i in seq_along(diag)) {
    k <- if (!is.null(nms) && nzchar(nms[[i]])) nms[[i]] else paste0("d", i)
    out[[k]] <- q_safe_num(diag[[i]], 0)
  }
  out
}

q_sanitize_result <- function(ticker, res) {
  score <- max(-100, min(100, q_safe_num(res$score, 0)))
  conf <- max(0, min(1, q_safe_num(res$confidence, 0.1)))
  side <- as.character(if (is.null(res$side) || length(res$side) == 0L) "hold" else res$side[[1]])
  if (!(side %in% c("long", "short", "hold"))) side <- "hold"
  stop_px <- q_safe_num(res$stop, 0)
  target_px <- q_safe_num(res$target, 0)
  note <- as.character(if (is.null(res$note) || length(res$note) == 0L) "" else res$note[[1]])
  list(
    ticker = as.character(ticker),
    score = round(score, 2),
    confidence = round(conf, 3),
    side = side,
    stop = round(stop_px, 4),
    target = round(target_px, 4),
    diagnostics = q_sanitize_diagnostics(res$diagnostics),
    note = note
  )
}

q_parse_candles_df <- function(candles) {
  if (is.null(candles) || !is.list(candles)) {
    return(data.frame(t = numeric(0), o = numeric(0), h = numeric(0),
                      l = numeric(0), c = numeric(0), v = numeric(0)))
  }
  c_num <- function(field) {
    raw <- candles[[field]]
    if (is.null(raw) || length(raw) == 0L) return(numeric(0))
    as.numeric(unlist(raw))
  }
  t_v <- c_num("t")
  o_v <- c_num("o")
  h_v <- c_num("h")
  l_v <- c_num("l")
  c_v <- c_num("c")
  v_v <- c_num("v")
  n <- min(length(t_v), length(o_v), length(h_v), length(l_v), length(c_v), length(v_v))
  if (n <= 0L) {
    return(data.frame(t = numeric(0), o = numeric(0), h = numeric(0),
                      l = numeric(0), c = numeric(0), v = numeric(0)))
  }
  data.frame(
    t = t_v[seq_len(n)],
    o = o_v[seq_len(n)],
    h = h_v[seq_len(n)],
    l = l_v[seq_len(n)],
    c = c_v[seq_len(n)],
    v = v_v[seq_len(n)]
  )
}

q_atr <- function(bars, period = 14L) {
  n <- nrow(bars)
  if (n < 2L) {
    if (n == 1L) return(max(0, q_safe_num(bars$h[1] - bars$l[1], 0)))
    return(0)
  }
  prev_c <- bars$c[-n]
  tr <- pmax(
    bars$h[-1] - bars$l[-1],
    abs(bars$h[-1] - prev_c),
    abs(bars$l[-1] - prev_c)
  )
  tr[!is.finite(tr)] <- 0
  k <- min(length(tr), as.integer(period))
  mean(tail(tr, k))
}

q_wilder_rsi <- function(closes, period = 14L) {
  n <- length(closes)
  p <- as.integer(period)
  if (n < p + 1L) return(50)
  deltas <- diff(closes)
  deltas[!is.finite(deltas)] <- 0
  gains <- pmax(deltas, 0)
  losses <- pmax(-deltas, 0)
  avg_gain <- mean(gains[seq_len(p)])
  avg_loss <- mean(losses[seq_len(p)])
  if (length(deltas) > p) {
    for (i in (p + 1L):length(deltas)) {
      avg_gain <- (avg_gain * (p - 1) + gains[i]) / p
      avg_loss <- (avg_loss * (p - 1) + losses[i]) / p
    }
  }
  if (!is.finite(avg_gain) || !is.finite(avg_loss)) return(50)
  if (avg_loss <= 1e-12 && avg_gain <= 1e-12) return(50)
  if (avg_loss <= 1e-12) return(100)
  rs <- avg_gain / avg_loss
  100 - (100 / (1 + rs))
}

q_run_algo <- function(score_fn) {
  batch <- q_read_batch()
  if (length(batch) == 0L) {
    q_write_results(list())
    return(invisible(NULL))
  }
  out <- lapply(batch, function(item) {
    df <- q_parse_candles_df(item$candles)
    res <- score_fn(item$ticker, item$horizon, df)
    q_sanitize_result(item$ticker, res)
  })
  q_write_results(out)
}

q_run_batch_algo <- function(batch_fn) {
  batch <- q_read_batch()
  if (length(batch) == 0L) {
    q_write_results(list())
    return(invisible(NULL))
  }
  items <- lapply(batch, function(item) {
    list(
      ticker = as.character(item$ticker),
      horizon = as.character(if (is.null(item$horizon)) "1d" else item$horizon),
      bars = q_parse_candles_df(item$candles)
    )
  })
  raw_results <- batch_fn(items)
  out <- lapply(seq_along(items), function(idx) {
    r <- if (idx <= length(raw_results)) raw_results[[idx]] else list(score = 0, confidence = 0.1, side = "hold", stop = 0, target = 0, diagnostics = list(), note = "Missing batch result")
    tk <- if (!is.null(r$ticker) && nzchar(as.character(r$ticker))) r$ticker else items[[idx]]$ticker
    q_sanitize_result(tk, r)
  })
  q_write_results(out)
}

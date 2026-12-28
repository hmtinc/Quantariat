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

q_run_algo <- function(score_fn) {
  # Locate _json_io.R relative to script
  batch <- q_read_batch()
  out <- lapply(batch, function(item) {
    candles <- item$candles
    c_num <- function(field) as.numeric(unlist(candles[[field]]))
    df <- data.frame(
      t = c_num("t"),
      o = c_num("o"),
      h = c_num("h"),
      l = c_num("l"),
      c = c_num("c"),
      v = c_num("v")
    )
    res <- score_fn(item$ticker, item$horizon, df)
    list(
      ticker = item$ticker,
      score = max(-100, min(100, as.numeric(res$score))),
      confidence = max(0, min(1, as.numeric(res$confidence))),
      side = as.character(res$side),
      stop = as.numeric(res$stop),
      target = as.numeric(res$target),
      diagnostics = if (is.null(res$diagnostics)) list() else res$diagnostics,
      note = as.character(res$note)
    )
  })
  q_write_results(out)
}

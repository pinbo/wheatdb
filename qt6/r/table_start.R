# Made by WheatDB. Reads the data and defines a few helpers.
options(width = 110, warn = 1, digits = 5)
data <- read.csv("data.csv", check.names = FALSE, na.strings = "", encoding = "UTF-8", colClasses = "character")

# Stops with a clear message if a package is missing
need <- function(package) {
  if (!requireNamespace(package, quietly = TRUE))
    stop("This script needs the R package \"", package, "\". Install it once in R with:  install.packages(\"",
         package, "\")", call. = FALSE)
  suppressWarnings(suppressPackageStartupMessages(library(package, character.only = TRUE)))
}

# The rows with a number in a column, with the number as y. The columns chosen in Compare, And and Block are the
# factors group, second and block. Rows that are blank in one of them are left out.
with_value <- function(name = value) {
  d <- data[!is.na(data[[name]]), , drop = FALSE]
  roles <- list(group = group, second = second, block = block)
  chosen <- lapply(roles, function(column) if (!is.null(column)) as.character(d[[column]]))
  d$y <- d[[name]]
  for (role in names(chosen)) if (!is.null(chosen[[role]])) d[[role]] <- factor(chosen[[role]])
  if (!is.null(block) && !is.null(second) && block_within) d$block <- interaction(d$second, d$block, drop = TRUE)
  for (role in names(chosen)) if (!is.null(chosen[[role]])) d <- d[!is.na(d[[role]]), , drop = FALSE]
  if (!nrow(d)) stop("There are no numbers in ", name, " in the chosen rows.", call. = FALSE)
  droplevels(d)
}
need_group <- function() if (is.null(group)) stop("Choose on the left what to compare.", call. = FALSE)

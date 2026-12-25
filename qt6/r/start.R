# Made by WheatDB. Reads the plots and defines a few helpers.
options(width = 110, warn = 1, digits = 5)
plots <- read.csv("plots.csv", check.names = FALSE, na.strings = "", encoding = "UTF-8",
                  colClasses = c(trial = "character", location = "character", barcode = "character", plot = "character",
                                 line = "character", pedigree = "character", stage = "character", check = "logical",
                                 rep = "character", block = "character"))
for (name in c("trial", "location", "line", "rep", "block")) plots[[name]] <- factor(plots[[name]])

# Stops with a clear message if a package is missing
need <- function(package) {
  if (!requireNamespace(package, quietly = TRUE))
    stop("This script needs the R package \"", package, "\". Install it once in R with:  install.packages(\"",
         package, "\")", call. = FALSE)
  suppressWarnings(suppressPackageStartupMessages(library(package, character.only = TRUE)))
}

# The plots with a value of a trait, with the value as y
with_trait <- function(name = trait) {
  d <- plots[!is.na(plots[[name]]), ]
  d$y <- d[[name]]
  if (!nrow(d)) stop("There are no values of ", name, " in the selected trials.", call. = FALSE)
  droplevels(d)
}

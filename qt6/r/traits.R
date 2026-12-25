# All traits together: correlations of line means and principal components
number <- traits[sapply(plots[traits], is.numeric)]
if (length(number) < 2) stop("At least 2 numeric traits are needed.", call. = FALSE)
centred <- sapply(number, function(t) plots[[t]] - ave(plots[[t]], plots$trial, FUN = function(x) mean(x, na.rm = TRUE)))
means <- apply(centred, 2, function(x) tapply(x, plots$line, mean, na.rm = TRUE))   # trial averages are taken out
means[is.nan(means)] <- NA
correlation <- cor(means, use = "pairwise.complete.obs")
print(round(correlation, 2))
short <- abbreviate(number, 12)
pairs(means, labels = short, pch = 19, cex = 0.4, col = "#2a78d680", main = "Line means, as differences from the trial average")

complete <- means[complete.cases(means), , drop = FALSE]
complete <- complete[, apply(complete, 2, sd) > 0, drop = FALSE]
if (nrow(complete) > 3 && ncol(complete) > 1) {
  parts <- prcomp(complete, scale. = TRUE)
  print(summary(parts))
  biplot(parts, cex = c(0.45, 0.8), col = c("grey50", "#2a78d6"), main = "Principal components")
}
result <- data.frame(trait = number, round(correlation, 3), row.names = NULL, check.names = FALSE)

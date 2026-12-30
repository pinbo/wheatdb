# All checked columns together: correlations and principal components
if (length(values) < 2) stop("Check at least two columns on the left.", call. = FALSE)
numbers <- as.matrix(data[values])
correlation <- cor(numbers, use = "pairwise.complete.obs")
print(round(correlation, 2))
if (length(values) <= 12) pairs(numbers, labels = abbreviate(values, 12), pch = 19, cex = 0.4, col = "#2a78d680")

keep <- complete.cases(numbers)
complete <- numbers[keep, , drop = FALSE]
complete <- complete[, apply(complete, 2, function(x) length(x) > 1 && sd(x) > 0), drop = FALSE]
cat("\n", nrow(complete), " of ", nrow(numbers), " rows have numbers in all of these columns.\n", sep = "")
if (nrow(complete) > 3 && ncol(complete) > 1) {
  parts <- prcomp(complete, scale. = TRUE)
  print(summary(parts))
  share <- round(100 * parts$sdev^2 / sum(parts$sdev^2), 1)
  groups <- if (is.null(group)) factor(rep("all", nrow(complete))) else factor(data[[group]][keep])
  few <- nlevels(groups) <= 8   # more colors cannot be told apart
  colors <- if (few && nlevels(groups) > 1) hcl.colors(nlevels(groups), "Dark 3")[groups] else "#2a78d6"
  plot(parts$x[, 1:2], pch = 19, cex = 0.7, col = colors, main = "Principal components",
       xlab = paste0("PC1 (", share[1], "%)"), ylab = paste0("PC2 (", share[2], "%)"))
  if (few && nlevels(groups) > 1) legend("topright", levels(groups), pch = 19, col = hcl.colors(nlevels(groups), "Dark 3"), cex = 0.8, title = group)
  biplot(parts, cex = c(0.4, 0.8), col = c("grey60", "#2a78d6"), main = "Rows and columns")
}
result <- data.frame(column = values, round(correlation, 3), row.names = NULL, check.names = FALSE)

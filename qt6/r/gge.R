# GGE biplot: which line wins where. Lines near an arrow do well in that trial.
d <- with_trait()
if (nlevels(d$trial) < 3) stop("Select at least 3 trials that share lines.", call. = FALSE)
m <- tapply(d$y, list(d$line, d$trial), mean)
complete <- m[rowSums(is.na(m)) == 0, , drop = FALSE]
cat(nrow(complete), "of", nrow(m), "lines were in all", ncol(m), "trials and are used.\n")
if (nrow(complete) < 3) stop("At least 3 lines must be in all selected trials.", call. = FALSE)

z <- scale(complete)                       # each trial has mean 0 and SD 1
s <- svd(z)
share <- round(100 * s$d^2 / sum(s$d^2), 1)
lines <- s$u[, 1:2] %*% diag(sqrt(s$d[1:2])); trials <- s$v[, 1:2] %*% diag(sqrt(s$d[1:2]))
if (mean(trials[, 1]) < 0) { lines[, 1] <- -lines[, 1]; trials[, 1] <- -trials[, 1] }
trials <- trials * max(abs(lines)) / max(abs(trials))
limit <- range(lines, trials, 0) * 1.15
plot(lines, xlim = limit, ylim = limit, asp = 1, pch = 19, cex = 0.6, col = "grey40",
     xlab = paste0("PC1 (", share[1], "%)"), ylab = paste0("PC2 (", share[2], "%)"), main = paste("GGE biplot,", trait))
abline(h = 0, v = 0, col = "grey85")
text(lines, rownames(complete), pos = 3, cex = 0.6)
arrows(0, 0, trials[, 1], trials[, 2], length = 0.08, col = "#2a78d6")
text(trials * 1.06, colnames(complete), col = "#2a78d6", cex = 0.8)
polygon(lines[chull(lines), ], border = "#d9822b", lty = 2)
result <- data.frame(line = rownames(complete), round(complete, 2), PC1 = round(lines[, 1], 2), PC2 = round(lines[, 2], 2),
                     row.names = NULL, check.names = FALSE)
result <- result[order(-result$PC1), ]

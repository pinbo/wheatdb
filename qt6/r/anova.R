# ANOVA of one trial, with checks of the assumptions and Tukey groups
# Design: RCBD. For a CRD use  y ~ line;  for blocks in reps use  y ~ rep/block + line
d <- with_trait()
d <- droplevels(d[d$trial == d$trial[1], ])   # the first trial selected
cat("Trial", levels(d$trial), "-", trait, "\n\n")

one_rep <- nlevels(d$rep) < 2
model <- if (one_rep) aov(y ~ line, d) else aov(y ~ rep + line, d)
print(summary(model))
cat("\nCV (%):", round(100 * sigma(model) / mean(d$y), 1), "\n")

# Are the residuals normal, with the same variance everywhere?
print(shapiro.test(residuals(model)))
par(mfrow = c(1, 2))
plot(fitted(model), rstandard(model), xlab = "Fitted", ylab = "Standardized residual", main = "Equal variance?")
abline(h = c(-3, 0, 3), lty = c(2, 1, 2), col = "grey50")
qqnorm(rstandard(model), main = "Normal?"); qqline(rstandard(model))
par(mfrow = c(1, 1))

# Means with groups: lines with a letter in common do not differ (Tukey, 0.05)
groups <- function(means, critical) {
  means <- sort(means, decreasing = TRUE); n <- length(means); sets <- list()
  for (i in 1:n) {
    last <- max(which(means[i] - means <= critical))
    if (!length(sets) || last > max(sets[[length(sets)]])) sets[[length(sets) + 1]] <- i:last
  }
  symbols <- c(letters, LETTERS, paste0(rep(letters, each = 26), letters))
  sapply(1:n, function(i) paste(symbols[which(sapply(sets, function(s) i %in% s))], collapse = ""))
}
means <- sort(tapply(d$y, d$line, mean), decreasing = TRUE)
reps <- 1 / mean(1 / table(d$line))
hsd <- qtukey(0.95, length(means), df.residual(model)) * sigma(model) / sqrt(reps)
cat("Tukey HSD:", round(hsd, 2), "\n")
result <- data.frame(line = names(means), mean = round(as.numeric(means), 2),
                     plots = as.integer(table(d$line)[names(means)]), group = groups(means, hsd))

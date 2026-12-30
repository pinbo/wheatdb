# ANOVA of the chosen groups, with checks of the assumptions and Tukey groups
need_group()
d <- with_value()
terms <- c(if (!is.null(block)) "block", "group", if (!is.null(second)) c("second", "group:second"))
model <- aov(as.formula(paste("y ~", paste(terms, collapse = " + "))), d)
cat(value, "- group:", group, if (!is.null(second)) paste("- second:", second), if (!is.null(block)) paste("- block:", block), "\n\n")
print(summary(model))
if (df.residual(model) < 1) stop("There are no repeated rows, so there is no error to test against.", call. = FALSE)
cat("\nCV (%):", round(100 * sigma(model) / mean(d$y), 1), "\n")

# Are the residuals normal, with the same variance everywhere?
if (nrow(d) <= 5000) print(shapiro.test(residuals(model)))
par(mfrow = c(1, 2))
plot(fitted(model), residuals(model) / sigma(model), xlab = "Fitted", ylab = "Standardized residual", main = "Equal variance?")
abline(h = c(-3, 0, 3), lty = c(2, 1, 2), col = "grey50")
qqnorm(residuals(model), main = "Normal?"); qqline(residuals(model))
par(mfrow = c(1, 1))

# Means with groups: those with a letter in common do not differ (Tukey, 0.05)
letters_for <- function(means, critical) {
  means <- sort(means, decreasing = TRUE); n <- length(means); sets <- list()
  for (i in 1:n) {
    last <- max(which(means[i] - means <= critical))
    if (!length(sets) || last > max(sets[[length(sets)]])) sets[[length(sets) + 1]] <- i:last
  }
  symbols <- c(letters, LETTERS, paste0(rep(letters, each = 26), letters))
  sapply(1:n, function(i) paste(symbols[which(sapply(sets, function(s) i %in% s))], collapse = ""))
}
means <- sort(tapply(d$y, d$group, mean), decreasing = TRUE)
rows <- table(d$group)[names(means)]
hsd <- qtukey(0.95, length(means), df.residual(model)) * sigma(model) / sqrt(1 / mean(1 / rows))
cat("\nTukey HSD (0.05):", round(hsd, 3), "\n")
result <- data.frame(group = names(means), rows = as.integer(rows), mean = round(as.numeric(means), 3), letters = letters_for(means, hsd))

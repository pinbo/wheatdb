# Regression of the first checked column on the other checked columns
if (length(values) < 2) stop("Check at least two columns on the left.", call. = FALSE)
y <- value                      # the column chosen above is explained
x <- setdiff(values, y)         # by the others
d <- data[complete.cases(data[c(y, x)]), c(y, x)]
cat(nrow(d), "rows have numbers in all of these columns.\n")
if (nrow(d) < length(x) + 3) stop("Too few rows for so many columns.", call. = FALSE)
model <- lm(reformulate(sprintf("`%s`", x), as.name(y)), d)
print(summary(model))
result <- data.frame(term = c("(Intercept)", x), round(summary(model)$coefficients[, 1:4, drop = FALSE], 5), row.names = NULL, check.names = FALSE)
plot(fitted(model), d[[y]], xlab = "Predicted", ylab = y, pch = 19, col = "#2a78d680",
     main = paste0("R2 = ", round(summary(model)$r.squared, 3)))
abline(0, 1, lty = 2, col = "grey50")

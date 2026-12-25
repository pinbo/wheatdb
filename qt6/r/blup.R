# BLUPs and heritability: lines are random, so means of lines with few plots shrink towards the average.
# Works for one trial or several. Ranges and passes within trials take care of the field.
need("mgcv")
d <- with_trait()
d$set <- interaction(d$trial, d$rep, drop = TRUE)
d$row <- interaction(d$trial, d$range, drop = TRUE)
d$column <- interaction(d$trial, d$pass, drop = TRUE)
several <- nlevels(d$trial) > 1
d$gxe <- interaction(d$line, d$trial, drop = TRUE)

terms <- c('s(line, bs = "re")', 's(row, bs = "re")', 's(column, bs = "re")')
if (several) terms <- c(terms, 's(gxe, bs = "re")')
if (nlevels(d$set) > 1) terms <- c("set", terms)
model <- bam(as.formula(paste("y ~", paste(terms, collapse = " + "))), data = d, method = "fREML", discrete = TRUE)

variance <- model$sig2 / model$sp
names(variance) <- c("line", "range", "pass", if (several) "line x trial")
variance <- c(variance, error = model$sig2)
cat("Variance components:\n"); print(round(variance, 4))
plots_per_line <- 1 / mean(1 / table(d$line))
trials_per_line <- 1 / mean(1 / rowSums(table(d$line, d$trial) > 0))
noise <- variance["error"] / plots_per_line + if (several) variance["line x trial"] / trials_per_line else 0
cat("\nHeritability of a line mean:", round(variance["line"] / (variance["line"] + noise), 2), "\n")

at <- d[match(levels(d$line), d$line), ]
effect <- predict(model, at, type = "terms", terms = "s(line)", se.fit = TRUE)
blup <- mean(d$y) + as.numeric(effect$fit)
result <- data.frame(line = levels(d$line), BLUP = round(blup, 3), se = round(as.numeric(effect$se.fit), 3),
                     mean = round(as.numeric(tapply(d$y, d$line, mean)), 3), plots = as.integer(table(d$line)))
result <- result[order(-result$BLUP), ]
plot(result$mean, result$BLUP, xlab = "Mean of the plots", ylab = "BLUP", main = paste(trait, "- shrinkage"))
abline(0, 1, lty = 2)

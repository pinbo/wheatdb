# Lines over several trials: combined ANOVA and stability (Finlay and Wilkinson 1963)
# Slope 1: reacts like the average line. Below 1: stable. Above 1: responds to good environments.
need("ggplot2")
d <- with_trait()
if (nlevels(d$trial) < 3) stop("Select at least 3 trials that share lines.", call. = FALSE)
cells <- aggregate(y ~ line + trial, d, mean)
keep <- names(which(table(cells$line) >= 3))
if (length(keep) < 3) stop("At least 3 lines must be in 3 or more of these trials.", call. = FALSE)
cells <- droplevels(cells[cells$line %in% keep, ])

model <- lm(y ~ line + trial, cells)
cat("Line means per trial. The residual is line x trial plus error:\n"); print(anova(model))
grid <- expand.grid(line = levels(cells$line), trial = levels(cells$trial))
grid$y <- predict(model, grid)
environment <- tapply(grid$y, grid$trial, mean)   # as if every line had been in every trial
cells$environment <- as.numeric(environment[as.character(cells$trial)])

fits <- lapply(split(cells, cells$line), function(x) lm(y ~ I(environment - mean(environment)), x))
result <- data.frame(line = names(fits), trials = sapply(fits, nobs),
                     mean = round(tapply(grid$y, grid$line, mean)[names(fits)], 2),
                     slope = round(sapply(fits, function(f) coef(f)[2]), 2),
                     deviation = round(sapply(fits, function(f) if (df.residual(f) > 0) sigma(f) else NA), 2),
                     row.names = NULL)
result <- result[order(-result$mean), ]
best <- head(result$line, 8)
ggplot(cells[cells$line %in% best, ], aes(environment, y, colour = line)) + geom_point() +
  geom_smooth(method = "lm", formula = y ~ x, se = FALSE, linewidth = 0.7) +
  geom_abline(linetype = 2, colour = "grey50") +
  labs(title = paste(trait, "- the best lines"), x = "Mean of the trial", y = "Line in the trial") + theme_minimal()

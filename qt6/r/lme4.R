# Mixed model with lme4: the usual way to write your own model
# (1 | x) is a random effect. Change the formula as you like.
need("lme4")
d <- with_trait()
d$set <- interaction(d$trial, d$rep, drop = TRUE)
several <- nlevels(d$trial) > 1
model <- if (several) lmer(y ~ trial + (1 | line) + (1 | line:trial) + (1 | trial:rep), d) else
  lmer(y ~ 1 + (1 | line) + (1 | rep), d)
print(summary(model), correlation = FALSE)
blup <- ranef(model)$line
result <- data.frame(line = rownames(blup), BLUP = round(mean(d$y) + blup[, 1], 3))
result <- result[order(-result$BLUP), ]
lattice::dotplot(ranef(model, condVar = TRUE), strip = TRUE)$line

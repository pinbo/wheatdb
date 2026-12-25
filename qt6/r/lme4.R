# Mixed model with lme4: the usual way to write your own model
# (1 | x) is a random effect. Change the terms as you like.
need("lme4")
d <- with_trait()
d$set <- interaction(d$trial, d$rep, drop = TRUE)      # reps within trials
d$gxe <- interaction(d$line, d$trial, drop = TRUE)     # line x trial
if (nlevels(d$line) == nrow(d))
  stop("Every line has only one plot, so lines cannot be separated from error. ",
       "Select a trial with reps, or several trials that share lines.", call. = FALSE)

terms <- "(1 | line)"
if (nlevels(d$trial) > 1) terms <- c("trial", terms)
if (nlevels(d$trial) > 1 && nlevels(d$gxe) < nrow(d)) terms <- c(terms, "(1 | gxe)")
if (nlevels(d$set) > nlevels(d$trial)) terms <- c(terms, "(1 | set)")
model <- lmer(as.formula(paste("y ~", paste(terms, collapse = " + "))), d)
print(summary(model), correlation = FALSE)

blup <- ranef(model)$line
result <- data.frame(line = rownames(blup), BLUP = round(mean(d$y) + blup[, 1], 3))
result <- result[order(-result$BLUP), ]
effects <- lattice::dotplot(ranef(model, condVar = TRUE))$line
update(effects, main = paste(trait, "- line effects with 95% intervals"), strip = FALSE)

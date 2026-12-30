# Mixed model with lme4: groups, second groups and blocks are random. Means of groups with few rows shrink
# towards the average (BLUPs). Move a term out of (1 | ...) to make it fixed.
need("lme4")
need_group()
d <- with_value()
if (nlevels(d$group) == nrow(d)) stop("Every group has only one row, so groups cannot be separated from error.", call. = FALSE)
terms <- "(1 | group)"
if (!is.null(second)) {
  terms <- c(terms, "(1 | second)")
  if (nlevels(interaction(d$group, d$second, drop = TRUE)) < nrow(d)) terms <- c(terms, "(1 | group:second)")
}
if (!is.null(block)) terms <- c(terms, "(1 | block)")
model <- lmer(as.formula(paste("y ~", paste(terms, collapse = " + "))), d)
print(summary(model), correlation = FALSE)

blup <- ranef(model)$group
result <- data.frame(group = rownames(blup), BLUP = round(fixef(model)[1] + blup[, 1], 3),
                     mean = round(as.numeric(tapply(d$y, d$group, mean)[rownames(blup)]), 3))
result <- result[order(-result$BLUP), ]
effects <- lattice::dotplot(ranef(model, condVar = TRUE))$group
update(effects, main = paste(value, "- effects of", group, "with 95% intervals"), strip = FALSE)

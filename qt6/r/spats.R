# Spatial model of one trial with SpATS (Rodriguez-Alvarez et al. 2018)
need("SpATS")
d <- with_trait()
d <- droplevels(d[d$trial == d$trial[1] & !is.na(d$range) & !is.na(d$pass), ])
d$R <- factor(d$range); d$C <- factor(d$pass)
model <- SpATS(response = "y", genotype = "line", genotype.as.random = TRUE, data = d,
               spatial = ~ PSANOVA(pass, range, nseg = c(min(20, nlevels(d$C)), min(20, nlevels(d$R)))),
               random = ~ R + C, fixed = if (nlevels(d$rep) > 1) ~ rep else NULL)
print(summary(model))
cat("Heritability:", getHeritability(model), "\n")
plot(model)
result <- predict(model, which = "line")[, c("line", "predicted.values", "standard.errors")]
result <- result[order(-result$predicted.values), ]

# Spatial model of one trial with SpATS (Rodriguez-Alvarez et al. 2018)
need("SpATS")
d <- with_trait()
d <- droplevels(d[d$trial == d$trial[1] & !is.na(d$range) & !is.na(d$pass), ])
d$R <- factor(d$range); d$C <- factor(d$pass)
model <- SpATS(response = trait, genotype = "line", genotype.as.random = TRUE, data = d,
               spatial = ~ PSANOVA(pass, range, nseg = c(min(20, nlevels(d$C)), min(20, nlevels(d$R)))),
               random = ~ R + C, fixed = if (nlevels(d$rep) > 1) ~ rep else NULL)
summary(model)
cat("Heritability:", getHeritability(model), "\n")
plot(model)
result <- predict(model, which = "line")[, c("line", "predicted.values", "standard.errors")]
result[2:3] <- round(result[2:3], 3)
result <- result[order(-result$predicted.values), ]

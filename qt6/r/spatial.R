# Field trend of one trial: a smooth surface plus ranges and passes, with maps
need("mgcv"); need("ggplot2")
d <- with_trait()
d <- droplevels(d[d$trial == d$trial[1] & !is.na(d$range) & !is.na(d$pass), ])
d$row <- factor(d$range); d$column <- factor(d$pass)
several_reps <- nlevels(d$rep) > 1
kr <- min(12, nlevels(d$row) - 1); kp <- min(8, nlevels(d$column) - 1)

model <- gam(if (several_reps) y ~ rep + line + te(range, pass, k = c(kr, kp)) + s(row, bs = "re") + s(column, bs = "re")
             else y ~ line + te(range, pass, k = c(kr, kp)) + s(row, bs = "re") + s(column, bs = "re"),
             data = d, method = "REML")
plain <- if (several_reps) lm(y ~ rep + line, d) else lm(y ~ line, d)
print(anova(model))
cat("\nError SD:", round(sigma(plain), 2), "without and", round(sqrt(model$sig2), 2), "with field trend\n")

field <- predict(model, d, type = "terms")
d$trend <- rowSums(field[, !colnames(field) %in% c("line"), drop = FALSE])
d$residual <- residuals(model)
map <- function(value, title) ggplot(d, aes(pass, range, fill = .data[[value]])) + geom_tile() +
  scale_fill_gradient2(low = "#d9822b", mid = "grey95", high = "#3d7fc4", midpoint = mean(d[[value]])) +
  labs(title = title, x = "Pass", y = "Range", fill = NULL) + theme_minimal()
print(map("y", paste(trait, "observed")))
print(map("trend", "Field effects removed"))
print(map("residual", "Left over"))

lines <- d[match(levels(d$line), d$line), ]
adjusted <- predict(model, lines, type = "terms")[, "line"]
result <- data.frame(line = levels(d$line), adjusted = round(adjusted - mean(adjusted) + mean(d$y), 2),
                     mean = round(as.numeric(tapply(d$y, d$line, mean)), 2))
result <- result[order(-result$adjusted), ]

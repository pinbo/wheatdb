# Means with 95% confidence intervals
need("ggplot2")
need_group()
d <- with_value()
by <- if (is.null(second)) list(group = d$group) else list(group = d$group, second = d$second)
result <- aggregate(d["y"], by, function(x) c(mean = mean(x), sd = sd(x), n = length(x)))
result <- data.frame(result[names(by)], result$y)
result$margin <- ifelse(result$n > 1, qt(0.975, pmax(1, result$n - 1)) * result$sd / sqrt(result$n), NA)
best <- names(head(sort(tapply(d$y, d$group, mean), decreasing = TRUE), 40))
shown <- result[result$group %in% best, ]
shown$group <- factor(shown$group, rev(best))
picture <- ggplot(shown, aes(mean, group)) +
  geom_pointrange(aes(xmin = mean - margin, xmax = mean + margin), na.rm = TRUE, colour = "#2a78d6", size = 0.3) +
  geom_point(colour = "#2a78d6") +
  labs(x = value, y = group, title = paste("Means of", value, "with 95% intervals")) + theme_minimal()
if (!is.null(second)) picture <- picture + facet_wrap(~ second)
names(result)[seq_along(by)] <- c(group, second)
print(picture)

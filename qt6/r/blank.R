# The selected plots are in the data frame `plots`, one row per plot. Columns:
#   trial, year, location, barcode, plot, entry, line, pedigree, stage, check, rep, block, range, pass
#   and one for each trait. Outliers are NA.
# `trait` is the trait chosen above, `traits` are all of them.
# with_trait() gives the plots with a value of that trait, as column y.
# A data frame named `result` is shown in the Table tab. Every plot is shown in the Plots tab.

str(plots)
d <- with_trait()
result <- aggregate(y ~ line + trial, d, mean)
hist(d$y, main = trait, xlab = trait)

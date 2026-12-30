# The chosen rows are in the data frame `data`, with all columns of the table that have values.
# `value` is the column chosen above, and `values` are all that are checked on the left.
# `group`, `second` and `block` are the names of the columns chosen there, or NULL.
# with_value() gives the rows with a number in that column as y, and factors named group, second and block.
# A data frame named `result` is shown in the Table tab. Every plot is shown in the Plots tab.

str(data, list.len = 30)
d <- with_value()
hist(d$y, main = value, xlab = value)
if (!is.null(group)) result <- aggregate(y ~ group, d, mean)

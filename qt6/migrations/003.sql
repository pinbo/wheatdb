-- Version 3: plot numbers, and columns of imported files that have no place of their own (JSON).
ALTER TABLE plots ADD COLUMN plot_number TEXT;
ALTER TABLE plots ADD COLUMN extra_data TEXT;

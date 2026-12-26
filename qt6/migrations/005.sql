-- Version 5: pictures of lines, plots and trials. The files are in a folder beside the database.
CREATE TABLE pictures (
    picture_id INTEGER PRIMARY KEY,
    germplasm_id INTEGER REFERENCES germplasm(germplasm_id),
    plot_id INTEGER REFERENCES plots(plot_id),
    trial_id INTEGER REFERENCES trials(trial_id),
    file_name TEXT NOT NULL,
    original_name TEXT,
    content_hash TEXT NOT NULL,
    taken_date TEXT,
    note TEXT,
    CHECK ((germplasm_id IS NOT NULL) + (plot_id IS NOT NULL) + (trial_id IS NOT NULL) = 1)
);
CREATE INDEX idx_pictures_germplasm ON pictures(germplasm_id) WHERE germplasm_id IS NOT NULL;
CREATE INDEX idx_pictures_plot ON pictures(plot_id) WHERE plot_id IS NOT NULL;
CREATE INDEX idx_pictures_trial ON pictures(trial_id) WHERE trial_id IS NOT NULL;
CREATE INDEX idx_pictures_file ON pictures(file_name);

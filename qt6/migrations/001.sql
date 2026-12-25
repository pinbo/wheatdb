-- Version 1: line advancement, seed ledger, change history, selection weights.
-- Only adds to the original schema, so wheatdb.py can still read the database.
ALTER TABLE germplasm ADD COLUMN stage TEXT;
ALTER TABLE germplasm ADD COLUMN status TEXT DEFAULT 'Active';
ALTER TABLE germplasm ADD COLUMN market_class TEXT;
ALTER TABLE trials ADD COLUMN notes TEXT;
ALTER TABLE seed_lots ADD COLUMN notes TEXT;
ALTER TABLE traits ADD COLUMN index_weight REAL DEFAULT 0;

UPDATE traits SET index_weight = 1 WHERE trait_code = 'GY_BUAC';
-- '%' is a unit, not a data type. wheatdb.py stored these values as blanks.
UPDATE traits SET data_type = 'NUMERIC' WHERE data_type = '%';

CREATE TABLE seed_transactions (
    transaction_id INTEGER PRIMARY KEY,
    seed_lot_id INTEGER NOT NULL REFERENCES seed_lots(seed_lot_id) ON DELETE CASCADE,
    transaction_date DATE NOT NULL,
    change_g REAL NOT NULL,
    balance_g REAL NOT NULL,
    reason TEXT
);
CREATE INDEX idx_seed_transactions_lot ON seed_transactions(seed_lot_id);

CREATE TABLE change_log (
    change_id INTEGER PRIMARY KEY,
    changed_at TEXT NOT NULL,
    action TEXT NOT NULL,
    item TEXT NOT NULL,
    details TEXT
);

-- The value in use for each plot and trait is the one recorded last.
CREATE VIEW current_observations AS
SELECT o.* FROM observations o
WHERE o.plot_id IS NOT NULL
  AND o.observation_id = (SELECT MAX(x.observation_id) FROM observations x
                          WHERE x.plot_id = o.plot_id AND x.trait_id = o.trait_id);

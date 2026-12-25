-- Version 2: full location records.
ALTER TABLE locations ADD COLUMN country_code TEXT;
ALTER TABLE locations ADD COLUMN country_name TEXT;
ALTER TABLE locations ADD COLUMN program TEXT;
-- environment_type only allows four values, so the wider list of types has its own column.
ALTER TABLE locations ADD COLUMN location_type TEXT;
ALTER TABLE locations ADD COLUMN altitude REAL;
ALTER TABLE locations ADD COLUMN noaa_station_id TEXT;
UPDATE locations SET location_type = environment_type;

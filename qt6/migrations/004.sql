-- Version 4: accession information, and trait IDs of T3/BreedBase.
ALTER TABLE germplasm ADD COLUMN synonyms TEXT;
ALTER TABLE germplasm ADD COLUMN population TEXT;
ALTER TABLE germplasm ADD COLUMN organization TEXT;
ALTER TABLE germplasm ADD COLUMN variety_name TEXT;
ALTER TABLE germplasm ADD COLUMN country_of_origin TEXT;
ALTER TABLE germplasm ADD COLUMN extra_data TEXT;
ALTER TABLE traits ADD COLUMN ontology_id TEXT;
-- Only traits that are measured in the same unit in T3.
UPDATE traits SET ontology_id = 'CO_321:0001301' WHERE trait_code = 'HT_CM' AND unit = 'cm';
UPDATE traits SET ontology_id = 'CO_321:0001205' WHERE trait_code = 'PROT_PCT' AND unit = '%';
UPDATE traits SET ontology_id = 'CO_321:0001233' WHERE trait_code = 'HD_DOY' AND unit = 'DOY';

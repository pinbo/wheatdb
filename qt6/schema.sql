PRAGMA foreign_keys = ON;
PRAGMA journal_mode = WAL;

CREATE TABLE IF NOT EXISTS locations (
    location_id INTEGER PRIMARY KEY,
    location_code TEXT UNIQUE NOT NULL,
    location_name TEXT NOT NULL,
    environment_type TEXT CHECK(environment_type IN ('Field', 'Greenhouse', 'Growth Chamber', 'Lab')) NOT NULL,
    latitude REAL,
    longitude REAL,
    notes TEXT
);

CREATE TABLE IF NOT EXISTS germplasm (
    germplasm_id INTEGER PRIMARY KEY,
    designation TEXT UNIQUE NOT NULL,
    accession_number TEXT,
    species TEXT DEFAULT 'Triticum aestivum',
    germplasm_type TEXT NOT NULL DEFAULT 'Breeding Line',
    filial_generation TEXT,
    female_parent_id INTEGER REFERENCES germplasm(germplasm_id),
    male_parent_id INTEGER REFERENCES germplasm(germplasm_id),
    cross_type TEXT DEFAULT 'Founder/Unknown',
    backcross_generation TEXT,
    pedigree_string TEXT,
    source_plot_id INTEGER,
    date_created DATE DEFAULT CURRENT_DATE,
    notes TEXT
);

CREATE TABLE IF NOT EXISTS trials (
    trial_id INTEGER PRIMARY KEY,
    trial_code TEXT UNIQUE NOT NULL,
    trial_name TEXT NOT NULL,
    harvest_year INTEGER NOT NULL,
    season TEXT NOT NULL,
    trial_type TEXT NOT NULL,
    location_id INTEGER REFERENCES locations(location_id),
    experimental_design TEXT,
    planting_date DATE,
    harvest_date DATE,
    is_archived BOOLEAN DEFAULT 0
);

CREATE TABLE IF NOT EXISTS seed_lots (
    seed_lot_id INTEGER PRIMARY KEY,
    lot_barcode TEXT UNIQUE NOT NULL,
    germplasm_id INTEGER NOT NULL REFERENCES germplasm(germplasm_id),
    source_plot_id INTEGER,
    source_cross_id INTEGER,
    harvest_year INTEGER NOT NULL,
    storage_location TEXT NOT NULL,
    initial_weight_g REAL,
    current_weight_g REAL,
    kernel_count INTEGER,
    tkw_g REAL,
    germination_pct REAL,
    seed_treatment TEXT,
    is_depleted BOOLEAN DEFAULT 0
);

CREATE TABLE IF NOT EXISTS plots (
    plot_id INTEGER PRIMARY KEY,
    plot_barcode TEXT UNIQUE NOT NULL,
    trial_id INTEGER NOT NULL REFERENCES trials(trial_id),
    germplasm_id INTEGER NOT NULL REFERENCES germplasm(germplasm_id),
    seed_lot_id INTEGER REFERENCES seed_lots(seed_lot_id),
    entry_number INTEGER,
    is_check BOOLEAN DEFAULT 0,
    rep INTEGER DEFAULT 1,
    block INTEGER,
    range_row INTEGER,
    pass_col INTEGER,
    plot_status TEXT DEFAULT 'Active'
);

CREATE TABLE IF NOT EXISTS crosses (
    cross_id INTEGER PRIMARY KEY,
    cross_code TEXT UNIQUE NOT NULL,
    trial_id INTEGER REFERENCES trials(trial_id),
    female_plot_id INTEGER REFERENCES plots(plot_id),
    male_plot_id INTEGER REFERENCES plots(plot_id),
    female_germplasm_id INTEGER NOT NULL REFERENCES germplasm(germplasm_id),
    male_germplasm_id INTEGER NOT NULL REFERENCES germplasm(germplasm_id),
    cross_type TEXT NOT NULL,
    emasculation_date DATE,
    pollination_date DATE,
    seeds_harvested INTEGER,
    resulting_germplasm_id INTEGER REFERENCES germplasm(germplasm_id),
    notes TEXT
);

CREATE TABLE IF NOT EXISTS traits (
    trait_id INTEGER PRIMARY KEY,
    trait_code TEXT UNIQUE NOT NULL,
    trait_name TEXT NOT NULL,
    category TEXT NOT NULL,
    data_type TEXT NOT NULL,
    unit TEXT,
    min_valid REAL,
    max_valid REAL,
    protocol_notes TEXT
);

CREATE TABLE IF NOT EXISTS observations (
    observation_id INTEGER PRIMARY KEY,
    plot_id INTEGER REFERENCES plots(plot_id),
    seed_lot_id INTEGER REFERENCES seed_lots(seed_lot_id),
    trait_id INTEGER NOT NULL REFERENCES traits(trait_id),
    value_numeric REAL,
    value_text TEXT,
    observation_date DATE DEFAULT CURRENT_DATE,
    observer TEXT,
    is_outlier BOOLEAN DEFAULT 0,
    CHECK (plot_id IS NOT NULL OR seed_lot_id IS NOT NULL)
);

CREATE TABLE IF NOT EXISTS markers (
    marker_id INTEGER PRIMARY KEY,
    marker_name TEXT UNIQUE NOT NULL,
    gene_or_qtl TEXT,
    chromosome TEXT,
    position_bp INTEGER,
    favorable_allele TEXT,
    assay_type TEXT
);

CREATE TABLE IF NOT EXISTS genotype_calls (
    call_id INTEGER PRIMARY KEY,
    germplasm_id INTEGER NOT NULL REFERENCES germplasm(germplasm_id),
    marker_id INTEGER NOT NULL REFERENCES markers(marker_id),
    allele_call TEXT NOT NULL,
    genotyping_date DATE,
    source_file TEXT,
    UNIQUE(germplasm_id, marker_id)
);

CREATE TABLE IF NOT EXISTS media_files (
    media_id INTEGER PRIMARY KEY,
    plot_id INTEGER REFERENCES plots(plot_id),
    seed_lot_id INTEGER REFERENCES seed_lots(seed_lot_id),
    media_type TEXT NOT NULL,
    file_path TEXT NOT NULL,
    captured_date DATE DEFAULT CURRENT_DATE,
    metadata_json TEXT
);

CREATE INDEX IF NOT EXISTS idx_trials_year ON trials(harvest_year, is_archived);
CREATE INDEX IF NOT EXISTS idx_plots_trial ON plots(trial_id);
CREATE INDEX IF NOT EXISTS idx_plots_germplasm ON plots(germplasm_id);
CREATE INDEX IF NOT EXISTS idx_germplasm_parents ON germplasm(female_parent_id, male_parent_id);
CREATE INDEX IF NOT EXISTS idx_seed_lots_germplasm ON seed_lots(germplasm_id, is_depleted);
CREATE INDEX IF NOT EXISTS idx_obs_plot_trait ON observations(plot_id, trait_id);
CREATE INDEX IF NOT EXISTS idx_geno_germplasm ON genotype_calls(germplasm_id);

-- Pre-populate Standard Wheat Traits
INSERT OR IGNORE INTO traits (trait_code, trait_name, category, data_type, unit, min_valid, max_valid, protocol_notes) VALUES
('GY_BUAC',   'Grain Yield',                 'Yield Component', 'NUMERIC', 'bu/ac',    0,   180, 'Adjusted to 12.5% moisture'),
('TW_LBBU',   'Test Weight',                 'Yield Component', 'NUMERIC', 'lb/bu',    40,  68,  'Standard Winchester bushel weight'),
('TKW_G',     'Thousand-Kernel Weight',      'Yield Component', 'NUMERIC', 'g',        15,  65,  'Derived from grain counter weight/count'),
('KERN_NO',   'Kernel Count per Sample',     'Yield Component', 'INTEGER', 'count',    1,   5000,'Automated OpenCV seed count'),
('SPK_SQM',   'Spikes per Square Meter',     'Yield Component', 'INTEGER', 'spikes/m2',50,  1200,'Productive tillers per m2'),
('HD_DOY',    'Heading Date',                'Agronomic',       'INTEGER', 'DOY',      80,  180, '50% of spikes emerged from boot (Zadoks 55)'),
('MAT_DOY',   'Physiological Maturity',      'Agronomic',       'INTEGER', 'DOY',      110, 210, 'Peduncle turns yellow (Zadoks 87)'),
('HT_CM',     'Plant Height',                'Agronomic',       'NUMERIC', 'cm',       30,  160, 'Soil surface to tip of spike excluding awns'),
('LODG_1_9',  'Lodging Score',               'Agronomic',       'INTEGER', '1-9 scale',1,   9,   '1 = upright, 9 = completely flat'),
('WINT_SURV', 'Winter Survival',             'Agronomic',       '%',       '%',        0,   100, 'Spring stand count relative to fall emergence'),
('SHAT_1_9',  'Shattering Score',            'Agronomic',       'INTEGER', '1-9 scale',1,   9,   '1 = no shattering, 9 = severe'),
('LR_SEV',    'Leaf Rust Severity',          'Disease',         'NUMERIC', '%',        0,   100, 'Modified Cobb scale flag leaf severity'),
('YR_SEV',    'Stripe Rust Severity',        'Disease',         'NUMERIC', '%',        0,   100, 'Modified Cobb scale severity'),
('SR_SEV',    'Stem Rust Severity',          'Disease',         'NUMERIC', '%',        0,   100, 'Modified Cobb scale severity'),
('FHB_IDX',   'Fusarium Head Blight Index',  'Disease',         'NUMERIC', '%',        0,   100, '(Incidence * Severity) / 100'),
('DON_PPM',   'Deoxynivalenol Content',      'Disease',         'NUMERIC', 'ppm',      0,   50,  'GC-MS or ELISA mycotoxin assay'),
('WSMV_1_9',  'Wheat Streak Mosaic Virus',   'Disease',         'INTEGER', '1-9 scale',1,   9,   '1 = asymptomatic, 9 = severe stunting/necrosis'),
('WCM_CUR',   'Wheat Curl Mite Leaf Curling','Disease',         'INTEGER', '1-9 scale',1,   9,   '1 = flat leaf, 9 = tightly trapped spike'),
('PROT_PCT',  'Grain Protein Content',       'Quality',         'NUMERIC', '%',        7,   20,  'NIR spectroscopy, 12% moisture basis'),
('KERN_LEN',  'Mean Kernel Length',          'Imaging',         'NUMERIC', 'mm',       3.0, 10.0,'From seedcount OpenCV contour analysis'),
('KERN_WID',  'Mean Kernel Width',           'Imaging',         'NUMERIC', 'mm',       1.5, 5.0, 'From seedcount OpenCV contour analysis'),
('KERN_AREA', 'Mean Kernel Projected Area',  'Imaging',         'NUMERIC', 'mm2',      5.0, 35.0,'From seedcount OpenCV contour analysis');

-- Pre-populate Standard Functional Markers
INSERT OR IGNORE INTO markers (marker_name, gene_or_qtl, chromosome, favorable_allele, assay_type) VALUES
('Rht-B1b_KASP', 'Rht-B1 (Semi-dwarf)',    '4BS', 'T',      'KASP'),
('Rht-D1b_KASP', 'Rht-D1 (Semi-dwarf)',    '4DS', 'T',      'KASP'),
('Rht13_KASP',   'Rht13 (GA-responsive)',  '7BS', 'A',      'KASP'),
('Vrn-A1_KASP',  'Vrn-A1 (Vernalization)', '5AL', 'Winter', 'KASP'),
('Vrn-B1_KASP',  'Vrn-B1 (Vernalization)', '5BL', 'Winter', 'KASP'),
('Ppd-D1a_KASP', 'Ppd-D1 (Photoperiod)',   '2DS', 'Insens', 'KASP'),
('Fhb1_TaHRC',   'Fhb1 (FHB Resistance)',  '3BS', '+',      'KASP'),
('Fhb7_KASP',    'Fhb7 (Thinopyrum FHB)',  '7EL', '+',      'KASP'),
('Wsm2_KASP',    'Wsm2 (WSMV Resistance)', '3BS', '+',      'KASP'),
('Cmc4_KASP',    'Cmc4 (WCM Resistance)',  '6DS', '+',      'KASP'),
('Lr34_csLV34',  'Lr34/Yr18/Pm38',         '7DS', '+',      'KASP'),
('PSY1_A1_KASP', 'PSY1 (Yellow Pigment)',  '7AL', 'High',   'KASP');

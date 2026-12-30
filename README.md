# WheatDB

A desktop database for wheat breeding programs. It keeps germplasm, crosses, field trials, trait values,
marker data and seed inventory in a single SQLite file on your computer. No server or account is needed.

Written in C++ with Qt 6.

## Features

- **Germplasm and crosses**: lines, pedigrees, stages and selections, with pedigree trees that can be exported
- **Trials**: RCBD, augmented, alpha-lattice and unreplicated designs, field maps and field books
- **Import** from CSV and Excel (`.xls`, `.xlsx`): your own trial templates, or T3/BreedBase files for trials,
  accessions and phenotypes
- **Search**: find plots or lines by any mix of trial, line, trait and marker conditions, then export, analyze, chart or
  label just those
- **Analysis**: ANOVA by trial design, correction for ranges, passes and field trend, adjusted means, LSD, CV,
  heritability and a selection index, over one or several trials
- **Compare with checks** over years and locations, and a one-page profile of each line to print
- **Phone and tablet scoring** with the Android app Field Book
- **Data checks**: unusual, impossible and missing values, and lines entered under two names
- **R**: run ready-made or your own R scripts on the selected trials (BLUPs, stability, GGE biplot and more), or go on in
  RStudio
- **An AI assistant** of your choice, on this computer or online: it answers questions by looking things up in the database
  (read-only), and writes reports from results the program calculated
- **Charts**: box plots, histograms, scatter plots, ranked means and trait correlations
- **Markers**: KASP plates, and a lines × markers view colored by favorable allele
- **Seed inventory**: seed lots with a record of every withdrawal
- **Labels**: plot labels with QR code and Code 128, in any size, made with [Typst](https://typst.app)
- **Generic databases** for anything else: make your own tables from a file or by defining the columns,
  then use charts, analyses, labels, pictures, R and the AI assistant on the rows and columns you choose
- **SQL**: see the commands the program runs, and run your own with the choice to undo changes
- **Tables** with column filters, color scales and CSV export

The [user guide](qt6/README.md) explains each part.

## Build

You need CMake 3.21 or later, a C++20 compiler and Qt 6.5 or later. Labels also need the `typst` program,
which downloads its barcode package the first time. The R tab needs [R](https://cran.r-project.org).
On macOS with [Homebrew](https://brew.sh):

```bash
brew install cmake qt typst
```

Then build and run the tests:

```bash
git clone https://github.com/pinbo/wheatdb.git
cd wheatdb/qt6
cmake -S . -B build
cmake --build build -j8
ctest --test-dir build
```

To make an app that contains the Qt libraries, in `qt6/dist`:

```bash
cmake --install build --prefix dist
```

WheatDB is developed and tested on macOS (Apple silicon). It has not been tested on Windows or Linux.

## Your data

The default database is `~/BreedingDB/master_wheat.sqlite`, created at the first start. Backups are saved in the
`Backups` folder next to the database. Databases are not part of this repository.

## Folders

| Folder | Content |
|---|---|
| `qt6/src` | Source code |
| `qt6/schema.sql`, `qt6/migrations` | Database structure and its upgrades |
| `qt6/tests` | Automated tests, with made-up data |
| `qt6/icon` | App icon |

## License

[MIT](LICENSE)

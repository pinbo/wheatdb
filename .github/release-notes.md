## What's new in 0.2.1
- **Pictures:** lines, plots and trials can have pictures, with a date and a note. *File > Import > Pictures of Plots* adds a whole folder and matches the files to plots by barcode.
- **Drag files into the app:** drop a database on any tab to open it, or a spreadsheet on Trials & Plots, Germplasm, Locations or Marker Data to import it. Plot pictures can be dropped on Trials & Plots. The import windows and the Pictures window take files too.

**Before you update:** the first time 0.2.1 opens a database from an older version, it makes a backup in the folder `Backups` beside it and then updates it. WheatDB 0.1.9 and older cannot open the updated database, so update all computers that use it.

**Pictures are kept in a folder beside the database**, such as `master_wheat_pictures`. Keep the two together when you copy or move the database yourself.

## Install on a Mac
For Macs with Intel or Apple silicon and macOS 12 or later.

1. Download the macOS zip below, open it, and move WheatDB to the Applications folder.
2. The app is not notarized by Apple, so macOS blocks it the first time. Try to open it once, then choose *Open Anyway* in *System Settings > Privacy & Security*. Or run `xattr -dr com.apple.quarantine /Applications/WheatDB.app` in Terminal.

## Install on Windows
For 64-bit Windows 10 or 11.

1. Download the Windows zip below and choose *Extract All*. Keep all files of the folder together.
2. Start `WheatDB.exe` in the folder `bin`. The app is not signed, so Windows may warn the first time: choose *More info > Run anyway*.

Labels need [Typst](https://typst.app) and the R tab needs [R](https://cran.r-project.org). Everything else works without them.

WheatDB is under the MIT license. The apps also contain Qt 6 (LGPL v3) and other open-source libraries under their own licenses.

SHA-256 of the files:

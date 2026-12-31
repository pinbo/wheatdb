## What's new in 0.3.1
- **Search for generic databases:** the new *Search* tab finds rows of a table by conditions on any column, or by a text in any column. Open the found rows in charts, analysis, R or the AI assistant, make labels, or export them. Searches can be saved.

## What's new in 0.3.0
- **Generic databases:** *New Database* now asks for the type. In a generic database you define your own tables, or make them from an Excel or CSV file.
- **Work with your own tables:** choose a table, rows and columns, then use charts, summaries, analysis of variance, correlations, R scripts and the AI assistant on them.
- **Labels and pictures for table rows:** make labels with any columns, and add pictures to rows one at a time or from a folder.

Breeding databases work as before. Generic databases need 0.3.0 or later.

**If you update from 0.1.9 or older:** the first time this version opens your database, it makes a backup in the folder `Backups` beside it and then updates it. WheatDB 0.1.9 and older cannot open the updated database, so update all computers that use it. Databases from 0.2.1 or later need no update.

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

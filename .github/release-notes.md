## What's new in 0.2.2
- **All mistakes at once:** imports of trials and phenotypes check the whole file first and list everything to fix, with row, plot and column. Fix the file and click *Read File Again*. *Check File* does this without importing.
- **Undo an import:** *File > Undo Last Import* removes what the last import added and brings back the values it replaced. It works for imports made with 0.2.2 or later, but not for pictures.
- **All traits of a T3 file:** *Import Trial* now suggests new traits for columns the database does not know, and shows which columns are only kept as extra information. *File > Import > Traits from Kept Columns* makes traits from columns you imported earlier.
- **Many days, one line:** columns of the same trait on many days, such as from drones, are set up together.
- **T3 dates:** dates such as `2021-October-05` are read. Import the file again to fill in planting and harvest dates that were left blank.

**If you update from 0.1.9 or older:** the first time this version opens your database, it makes a backup in the folder `Backups` beside it and then updates it. WheatDB 0.1.9 and older cannot open the updated database, so update all computers that use it. Databases from 0.2.1 need no update.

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

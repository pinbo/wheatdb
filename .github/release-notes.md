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

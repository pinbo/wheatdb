# WheatDB user guide

Desktop database for a wheat breeding program, or for any other tables of your own.

## Database files

The default database is `~/BreedingDB/master_wheat.sqlite`. The **Database** button (or the File menu) can:

- *New Database*: start an empty one. Choose *Breeding program*, with the standard traits and markers, or *Generic*, for
  tables of your own (see [Generic databases](#generic-databases)).
- *Open Database* / *Open Recent*: switch to another file. The app reopens the last one used.
- *Save As*: copy everything to a new file or folder and continue there. The earlier file stays as it was.
- *Back Up Now*: save a dated copy in the `Backups` folder next to the database. It does not include picture files.

Existing files are never overwritten. To go back to a backup, open it and use *Save As*. Move a database
with *Save As* rather than in Finder while the app is open.

## Generic databases

*New Database* asks for the type of database, which cannot be changed later. A generic one has no breeding tables. It has the
tabs **Tables**, **Search**, **Charts**, **Analysis**, **R**, **Assistant**, **History** and **SQL**, and you decide which tables
and columns there are.

**Make a table from a file**: click *Import File*, or drop an `.xlsx`, `.xls` or `.csv` file on the Tables tab. Each column of the
file gets a name and a type (text, number, whole number or date), which you can change, or is left out. **Define it yourself**:
click *New Table* and list the columns.

- *Identifies the row*: mark one or more columns that together are different in every row, such as a sample number, or box and
  position. When you import into the table again, rows that are known by them are updated and others are added. Blank cells
  change nothing. Without such a column, every import adds all its rows.
- *Import into* chooses a table that is there. Columns with the same name are matched, and others become new columns.
- Before anything is stored, all mistakes in the file are listed, such as text in a number column. If a column should keep such
  text, choose the type *Text*. *File > Undo Last Import* takes the import back, with the tables and columns it made.
- *Edit Table* renames the table, and adds, removes, renames, reorders or retypes columns. The rows stay. If some values do not
  fit the new type, it tells you and changes nothing. After that, the last import of this table cannot be undone.
- Double-click a row to edit it. A backup is made before a table or a column is deleted.
- The names can be used in the SQL tab, in double quotes if they have spaces: `SELECT * FROM "Seed boxes"`. Tables made there
  with `CREATE TABLE` appear in the Tables tab, too, but their columns can only be changed with SQL.

### Choosing data

Charts, Analysis, R and the reports of the Assistant share one choice of data, made on the left of each tab: the table, its rows,
and the columns to use. To use only some rows, find them in the Search tab, or filter or select rows in the Tables tab
(Cmd/Ctrl- or Shift-click) and click *Use These Rows*. *Rows* on the left switches between these and all rows.

**Search** finds the rows of a table that meet all or any of your conditions (needs WheatDB 0.3.1 or later):

- A condition is a column, a test and a value, such as *Yield is at least 6* or *Sown is between 2024-01-01..2024-06-30*.
  *(any column)* looks for a text anywhere in the row.
- *is one of* takes a list, for example a column pasted from Excel. Entries that are nowhere in the table are named, as they are
  often misspelled. `red | blue` in *contains* finds either.
- The buttons under the result open the found rows in Charts, Analysis, R or Assistant, make labels or export them. Filter the
  result to use fewer rows, or select some and check *Use only the selected rows*. Double-click a row to edit it.
- *Save* keeps the conditions under a name. A saved search is run again when you choose it, so it also finds newer rows.
- Views cannot be searched. Give them a `WHERE` in the SQL tab instead.

To combine tables or calculate columns, make a view in the SQL tab. It can be chosen like a table:

```sql
CREATE VIEW "Yield per plant" AS SELECT *, "Yield" / "Plants" AS per_plant FROM "Field data"
```

### What you can do with it

- **Charts**: box plots, histograms, scatter plots and more of any column with numbers, grouped by any other column.
- **Analysis**: *Summary* gives the mean, SD, CV and quartiles, for all rows or each group. *Compare groups* is an analysis of
  variance of one or two factors (*Compare* and *And*), with or without blocks. It gives means adjusted for unequal numbers of rows
  (type II), the LSD, and letters if the groups differ. Check *Blocks are numbered within And* if, for example, each site has its
  own reps 1 to 3: sites are then tested against their reps. *Correlations* compares all pairs of the checked columns.
- **R**: scripts for ANOVA with Tukey groups, means with confidence intervals, mixed models (`lme4`), regression, and principal
  components. They work with any table, and you can change them and save your own. See [R](#r).
- **Assistant**: ask questions about your tables, or have a report written from the calculated results. As in breeding databases, it
  can only read, and needs an AI service or a local program. See [Questions and reports](#questions-and-reports-with-an-ai).
- **Labels** in the Tables tab makes labels for the selected, filtered or all rows, with any columns as text, QR code or Code 128.
  See [Labels](#labels).
- **Pictures** in the Tables tab shows or adds pictures of the selected row, or imports a folder whose file names contain what
  identifies the row. If a row or table is deleted, its pictures move to the folder *Removed*. An import cannot be undone while
  its rows have pictures.

The remaining tabs, such as trials, pedigrees, crosses and seed, need a breeding database. Generic databases need WheatDB 0.3.0 or
later.

## Working with tables

- **Filter**: type under a column header. Text matches anywhere; `tam | jagger` matches either; `=text` is
  exact; `!=text` excludes. Numbers: `>80`, `<=95`, `80..95`. `=` finds blanks, `!=` finds filled cells.
  Filters on several columns combine. *Export* writes only the rows that match.
- **Long lists**: only the first rows are put on the screen (5,000, or fewer with very many markers), and the count
  beside the search box says so. Filters, sorting and *Export* always cover every row in the database.
- **Color scale**: right-click a column header. Choose green for high, green for low (disease, height), or
  blue. The View menu colors all number columns at once. The scale runs over the rows on the screen, and leaves out
  outliers and values outside the valid range. Choices are remembered.
- **Sort**: click a column header.

## Dragging files into the app

Files can be dragged from Finder or File Explorer instead of choosing them in a window. The app turns blue and says what
it will do with the file:

| Drop on | Files | What happens |
|---|---|---|
| Tables (generic database) | a spreadsheet | imports it into a table |
| any tab | a database (`.sqlite`, `.db`) | opens it |
| Trials & Plots | a spreadsheet | asks if it is a new trial, data for this trial, phenotypes or Field Book results |
| Trials & Plots | pictures of plots, or a folder with them | matches them to plots by file name |
| Germplasm | a spreadsheet | imports accession information |
| Locations | a spreadsheet | imports locations, after a question |
| Marker Data | a spreadsheet | imports a KASP plate, after a question |
| an import window or the Pictures window | the file or pictures it asks for | the same as *Browse* or *Add* |

Spreadsheets are `.xlsx`, `.xls` or `.csv` files, one at a time. The computer's own window for choosing a file is not part
of the app, so drop files on the tab instead.

## Tabs

Drag a tab to move it, or use *View > Arrange Tabs* (also by right-clicking a tab), which can restore the standard order.
The app remembers the order and opens the first tab at the start.

## Breeding cycle in the app

1. **Germplasm**: add parents with *Add Line*. Mark cultivars used as checks with stage *Variety*. The *Trials* and *Traits*
   columns show where each line was tested and what was measured; filter them to find, for example, all lines in
   one trial. Select lines to see their mean for every trial and trait below the list.
2. **Crosses**: *Record Cross* creates the F1 and its pedigree.
3. **Germplasm**: select lines and click *Pedigree Tree* to see how they are related. Select the F1 (or any lines) and use *Derive Lines* to make selections. They keep
   the pedigree and move one generation on.
4. **Trials & Plots**: *New Trial* randomizes an RCBD, augmented, alpha-lattice or unreplicated
   trial and lays it out in ranges and passes. Print barcode labels here. *Field map of* shows the whole trial as
   planted, colored by a trait. *Zoom In*, pinch or scroll with Cmd (Ctrl on Windows) to read names, and drag to move.
5. **Collect data**: use *Add Trait Column* for the traits to score, *Export Field Book*, fill in
   the file, and read it back with *Import Data into This Trial*. Or type values into the table.
   Red cells are outside the trait's valid range. Right-click a value to mark it as an outlier. *Field Book App* does this with a phone or tablet instead of a file.
   Then look at **Data Checks**.
6. **Analysis & Selection**: select one or more trials to get adjusted means, statistics and a
   selection index. Select the best lines, then *Advance* them or start the *New Trial*.
   **Compare Lines** shows them against the checks over years and locations.
7. **Charts**: box plots, histograms, scatter plots, ranked means and trait correlations. **R** runs your own analyses.
   **Assistant** answers questions about your data and writes reports with an AI.
8. **Seed Inventory**: record lots, and every gram taken out or put in.
9. **Markers**: import KASP plates and view lines × markers, colored by favorable allele.
10. **Traits**, **Locations**, **Marker List**: definitions used everywhere else.
11. **History**: edits, imports and deletions, with old and new values for edits.
12. **Search**: find plots or lines in all trials, then export, analyze, chart or label just those.
13. **SQL**: the commands the program runs, and a place to run your own.

## Pedigree trees

The **Pedigree** tab draws all lines, one line, the lines selected in Germplasm, or the entries of a trial, and
exports to PDF or PNG. Recorded parents are used where they exist; otherwise the pedigree text is read:
`A / B`, `A / B // C`, `A/B//C/3/D`, brackets, `A*2 / B` and `2*A / B`. Lines are matched by name, ignoring
upper and lower case, so spell a parent the same way everywhere (`TAM 112`, not `TAM112`).
Names that contain a slash are read as crosses.

## Search

The **Search** tab finds *Plots* or *Lines* in the whole database. Add conditions on the line, trial, plot, traits and
markers; all of them must be met. In a field box, type a part of a name to find a trait or marker.

- *is one of* takes a list: paste a column from Excel, or type names with commas. Names that are not in the database
  are listed next to the *Search* button.
- *contains* accepts alternatives: `TAM | Jagger`. *is between* takes `80..95`.
- **Plots**: each plot must meet the conditions, such as a yield of at least 100 in that plot.
- **Lines**: a condition on a trait is about the simple mean of the line's plots, and only plots that meet the conditions
  on trials and plots count. For example, *Harvest year is 2025* and *Grain yield is at least 100* finds the lines that
  averaged 100 or more in 2025.
- Values marked as outliers are left out. Column filters narrow the result further.
- *Save* keeps a search under a name, for any database.

The buttons below the table use all rows that match, or tick *Use only the selected rows*:

- *Analyze* and *Charts* open those tabs with *Only the ... plots from Search* ticked. Untick it to return to whole trials.
- *Labels* makes labels for these plots, from one or many trials.
- *New Trial* starts a trial with these lines, and *Pedigree Tree* draws them.
- *Export CSV* saves the table. A file with plots can be imported again.

To pick the best lines, search for *Lines*. Plots that were chosen by their own yield give means that are too high, and the
app warns about it. The subset is kept until the next one is made or another database is opened. In the **SQL** tab
it is the table `subset_plots`.

## Line profile

Double-click a line in Germplasm, Search, Trials & Plots, Analysis & Selection or Compare Lines, or use
*View > Line Profile* (Cmd/Ctrl+L) and type a name. One page shows the details, parents, results compared with the checks,
every trial with ranks, markers, seed, crosses, progeny, and past decisions such as stage changes. Click a parent or
progeny to go to its page. *Save as PDF* makes a copy to print.

## Pictures

Lines, plots and trials can have pictures:

- **Germplasm**: select a line and use *Pictures...*. The list also has a column with the number of pictures.
- **Trials & Plots**: *Pictures* for the trial or the selected plot, or right-click a plot.
- **Line Profile**: *Pictures...*.

Add files with the button or drag them into the window. The pictures of a line or a trial include those of its plots.
Double-click one to see it larger, and again for its full size. The date comes from the camera or the file name, and can
be changed together with a note.

*File > Import > Pictures of Plots* adds a whole folder. The file names must start with the plot barcode, such as
`PLOT123.jpg`, `PLOT123_1.jpg` or `PLOT123 spike.jpg`. You see which file goes to which plot before anything is added.

The files are copied to a folder beside the database, for `master_wheat.sqlite` to `master_wheat_pictures`. **Keep the two
together** when you copy or move the database yourself. *Save As* copies both. Pictures that you remove, or that belong to a
deleted line or trial, are moved to the folder `Removed` inside it, so that older backups still show them. JPEG, PNG and BMP
work everywhere. On a Mac, HEIC pictures of iPhones and TIFF are converted to JPEG when they are added; on Windows, save them
as JPEG first.

## Comparing lines with checks over years

**Compare Lines** shows each line as the difference from the checks and as % of them, over the selected trials.

- Only trials that a line shares with a check count, so good and bad years do not matter. *Trials*, *Years* and
  *Locations* tell how much is behind a number.
- The checks are the lines marked as checks in each trial. Right-click a line in Trials & Plots to mark it, or name the
  lines with *Choose Checks*. Choose lines that are in all trials if you can; the app tells you if the checks differ.
- *P* is from a paired t-test over trials, with 3 trials or more. It is green (better) or red (worse) below 0.05, for
  traits with an index weight. With many lines, some will be below 0.05 by chance.
- Select lines to see each trial below, or choose *All traits* to see all of them side by side.

## Scoring with a phone or tablet

[Field Book](https://github.com/PhenoApps/Field-Book) is a free Android app for scoring plots. In Trials & Plots:

1. *Field Book App > Export This Trial* asks for the traits and saves two files. Copy `..._field.csv` to the folder
   `field_import` and `..._traits.trt` to the folder `trait` of the app.
2. In the app, import the field with `plot_barcode` as the unique identifier, then the traits. Scan the plot labels to go to
   a plot. Heading and maturity are scored as a date, and become the day of the year here.
3. Export in the app, in the Database or Table format, and use *Field Book App > Import Results*. Repeated measurements
   are averaged, or the latest is used. In the Table format, the app itself gives only one of them.

Keep the trait names in the app as they are. Traits that are not in the database are listed and not imported.

## Data checks

**Data Checks** lists what may be wrong in the selected trials. The app also tells you after an import of trait values.

- *Outside the valid range* of the trait, and *unusual values*: far from what the other plots of the line suggest.
- *Missing values*, for traits that were measured on at least half of the plots.
- *Same place in the field*, and *uneven replication*: lines missing from a rep or twice in it.
- *Similar names* in the whole database, such as `UC-105` and `uc 105`, or a line that is a synonym of another.

*Correct Value*, *Mark as Outlier*, or *Not a Problem* to hide it until the value changes. *Merge Lines* moves plots,
seed, crosses, progeny and marker calls to the right name and keeps the other as a synonym. It saves a backup first.

## Charts

Select one or more trials in the **Charts** tab, then the chart and the trait.

- *Box plot*: plots by trial, location, year, rep, block, line, species, stage, or checks and entries. The box is the
  middle half of the values (quartiles as in R), the line is the median, whiskers reach up to 1.5 box heights and
  circles are values beyond them. *Show every value* adds the plots.
- *Histogram*: number of plots or lines, together or one panel per group. *Bars* sets how many.
- *Scatter plot*: two traits, with a trend line, r and P. Color by group and show names of checks or lines.
- *Ranked line means*: best or lowest lines with checks, the mean and the LSD.
- *Trait correlations*: Pearson r of all pairs of traits.

*Line means* are the adjusted means of Analysis & Selection. Values marked as outliers are always left out. Point at a
dot, box or bar for details. *Show the data as a table* gives the numbers behind the chart. *Save Picture* writes PNG
or PDF, *Copy Picture* is for pasting into a document or slide.

Only the traits in the chart are read into memory, so all trials of many years can be selected together.

## SQL

*Commands Run* in the **SQL** tab lists what the program sent to the database since it was started, newest first, with
the number of rows and the time. The values are filled in, so a command can be run again: double-click it to copy it to
the editor. In an import, the same command for many rows is one entry with the number of *Times* and the first values.
Filter *Kind* by `change` to see only what was written. The list is not saved, but can be exported.

To run your own commands, type them in the editor and click *Run* (Cmd+Return, or Ctrl+Return on Windows and Linux).
Separate several with semicolons; select a part to run only that. Double-click a table or column on the left to insert
its name.

- Reading (`SELECT`) cannot change anything. The result can be filtered, sorted and exported like other tables.
- Before a change is saved, the app shows how many rows it affects, and you choose *Keep Changes* or *Undo*. The
  commands of one run are kept or undone together, and an error undoes them all.
- A backup is saved before the first change of a session. Changes that are kept are listed in **History**.
- Values are not checked as in the other tabs. Removing or altering the program's tables can make the file unusable;
  the app warns about it.
- `BEGIN`, `COMMIT` and similar commands are not needed, and settings (`PRAGMA name = value`) cannot be changed.
- A command that takes longer than a second can be stopped.

For example, the mean yield of each line over all trials:

```sql
SELECT g.designation, COUNT(*) AS plots, ROUND(AVG(o.value_numeric), 1) AS mean_yield
FROM current_observations o
JOIN plots p USING (plot_id)
JOIN germplasm g USING (germplasm_id)
JOIN traits t USING (trait_id)
WHERE t.trait_name = 'Grain yield' AND o.is_outlier = 0
GROUP BY g.designation
ORDER BY mean_yield DESC;
```

Use `current_observations`, which has the latest value of each plot and trait, rather than `observations`.

## Analysis of variance and field correction

Two choices above the line means apply to all results of the **Analysis & Selection** tab, and are remembered:

- *Model*. *From the trial design* uses lines and reps for an RCBD, lines only for a CRD, and lines, reps and blocks
  for other or unknown designs. The design is part of the trial's details. You can also choose the model yourself.
- *Field correction*. *Ranges and passes* corrects each plot for its row and column. *Ranges, passes and trend* also
  removes a smooth trend over the field. They need the range and pass of the plots.

*Efficiency* in the trait statistics tells whether the correction is worth it: 150% is as good as 1.5 times the reps,
and below 100% it does not help.

The tabs below the means show, for one trait:

- *ANOVA*: the table for the chosen model. For several trials it has trials, reps in trials, lines and line × trial.
- *Field Map* (one trial): residuals, field effects that were removed, or observed values. Plots more than 3.5
  standard deviations from what the model expects have a bold border, and the ANOVA tab lists them, so you can check them.

## R

The **R** tab runs scripts on the selected trials in your own [R](https://cran.r-project.org). Choose trials, a script
and a trait, then *Run in R*. Text, plots and the table named `result` appear below the script.

- Ready-made scripts: ANOVA with checks of the assumptions and Tukey groups, BLUPs and heritability, field trend with
  maps, stability over trials (Finlay-Wilkinson), GGE biplot, trait correlations and principal components. They need
  only `mgcv` (part of R) and `ggplot2`. Two more need the packages `lme4` and `SpATS`, which you install in R.
- Change a script as you like and keep it with *Save As*. The blank script explains the data: `plots` has one row per
  plot with a column for each trait; `trait` is the chosen one. Outliers are left out.
- *Open in RStudio* saves the data and the script as an R project in a new folder.
- R gets a copy of the data, so a script cannot change the database through WheatDB. Scripts are ordinary R programs with access
  to your files, so only run scripts you trust.

## Questions and reports with an AI

*AI Settings* in the **Assistant** tab: add a service with its base URL, API key and model. Anything that works like the chat interface of OpenAI
can be used. For [Ollama](https://ollama.com) on this computer the base URL is `http://localhost:11434/v1`, for LM Studio
`http://localhost:1234/v1`, without a key. *Test Connection* sends no data. You can keep several services.

### Ask questions

Ask in your own words, in any language: find an accession, even if the spelling is not quite right, summarize or compare lines
over years and locations, rank the lines of some trials, or get the data that meet some conditions. You can ask further questions
about the answer.

- The AI looks things up with tools of WheatDB: find lines, details of a line, performance of lines, results of trials, extract
  data, list trials, and SQL queries for the rest. Means, ranks and comparisons are calculated by WheatDB, as in the other tabs.
- Every look-up is listed beside the answers. *Table* has all rows, to filter, to export as CSV, or to *Open in Search* for
  analysis, charts, labels or a new trial. Double-click a row for the profile of the line. *What the AI Got* shows the text the AI
  received, at most some dozen rows of a table.
- It can only read. SQL other than `SELECT` is refused, and SQLite itself blocks changes as well.
- With a service on the internet, everything that is looked up goes to that company. The app asks before the first time, separately
  from reports.
- The model must support tools (function calling). Small local models often choose wrong look-ups; larger ones do better.
  Numbers that were in no result are pointed out below the answer, but a wrong conclusion is not, so check what matters in the tables.
- A local model needs a context length of 16,000 tokens or more. Start a *New Conversation* for a new subject.

### Write a report

WheatDB calculates the results of the selected trials, and the AI only writes the text.

1. Choose trials, a kind of report, how many of the best lines to include and what ranks them. Change the request as you
   like, in any language. *Show What Is Sent* shows everything the AI gets.
2. *Write Report*, then read it critically and edit it. *Save Report* makes a PDF, a document that Word and
   LibreOffice open (`.odt`), or Markdown.

- The AI gets trial details, trait statistics, line means, differences from the checks, ANOVA and data checks. Pedigrees and
  markers only if you tick them. For a report it never gets the database, and cannot change anything.
- With a service on the internet, these results go to that company. The app asks before the first time. With a program on this
  computer they stay here.
- API keys are kept in the keychain of macOS or the Credential Manager of Windows, not in a file. macOS may ask you to allow it, also after an update of WheatDB.
- The result tables are added by WheatDB, so they are exact. Numbers in the text that are not in the results are listed above
  the report. This finds made-up numbers, but not a right number at the wrong line, or a wrong conclusion.
- A local model needs a context length of at least 8,000 tokens, more with many lines. Some programs drop the start of a long
  request without telling; the app warns if the program reports how much it read.

## How the analysis works

- One trial: least squares with lines, and the reps or blocks of the model, as fixed effects. Means are adjusted for
  blocks. LSD uses the average replication, so it is approximate for unbalanced trials.
- In the ANOVA, reps and blocks come before lines (type I sums of squares), so lines are adjusted for blocks.
- Field correction is a linear mixed model: lines and blocks are fixed, ranges, passes and the smooth trend
  (P-splines) are random, with variances from REML. LSD uses the average standard error of a difference and
  approximate degrees of freedom. It needs 3 ranges and 3 passes, and 5 of each for a trend.
- Several trials: the adjusted means of each trial are fitted with lines and trials as fixed effects. Error is the
  line × trial interaction. The ANOVA table uses the plots instead, without field correction, and tests lines against
  line × trial.
- A split-plot is analysed as if it had one factor. Use R for the full model.
- Heritability is 1 - 1/F on a line-mean basis, for the selected trials only.
- Selection index: sum of index weight × standardized mean. Lines missing a weighted trait get none.
- The results were compared with `lm` and `mgcv` in R. There is no genomic analysis.

## Rules for importing

Locations: a `.csv` or `.xlsx` with the columns Name, Abbreviation, Country Code, Country Name, Program, Type,
Latitude, Longitude, Altitude, NOAA Station ID. The first two are required. Rows with a known abbreviation
update that location.

Trials: see below. Marker data: a `.csv`, `.xlsx` or `.xls` with `designation`, `marker_name`, `allele_call`.

## Importing trials from your own spreadsheets

*Trials & Plots > Import Trial* reads `.xlsx`, `.xls` (Excel 97 or later) and `.csv` files with any column names.

1. Choose the file. WheatDB finds the row with the column names and suggests what each column means.
2. Correct the matches: plot barcode, designation, entry, plot number, rep, block, range (row), pass (column) and
   so on. Trial details can come from columns too, so one file may hold several trials.
3. For the other columns, choose a trait, *New trait*, *Keep* or *Leave out*. **Only traits can be used in field maps, charts
   and analyses.** Kept columns are just shown with the plots and available for labels. For T3 columns with an ID, a new
   trait is suggested if the database does not have it yet. The line at the bottom says how many columns are only kept.
4. *Save as Template* remembers all this. Files that have the matched columns then use it automatically. An empty
   template file is enough for this step.

- Needed: designation, and a plot barcode or plot number. Barcodes must be unique in the whole database; without
  one, *trial code-plot number* is used. Without an entry column, lines are numbered in the order they appear.
- A location is found by its name or abbreviation, and added if it is new.
- *Import Data into This Trial* adds results to the selected trial. The file then only needs the plot barcode or plot number, and
  the traits. If it holds several trials, only the rows of the selected one are read.
- Importing again replaces earlier imported values. Blank cells change nothing. Blank planting and harvest dates of a trial are
  filled in; dates it has already stay.
- Dates can be written like 2021-10-05, 10/5/2021 (month first) or 2021-October-05.
- If anything must be fixed, nothing is imported, and all mistakes are listed at once (see below).

### Finding and fixing mistakes in a file

*Import Trial*, *Import Data into This Trial* and *Import Phenotypes* check the whole file before anything is stored. The list
shows the row, plot, column and problem of each entry:

- **Must fix**: the file cannot be imported like this, for example text in a number column, or a missing plot name or rep.
- **Look at**: this does not stop the import, for example a value outside the valid range of its trait, a date that cannot be
  read, or a plot that is in the file twice.

Fix them in the file, save it and click *Read File Again*. Your choices for the columns are kept. *Save List* writes the list
to a CSV file. *Check File* shows the list at any time without importing.

### Undoing an import

*File > Undo Last Import* removes everything that the last import added and brings back the values it replaced. It works for all
imports of trials, phenotypes, accessions, locations, marker calls and Field Book results, and for traits made from kept
columns, also after the app was closed. Pictures are not included.

- Only the last import can be undone, and only once.
- Changes made after the import stay. If they depend on it, such as values typed in for one of its plots, the app says so and
  changes nothing. Delete them first.
- A backup is made first.

### Columns with many days, such as from drones

T3 files can have a column for each day, such as `Canopy Height - UAS - m|day 100|COMP:0001136`. The import windows show all
days of a series on one line, where you choose for all at once: *A trait for each*, *Keep* or *Leave out*. At first they are
kept, because hundreds of traits would fill all lists. The day is part of the trait's name: *Canopy Height - UAS, day 100*.
To treat days differently, tick *List each day of a series on its own line*.

### Making traits from kept columns

*File > Import > Traits from Kept Columns* turns columns that were kept with the plots into traits, without importing the file
again. Measurements with a T3 ID are suggested. The values move from the plots to the traits. A value stays with the
plot, and is listed, if it is not a number or if the plot already has another value for that trait. A backup is made first.

## T3 files: trials, accessions, phenotypes

*File > Import* lists the three steps. Import the trials first. The other two can follow in any order, and again later.

1. **Trials** (*Import Trial*): see the section above.
2. **Accessions** (*Germplasm > Import Accessions*): species, synonyms, population, organization, variety, country,
   accession number, pedigree, generation and notes. Other columns are kept as extra information. New accessions are
   added. If some are in the database already, WheatDB asks what to do:
   - *Merge* fills in blank fields and adds new synonyms. Values already in the database stay.
   - *Overwrite* also replaces values that differ. The old ones are listed in the History tab.

   Blank cells never change anything. WheatDB gives new lines the species *Triticum aestivum* and the type
   *Breeding Line*; these count as blank.
3. **Phenotypes** (*Trials & Plots > Import Phenotypes*): plots are found by plot name, in any trial. Each column goes
   to a trait, or to a new one. T3 names such as `Grain yield - kg/ha|CO_321:0001218` are matched by ID, or by name if
   the unit is the same, and otherwise a new trait is suggested. Values are never converted. Rows of unknown
   plots are skipped and listed. Importing again replaces earlier imported values.

The use of each column is remembered for the next file. If anything must be fixed, nothing is imported.

## Labels

*Trials & Plots > Labels* sets the label size (common Avery sheets and rolls, or any size in inches or mm), the
text and the barcode, with a preview of the real result. Text lines can contain any field in braces, such as
`Entry {entry_number} | Rep {rep}`, including the columns kept from your file. Parts between ` | ` are left out
when their field is blank, and text that is too long is made smaller. *Save Design* keeps a layout for later.

*Label margin* top, bottom, left and right is blank space inside each label; the page margins of a sheet are set
separately. *Code 128 width* is the width of the whole barcode (0 = full width). A note appears when the bars become
too thin for many scanners. The QR code and the Code 128 bars each have a *position* between the margins, and *Move
right, down* shifts them from there (negative numbers go left or up). The text fills the largest space that is
left, or choose a *text position*, shift and width; it stays between the margins and off the codes.

*Create Labels* saves three files: `name.pdf`, `name.typ` (the Typst script, with its settings at the top) and
`name_data.csv` (the data, which opens in Excel). To change something later, edit either file and run
`typst compile name.typ`. In Excel, save the data as *CSV UTF-8*. Print at 100%, not "fit to page".

## Build

```bash
cmake -S . -B build && cmake --build build -j8 && ctest --test-dir build
```

```bash
cmake --install build --prefix dist
```

GitHub builds and tests the app for Macs with Intel and Apple silicon and for Windows after each change
(`.github/workflows/build.yml`, results in the *Actions* tab of the repository). A tag such as `v0.2.2` also makes a draft of
a release with the files. These builds use the Qt of qt.io, which has its own SQLite: there, *Stop* only ends an SQL command
once it gives rows.

Requires Qt 6.5 or later. Labels need the `typst` program. Database upgrades are in `migrations/`
and are applied when the app opens an older database, after an automatic backup.

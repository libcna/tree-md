# Tree MD

Tree MD (`tree-md`) is a desktop editor for markdown notes that are kept in trees. Written in C++23 with
[Qt 6](https://www.qt.io) Widgets; the notes are in a SQLite database. It runs on Linux and Windows; the packages are at [Releases](https://github.com/robertvokac/tree-md/releases).

![Tree MD with a tree of notes, the source of one and its preview, and its tasks, tags and properties](docs/screenshot.png)

- **Trees.** A vault has any number of named trees. A note belongs to one tree and has a parent note in the same tree, or none.
  Notes are moved by dragging, with the buttons below the tree or with `Alt` and the arrow keys, also to another tree, and several at once. `Ctrl+Z` in the tree takes a move back.
  A note can have an icon and a colour there; they are its properties `icon` (an emoji) and `color` (a name such as `red`, or `#3b82e6`).
- **Tabs** with a history each. The open notes are there again at the next start. `Ctrl+J` lists the notes that were opened last.
- **Two sides**: `Ctrl+Shift+B` moves a note to the other side of the window, and *Open beside the note that is shown* in the menu of the tree opens one there.
  Each side has its tabs. A click chooses the side where notes are opened. A note is open at one side only.
  The details are hidden while there are two sides; `F4` shows them.
- **The path** of the note stands at the top; every part of it can be clicked.
- **Editing** with a tool bar, a menu and keys; source, source with preview, or preview. Both sides scroll together. Notes are saved by themselves.
  Text can be selected with the mouse and copied in the preview, too; a block of code has a button for it.
- **Pasting** (`Ctrl+V`) keeps the headings, lists, links, tables and pictures of a web page or a document, as markdown. `Ctrl+Shift+V` pastes the plain text.
- **Tables**: `Tab` goes to the next cell and writes the columns below each other; *Format, Table* does the rest. Cells of a spreadsheet can be pasted, and a table can be made of CSV.
- **Pictures**: PNG, JPEG, GIF, BMP, WebP and SVG. A click in the preview shows one over the whole window; the right mouse button gives it a width or keeps a picture of the web as an attachment.
- **Code** in the preview has syntax colours, and a block can be run, with its output and its questions below the note. See below.
- **Spelling**: wrong words are underlined, in Czech and English at once. More dictionaries of Hunspell can be put into `~/.config/tree-md/dictionaries` (`%APPDATA%\tree-md\dictionaries`).
- **Contents**: the headings of the note in the panel at the right; a click, or `Ctrl+Shift+O`, goes to one.
- **Searches** are written, or put together from conditions with `Shift+F3`, and kept under a name.
- **Copies**: `Shift+F2` makes a note with the same text behind the present one.
- **Sheets**: every tree has its own small spreadsheet (`Shift+F4`) with any number of sheets. The heading stays in sight, columns can be fixed, filtered, sorted and limited to
  what is allowed in them, formulas calculate as in LibreOffice Calc, and charts stand beside the cells. See below.
- **Templates**: any note with the tag `template`. `{{date}}`, `{{time}}`, `{{weekday}}` and `{{title}}` in it are filled in and the caret goes to `{{cursor}}`. `Ctrl+Shift+D` opens the note of today, made of
  the template with the title "Daily note" if there is one. It is kept by year and month: *Daily notes / 2026 / 12 / 2026-12-24*.
  The preview has headings in colours, emoji in colours and the common tags of HTML.
- **Tasks** of a tree or of one note, with a deadline, a group, a description and "ASAP". A task may come again after a number of days, every week on a day such as Monday, or every month on a day such as the 1st. Those that are overdue are told in red at the
  top of the window, with a sound.
- **Reminders** bring a note back to mind after some days. They stay above the notes until they are put off or confirmed.
  All of them are listed below the tasks (`F9`).
- **Calendar** (`Ctrl+Shift+C`): a month with the daily notes, the deadlines and the reminders.
- **Inbox**: `Ctrl+Shift+A` writes an idea down as a note below "Inbox". `tree-md --capture` opens a small window for it from anywhere, so give it a key in the settings of your desktop;
  `tree-md --capture some words` and `… | tree-md --capture -` need no window at all. Tree MD may be open meanwhile.
- **Links** between notes, suggested while you type `[[`, with a list of the notes that link to the one you read. Names of notes that stand in a text without a link are found, too, and a click makes links of them; so are similar notes. `Ctrl+Shift+W` shows
  them as a graph: a tree, all trees, or what is around the note, as many steps away as you like. It draws up to 600 notes at once, those with the most links; a click on a note opens it.
- **Aliases**: other names of a note. A link by one leads to the note, and searches find it.
- **Wanted notes**: names of notes that you want to make one day, for each tree. You add them, or a link to a note that is not there does.
  When a note gets such a name, tree-md asks whether it goes off the list. The list is ordered by name or by the time.
- **Search** in all titles and texts while you type (SQLite FTS5), without regard to case and accents.
- **Protected** notes cannot be changed or deleted, and no note can be added directly below them. When a note with notes below it is protected, or its protection is taken
  away, tree-md asks whether the notes below are meant too.
- **Encrypted** notes (`Ctrl+Shift+X`), whose text only your password opens. See below.
- **History.** Earlier titles, texts, tags and properties of a note are kept, by default one state every ten minutes of writing and the last hundred. The
  history shows what has changed since and brings a state back. Aliases, sources and attachments have no history.
- **Claude** can answer questions about your notes, propose changes to them, write a new text where the caret is, correct the language of a selected text, or do with it what you write. See below.
- **An internal API**: *File, Internal API…* is a console that reads and changes trees, notes, tasks and the rest by requests in the manner of REST, one or
  several in a row. They stay inside Tree MD: there is no server, and other programs cannot use it. [docs/internal-api.md](docs/internal-api.md) has all requests.
- **Help as notes**: *Help, Make the help tree 'Tree MD'…* writes a manual into the vault, a tree of more than sixty notes about everything that Tree MD can do.
- **Export** of a note with all notes below it as web pages (the tree, tags, properties, attachments and links between the notes), or as markdown files whose folders are the
  tree, with aliases, tags, sources and properties as YAML front matter and with links that lead to the files.
  The pages need no server and no scripts. Links to notes that are not exported become plain text.
- **Sources** of a note: a book, an article, a page of the web or the like, with the page, the chapter and a remark. One source can be used by many notes. *Note, Sources…* (`Shift+F9`) shows all of them.
- **Tags, properties** (pairs of a key and a value), **favourites, attachments** (a picture can be pasted from the clipboard), and a trash.
- **Looks**: light or dark (`F8`), the size of the letters (`Ctrl++`, `Ctrl+-`, `Ctrl` and the wheel) and of the whole interface.

`F1` shows all keys.

## Links

| Written | Leads to |
|---|---|
| `[[std::vector]]` | the note with this title or alias; if there are several, tree-md asks which one, but never counts the note in which the link stands; if there is none, it offers to create it |
| `[[std::vector\|the class]]` | the same, shown with another text |
| `[[std::vector#Iterators]]` | the heading *Iterators* of this note; `[[#Iterators]]` is the one of the note itself. The headings are suggested after `#` |
| `[[0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11]]` | the note with this identifier, shown with its title |
| `[[0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11\|vector]]` | the same, shown with this text |
| `[[[[std::map::operator[]]]]]` | a raw link, like a raw string of C++: all between `[[[[` and `]]]]` is the name of a note, also `[]`, `\|` and `#`. It has no heading, no other text and no identifier |
| `![[std::vector]]`, `![[std::vector#Iterators]]` | the text of this note, or what stands below this heading, shown in place; an attachment of this name comes first |
| `![[picture.png]]` | an attachment of the note; pictures are shown in place |
| `![name](https://…/picture.png)` | a picture on the web, shown in place |
| `![[picture.png\|300]]`, `![name\|300](https://…)` | the same, 300 points wide |

*Copy link* and *Link to a note* write the title if only one note has it, else the identifier. When a note gets another title,
the links to its old title are changed in all notes but the protected ones, unless several notes had that title. Aliases stay as they are.

A title may have any characters, such as `( { ; . -`. Links to a title with `[`, `]` or `|`, which have a meaning in a link, are written as raw links: `[[[[||]]]]`.
Only a title of more than 100 bytes (96 in a raw link), one with a `` ` `` beside such signs, and one that looks like an identifier are linked by the identifier.

## The vault

```
<vault>/tree-md.sqlite3                       the notes
<vault>/tree-md-<date>-<time>.sqlite3         copies of the database that you made
<vault>/attachments/<identifier of a note>/   its attachments, as ordinary files
<vault>/inbox/                                ideas that wait for Tree MD to take them into the Inbox
<vault>/backups/                              copies of the database that Tree MD makes by itself
<vault>/tree-md.lock                          keeps a second tree-md from opening the same vault
```

Another program can leave an idea as a text file (`*.txt`, UTF-8) in `inbox`. Tree MD takes it some seconds after the last change and when no program has it
open for writing any more. It is safest to write the file under another ending and to rename it when it is whole.

At the start Tree MD asks which vault to open: one that was open before, one in another folder, or a new one. Nothing is opened or made before
that, so another version of the program does not touch, or even upgrade, the vault that you work with; the list says when opening a vault would
upgrade it. *File, Open another vault* shows the same list. `tree-md <directory>` opens or makes the vault in that directory without asking. A new
vault goes to `~/.local/share/tree-md`, on Windows to `%LOCALAPPDATA%\tree-md`, unless you choose another place. `tree-md --capture` writes for the
vault that was open last.

When a newer version of Tree MD changes the format of the database, it first puts a copy of it next to it
(`tree-md.sqlite3.v2.bak` for format 2); to go back, rename the copy to `tree-md.sqlite3`.

Once a day a checked copy of the database goes to `<vault>/backups`, and the last ten stay. How often, how many and where is in
*Settings, Backups*; a folder on another disk also helps when a disk fails.
Several vaults may use one folder. Each removes only its own copies there; after a vault has been moved to another place or computer, the copies
from before stay until you delete them.

*File, Back up the database* writes a checked copy of it next to it, `<vault>/tree-md-<date>-<time>.sqlite3`, without a question, also while you
work. These copies stay until you delete them. It has everything but the files of attachments; *Back up the whole vault* (below) takes them too. To go back to it, close Tree MD, move `tree-md.sqlite3` and, if they are there,
`tree-md.sqlite3-wal` and `tree-md.sqlite3-shm` away, and put the copy there as `tree-md.sqlite3`.

*File, Back up the whole vault…* writes **one ZIP archive with the database, the files of all attachments and the ideas that wait in `inbox`**, also while Tree MD is open. It asks for
the folder, reads the archive once more to check it, and calls it `tree-md-full-<vault>-<date>-<time>.zip`. The files are not compressed in it, so it is as large as the vault.
No file is ever replaced by it; where the file system cannot make sure of that, as some for disks of other computers, it is refused, and you choose a folder on another disk.
The texts of encrypted notes are as encrypted in it as in the vault; attachments are never encrypted.

*File, Restore a full backup…*, or *Restore a backup…* in the list of vaults at the start, makes a new vault of such an archive, in a folder that must be empty or not there yet. No vault
is ever replaced by it. Without Tree MD, unpack the archive with any program: the folder with its files is a vault.

### One vault on several computers

A vault can be used on several computers, one after the other, by way of a **private repository on GitHub**. It goes there and comes back as a whole: no note is ever changed or put together from two.

1. Make a private repository for this vault only, and a [fine-grained token](https://github.com/settings/personal-access-tokens/new) for *Only select repositories* with this one and the permission *Contents: Read and write*.
2. *File, GitHub, Connection…* asks for the address, the token and a new password, and sends the vault.
3. On the other computer, *From GitHub…* in the list of vaults at the start, or *File, GitHub, Open a vault from GitHub…*, asks for the same and makes a vault of it.

From then on Tree MD offers to send the changes when it is closed, and to fetch a newer version when the vault is opened; *File, GitHub* does both at any time. No vault is sent or fetched without your consent.
Git does not have to be installed.

**Nothing is written over.** Each sending is a version with a number, on a branch of its own such as `v0013_2026-12-31_19-30-05`; the branch `main` has the list of them. A vault knows from which version it comes and whether it was changed since, by what is in it
and not by clocks. If there is something new on both sides, Tree MD stops and asks which vault goes on. The other one is kept as a whole: that of GitHub under *File, GitHub, Versions…*, that of this computer in `<vault>/backups/not-sent-<time>`,
which can be opened as a vault. Before a fetched version takes the place of the vault, the vault is copied to `<vault>/backups/before-fetching-<time>`; the last three of these copies stay. A new version counts only after it was read back and checked, and when
two computers send at the same moment, GitHub accepts only the first. The last 30 versions stay; Tree MD removes the branches of older ones, and touches no others.

**What GitHub sees.** The database, the attachments and their names, the names of the computers and the list of versions are encrypted on your computer, with a key that only the password unlocks (Argon2id, XChaCha20-Poly1305). Readable are the number and the time of each
version, and how many files it has and how large they are. The password itself is stored nowhere; **if you forget it, nobody can read the versions any more**. From a computer that has the vault you can choose another one: *Connection…, Another password…* sends the vault again with
it. Versions from before still open with the old one until they are removed. The token and the key are in `~/.config/tree-md/config`, which only you can read; who can read that file can also read the vault itself.

While a vault is connected, Tree MD asks GitHub for the list when the vault is opened and about every half an hour while you use it, and notes there, encrypted, that this computer has changes which were not sent, so that the other one can warn you. An attachment is sent in pieces of 2 MB, and only
those that are not there yet; GitHub recommends to keep a repository below 5 GB.

*Search, Check the vault* looks whether the database is sound, whether the search has what the notes have, and whether the file of every
attachment is there with its right size. It changes nothing by itself.

The window and the last ten vaults are remembered in
`~/.config/tree-md/config`, on Windows in `%APPDATA%\tree-md\config`.

Every release keeps the notes of the ones before: it opens a vault of any older format and upgrades it. The tests do this with a
vault of each release (`tests/data`). An older program refuses a vault that a newer one has upgraded. So **try a version that is
still being worked on with another directory** (`./build/tree-md /some/other/vault`), not with the vault you use.

## Running code

A block of code with the name of its language, such as

    ```cpp
    #include <iostream>
    int main() { std::string name; std::cout << "Name? "; std::cin >> name; std::cout << "Hello " << name << "\n"; }
    ```

is run with the button *Run* that comes with the mouse over the block in the preview, or with `F5` in the source. A terminal opens below
the note: it shows what the compiler and the program write, and has a field for what the program asks. *Stop* ends it, also when it would
run forever; *End of input* does what `Ctrl+D` does.

*Settings, Code* has the commands of each language: `clang++` for C++, `clang` for C, and those of Python, JavaScript, Java, Go, Rust, shell and
others. They can be changed (`g++ -O2 -o {program} {source}`) and other languages added. Compilers and interpreters are not part of Tree MD.

- **The code runs with all your rights and is not locked in.** It starts only when you ask for it; read what you have copied from elsewhere.
- It runs in a directory of its own, which is deleted afterwards, together with the files that it has written there.
- The terminal shows plain text. Programs that draw on the whole screen, such as editors, do not work in it.
- On Windows a program has pipes in place of a terminal, so a question may come late if the program does not flush its output; `std::cin` in
  C++ and `input()` in Python do.

## Encrypted notes

*Note, Encryption, Encrypted* (`Ctrl+Shift+X`) encrypts the text of a note and its earlier states. One password, chosen the first time,
is for all of the vault. The notes are locked again when the program ends or was not used for ten minutes (*Settings, Encryption*).

- **Nobody can bring the texts back if you forget the password.** It is stored nowhere.
- *Note, Encryption, Password forgotten…* gives the vault a new password all the same. The texts that are encrypted at that moment stay so, in their
  notes, and the new password does not open them. If the old one comes back to your mind, *Unlock* in such a note takes it, and its notes get the new
  password. If the notes are unlocked at that moment, nothing is lost.
- Titles, tags, properties, tasks, the names of attachments and the attached files are **not** encrypted.
- The search does not find encrypted texts, exports have a remark in their place, and links in them are not followed when a title changes.
- Copies of the database that were made before, by you, by *Backups* or by an upgrade (`tree-md.sqlite3.v4.bak`), still have the text readable.
  Delete them yourself if they should not.

The key of the vault is random and locked with the password through Argon2id (64 MiB); the texts are sealed with XChaCha20-Poly1305. Both
come from [Monocypher](https://monocypher.org).

## Sheets

*Sheets* in the menu, `Shift+F4` or **▦** at the tree opens the sheets of the tree in a tab beside the notes. A new sheet has ten rows and ten columns; there may be 10 000 rows and 200 columns.

- The first row is the heading, which never scrolls away. Whole cells can be bold, italic or struck through; that is all there is of formats, and cells cannot be joined.
- A cell may have several lines: `Alt+Enter` begins a new one, and the row becomes higher.
- *Allowed values…* limits a column to integers, decimal numbers, days, times, a list, a length of the text, or what a formula allows. What does not fit is refused, and what was there before is marked.
- The button in each heading filters and sorts. The sheet remembers both, and **only the view changes**: the rows keep their places and their numbers.
- Formulas have a hundred functions. Numbers in them have a point, and semicolons stand between the arguments: `=ROUND(B2*1.5; 2)`. `Sheet2.B2` is a cell of another sheet.
- `Ctrl+F` finds a text in what the cells of the sheet show.
- *Chart…* draws the selected cells as bars, lines, areas, a pie or points.
- Cells are copied from and to other spreadsheets. Files of theirs are neither read nor written.

The sheets are in the database, and so in all backups. They are **not encrypted**, the search in all notes does not look into them, and they are not exported. Deleting a tree deletes its sheets.

## Search

Words are found by their beginning and all of them must occur. `"several words"` in quotes must follow each other. Conditions keep
only some of the notes, and a minus before one (`-tag:old`) keeps the others:

| Written | Keeps |
|---|---|
| `tag:name`, `tag:"two words"` | notes with the tag |
| `status:done`, `status:do*`, `status:*` | notes whose property `status` is `done`, begins so, or is there at all |
| `changed:7d`, `changed:today`, `created:2026-12`, `changed:>2026-12-01` | notes changed or made in that time (`d`, `w`, `m`, `y`; also `<`, `>=`, `<=`) |
| `tree:garden` | notes of the trees whose name begins so |
| `source:hobbit` | notes with a source whose title or author has this in it |
| `title:tom`, `alias:tom` | notes with this in the title, or in another name |
| `year:>=2020` | notes whose property is at least that, as numbers or as texts (also `<`, `>`, `<=`) |
| `parent:Garden`, `below:Garden` | notes directly below that note, or anywhere below it |
| `links-to:Garden`, `linked-from:Garden` | notes with a link to that note; notes that it has a link to |
| `has:tags` | notes that have some; also `aliases`, `properties`, `sources`, `attachments`, `children`, `parent`, `links`, `backlinks`, `tasks`, `reminders` |
| `is:favourite`, `is:protected`, `is:encrypted` | such notes |

`OR` in capitals between two searches finds what fits one of them. `property.title:x` is for a property that has the name of a condition.

*Keep…* gives a search a name; the kept ones are listed when the field is empty.

### Tables of notes

A block of code of the language `notes` shows the notes that fit such a search as a table, which is always up to date (*Format, Table, Table of notes*):

````
```notes
below:this status:* -status:done
columns: title, status as State, tags, linked-from, changed
sort: changed desc, title
limit: 20
```
````

`this` is the note in which the table stands. A note has to fit every line; `OR` is between parts of one line. Columns are `title`, `tags`, `aliases`, `path`, `parent`, `tree`, `children`, `links`, `linked-from`, `sources`, `attachments`, `created`, `changed`, and any property by
its name. The export as a web site has the table with the exported notes only; the export as markdown keeps the block as it is written.

## Claude

Claude can be asked in two ways, which *Settings, Claude* lets you choose between: with a key of the [Claude API](https://platform.claude.com) (there or in `ANTHROPIC_API_KEY`), or through
[Claude Code](https://code.claude.com/docs) on this computer, see below. The menu *AI* has Claude

- write a new text where the caret is in the source, by your instruction: *Write a new text here* (`Ctrl+G`). It gets the empty lines or blanks that
  it needs there, and in a block of code it is code;
- correct the text that is selected in the source, in its own language: *Correct the selected text* (`Ctrl+Shift+G`);
- do with the selected text what you write: *Own instruction* (`Ctrl+Shift+J`).

The result is shown first and can be edited; nothing changes before you press *Apply*.

Below the result stand the tokens that were used and what they cost, worked out from the list of prices of 2026-12-23; the
[Claude Console](https://platform.claude.com) has the exact amounts.

Only the selected text and the instruction are sent, to Anthropic, and only when you ask for it. For a new text it is the instruction alone, and the language
of the code if the caret is in a block of code (its name only, if it is one that Tree MD knows, and nothing else of that line); *Let Claude read this note* sends the title and the text of the note too. The use is billed by Anthropic.
Model, effort and the instructions for corrections are in the settings. Another model or effort can be chosen where you write an instruction; it holds for
all that Claude does until Tree MD ends, or until you choose again. The key is kept in the file of the configuration, not
encrypted, but readable for your account only.

*Ask Claude about your notes* (`F12`) answers questions from the notes, with links to those that the answer comes from. Claude gets tools with which it searches and reads by itself;
each use of one is a request to the [internal API](docs/internal-api.md) that can only read. So more is sent here than for the other three: what Claude finds and reads, that is titles, paths, tags,
properties, sources, texts, tasks and reminders, and which note is open. It can be kept to one tree. The text of an encrypted note is never sent, also while it is unlocked; its title and tags can be.
The answers to what Claude looks up are kept in the cache of Anthropic for some minutes, so that the next step of a conversation pays only a part of the price for what was sent before; how many tokens came
from there stands beside the price.

*Add a PDF…* gives Claude pages of a PDF with the next question: you choose which, such as `1-10, 15`, and only these are taken out of the file and sent, as they are, with their pictures and tables. So you can ask
about them, or say: *work through these pages and propose changes that bring what they teach into my notes* (one of the *Suggestions*). A conversation can have 100 pages. A page costs roughly 1,500 to 4,600
tokens, once at the full price and then, as it goes with each further step, at that of the cache. An encrypted PDF has to be saved without its protection first.

What other pages show does not come along, nor do files and hidden notes of a page or fields for a password. If a damaged file does not tell for sure what belongs to a page, nothing is taken out, and the dialog says so.
What stays is what the chosen pages themselves have, also where it is not seen, such as the text behind a scanned page, and fonts, which may have letters that only other pages use.

Claude can also propose changes, if you ask for them. *Suggestions* has some for the note that is open. It can propose

- tags, a title, properties and changes to a text,
- to move a note, to split one, to merge several, or to put one into the trash,
- a new note or tree, another name for a tree, and another name for a tag in all notes that have it,
- to add a task, change it or tick it off, and a reminder.

Nothing changes by itself: you see each proposal with its reason, and apply or refuse it. If there are several, *Apply all* applies those that you have not refused. An applied one can be taken back as long as
what it changed was not changed since.

### Through Claude Code

If Claude Code is installed and you have signed in to it, choose *Claude Code* at *Settings, Claude, Claude is asked by*. Tree MD then runs the program `claude` for each question, in an empty
folder of its own, and needs no key. Everything in the menu *AI* works as with the key, and the same is sent.

- What Claude does then is paid as everything else that you do with Claude Code. With a plan such as Pro or Max there is no bill for each request, but it takes from the limits of your plan, which you share with
  Claude Code and claude.ai. If you have signed in with a key or a Console account, it is billed as with the API; Tree MD shows the price then.
- Tree MD does not see how you have signed in and does not sign in for you. A key in `ANTHROPIC_API_KEY` is not handed on to Claude Code.
- Claude Code gets none of its own tools: it cannot read or write files or run commands. For *Ask about your notes* it gets those of Tree MD only, which it reaches by a second `tree-md` that hands the
  requests on through files in the folder. Your settings, hooks, `CLAUDE.md` and other servers for Claude Code are not loaded, and no session is kept.
- It is slower to begin than the API, as a program has to start each time.

## Settings

*File, Settings* (`Ctrl+,`): the look, the sizes of letters, sounds and messages, languages for spelling, the rules of the history, backups,
encryption, the commands that run code, and Claude. They hold for all vaults and are kept in `~/.config/tree-md/config`.

*Help, Look for a new version* asks GitHub for the newest release. *Settings, Appearance* can do it once a day; this is off at first. Nothing
about you, your computer or your notes is sent, and nothing is downloaded: you get the page of the release. This has nothing to do with a vault that you [connect with GitHub](#one-vault-on-several-computers).

Pictures with an address of the web, `![name](https://…)`, are loaded when the preview shows them, so their servers see the address of your computer
and when that was. *Settings, Appearance* can switch this off; a link stands there then. They are kept in memory only, until Tree MD ends,
unless you choose *Keep it as an attachment*. An SVG cannot make Tree MD read other files or addresses.

## Building

Needed: CMake 3.25, Ninja, GCC 14, Qt 6.4 or later (`qt6-base-dev`), SQLite 3 with FTS5 (`libsqlite3-dev`),
libcurl (`libcurl4-openssl-dev`), nlohmann-json (`nlohmann-json3-dev`), and ccache for the preset. The tests take GoogleTest from the system
(`libgtest-dev`) or from a checkout in `~/deps/googletest-v1.15.2`.

```sh
cmake --preset default
cmake --build --preset default
ctest --preset default
./build/tree-md
```

`treemd_tests` tests the core. `treemd_ui_tests` runs the whole window without a display (the platform `offscreen` of Qt), plays the keyboard
and the mouse and answers the dialogs; see `tests/ui/WindowFixture.hpp`.

On GitHub, `.github/workflows/tests.yml` builds everything after each push to `develop` and runs all tests on Linux and on a real Windows, where it also installs, starts and uninstalls the
program. `tools/fetch_sources.sh` gets the libraries that a build for Windows needs, also on your computer.

`-DTREEMD_BUILD_APP=OFF` builds only the core library and its tests, without Qt. `tools/run_in_window.sh` plays input to the
program in a private X server and takes pictures.

## Releases

`cpack` in the build directory writes two packages to `dist/`.

**Debian 13, Ubuntu 25.04 and later**: `tree-md_<version>_amd64.deb`. It takes Qt from the system, in the version that it was built with or a later one, puts Tree MD into the menu, and the newer one updates the older one:

```sh
sudo apt install ./tree-md_0.9.0_amd64.deb
```

**Without rights of an administrator**, or on other Linux systems with Qt 6.8 (its library `qt6-base`, for Wayland also `qt6-wayland`; for the sound of reminders `pw-play`, `paplay` or `aplay`): `tree-md-<version>-linux-x86_64.tar.gz` installs or updates it for one user:

```sh
tar -xzf tree-md-0.9.0-linux-x86_64.tar.gz -C ~/.local --strip-components=1
```

Up to 0.7.0 Tree MD brought libraries of its own. After an update from such a version, this removes them:
```sh
rm -rf ~/.local/lib/tree-md ~/.local/share/doc/tree-md/licenses/SDL3 ~/.local/share/doc/tree-md/licenses/SDL3_mixer
```

After an update from 0.5.0, this removes the files that only that version had, and the folders of them that are empty then:

```sh
(cd ~/.local/share/doc/tree-md && xargs rm -f < removed-since-0.5.0.txt && { rmdir tree-md-web/css tree-md-web/js tree-md-web 2> /dev/null || true; })
```

**Windows 10 (1903) and later**: `tools/package_windows.sh` makes both packages on Linux with MinGW-w64; its head lists what it needs.
`tree-md-<version>-windows-setup.exe` installs Tree MD for one user, without rights of an administrator, with an entry in the start menu, and
updates an older version. The installer takes a folder of its own: one with other files in it is refused. If it is installed in two folders, uninstalling one leaves the other. It is not signed, so Windows may warn before it starts it (*More info, Run anyway*).
`tree-md-<version>-windows-x86_64.zip` needs no installation: unpack it anywhere, a newer version into a new folder, and start `tree-md.exe`.

No package touches the notes or the settings, and uninstalling leaves them.

For a new release: set the version in `CMakeLists.txt`, write `CHANGELOG.md`, set the version in the commands above and in `web/index.html`, write what the packages no longer have to `packaging/removed-since-<last version>.txt`, and add a vault of it to the tests with
`TREEMD_NEW_VAULT=tests/data/vault-<version>.sqlite3 ./build/treemd_tests --gtest_also_run_disabled_tests --gtest_filter='*WriteOne'`.
A schema that was released is never changed; changes are a new one after it.

## Licence

Tree MD is under the [MIT licence](LICENSE). Qt is under the LGPL 3: Tree MD is linked with its shared libraries, which can be replaced. The parts of others that come with it have their own ones; they are named below and lie in the
directories of the parts. The Czech dictionary is a separate file under the GPL 2, which the program only reads.

## The code

- `src/core` has no user interface: `Store` (the database), `Tasks` (tasks and reminders in it), `Vault` (the directory with attachments), `WikiLink`, `Markdown` (a
  text as a tree of blocks), `MarkdownEdit` (what the tool bar does to a text), `Api` (the internal API: requests and answers in JSON).
- `src/ui` is the window, with Qt Widgets. `Host` in `Ui.hpp` is what its parts ask of `MainWindow`. The colours, letters and sizes are in `Theme`, what Qt draws (buttons, tabs, menus, scroll
  bars) in `Look`, and widgets that Qt does not have in `Widgets`. Texts are UTF-8 in `std::string` everywhere; only what is given to a widget is a `QString`, by `qs()` and `str()`.
- `web` is the web site: one page with its pictures and fonts, without scripts and without anything from other servers. Open `web/index.html`,
  or put the directory on any web server. The fonts are Red Hat Display, Text and Mono under the SIL Open Font License 1.1.
- `third_party/md4c` is [md4c](https://github.com/mity/md4c) 0.5.2 by Martin Mitáš, under the MIT license.
- `third_party/hunspell` is [Hunspell](https://hunspell.github.io) 1.7.2, under the MPL 1.1 (or GPL 2, LGPL 2.1), and `third_party/dictionaries` has the
  dictionaries of LibreOffice for Czech (by Pavel Janík, under the GPL 2) and for American English. See the files with them.
- `third_party/monocypher` is [Monocypher](https://monocypher.org) 4.0.2 by Loup Vaillant, under the BSD license or CC-0.
- `third_party/libwebp` is the part of [libwebp](https://chromium.googlesource.com/webm/libwebp) 1.6.0 by Google that reads pictures, under the BSD license.
- `third_party/lunasvg` is [LunaSVG](https://github.com/sammycage/lunasvg) 3.5.0 with PlutoVG by Samuel Ugochukwu, under the MIT license; PlutoVG has a part of
  FreeType, under the FreeType License. Tree MD has added limits for time and size, and files that an SVG names are not read.
- `third_party/noto-emoji` is [Noto Emoji](https://github.com/google/fonts/tree/main/ofl/notoemoji) by Google at weight 400, under the
  SIL Open Font License 1.1. The preview takes coloured emoji from Noto Color Emoji if the system has it.

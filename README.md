# Tree MD

Tree MD (`tree-md`) is a desktop editor for markdown notes that are kept in trees. Written in C++23 with
[CNAUI](https://github.com/libcna/cna-ui), an implementation of the JavaFX API in C++; the notes are in a SQLite database. It runs on Linux
and Windows; both packages are at [Releases](https://github.com/libcna/tree-md/releases).

![Tree MD with a tree of notes, the source of one and its preview, and its tasks, tags and properties](docs/screenshot.png)

- **Trees.** A vault has any number of named trees. A note belongs to one tree and has a parent note in the same tree, or none.
  Notes are moved by dragging, with the buttons below the tree or with `Alt` and the arrow keys, also to another tree.
- **Tabs** with a history each. The open notes are there again at the next start.
- **The path** of the note stands at the top; every part of it can be clicked.
- **Editing** with a tool bar, a menu and keys; source, source with preview, or preview. Both sides scroll together. Notes are saved by themselves.
  Text can be selected with the mouse and copied in the preview, too; a block of code has a button for it.
- **Tables**: `Tab` goes to the next cell and writes the columns below each other; *Format, Table* does the rest.
- **Code** in the preview has syntax colours.
- **Spelling**: wrong words are underlined, in Czech and English at once. More dictionaries of Hunspell can be put into `~/.config/tree-md/dictionaries` (`%APPDATA%\tree-md\dictionaries`).
- **Contents**: the headings of the note in the panel at the right; a click, or `Ctrl+Shift+O`, goes to one.
- **Templates**: any note with the tag `template`. `{{date}}`, `{{time}}`, `{{weekday}}` and `{{title}}` in it are filled in and the caret goes to `{{cursor}}`. `Ctrl+Shift+D` opens the note of today, made of
  the template with the title "Daily note" if there is one.
  The preview has headings in colours, emoji in colours and the common tags of HTML.
- **Tasks** of a tree or of one note, with a deadline, a group, a description and "ASAP". A task may come again after a number of days. Those that are overdue are told in red at the
  top of the window, with a sound.
- **Reminders** bring a note back to mind after some days. They stay above the notes until they are put off or confirmed.
  All of them are listed below the tasks (`F9`).
- **Calendar** (`Ctrl+Shift+C`): a month with the daily notes, the deadlines and the reminders.
- **Inbox**: `Ctrl+Shift+A` writes an idea down as a note below "Inbox". `tree-md --capture` opens a small window for it from anywhere, so give it a key in the settings of your desktop;
  `tree-md --capture some words` and `… | tree-md --capture -` need no window at all. Tree MD may be open meanwhile.
- **Links** between notes, suggested while you type `[[`, with a list of the notes that link to the one you read.
- **Search** in all titles and texts while you type (SQLite FTS5), without regard to case and accents.
- **Protected** notes cannot be changed or deleted, and no note can be added directly below them. When a note with notes below it is protected, or its protection is taken
  away, tree-md asks whether the notes below are meant too.
- **Encrypted** notes (`Ctrl+Shift+X`), whose text only your password opens. See below.
- **History.** Earlier titles and texts of a note are kept, by default one every ten minutes of writing and the last hundred. The
  history shows what has changed since and brings a state back. Tags, properties and attachments have no history.
- **Claude** can correct the language of a selected text, or do with it what you write. See below.
- **Export** of a note with all notes below it as web pages (the tree, tags, properties, attachments and links between the notes), or as markdown files whose folders are the
  tree, with tags and properties as YAML front matter and with links that lead to the files.
  The pages need no server and no scripts. Links to notes that are not exported become plain text.
- **Tags, properties** (pairs of a key and a value), **favourites, attachments** (a picture can be pasted from the clipboard), and a trash.
- **Looks**: light or dark (`F8`), the size of the letters (`Ctrl++`, `Ctrl+-`, `Ctrl` and the wheel) and of the whole interface.

`F1` shows all keys.

## Links

| Written | Leads to |
|---|---|
| `[[std::vector]]` | the note of this title; if there are several, tree-md asks which one; if there is none, it offers to create it |
| `[[std::vector\|the class]]` | the same, shown with another text |
| `[[0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11]]` | the note with this identifier, shown with its title |
| `[[0b9f6c1e-5a52-4d0e-9a53-0c1f5a2e7d11\|vector]]` | the same, shown with this text |
| `![[picture.png]]` | an attachment of the note; pictures are shown in place |

*Copy link* and *Link to a note* write the title if only one note has it, else the identifier. When a note gets another title,
the links to its old title are changed in all notes but the protected ones, unless several notes had that title.

## The vault

```
<vault>/tree-md.sqlite3                       the notes
<vault>/attachments/<identifier of a note>/   its attachments, as ordinary files
<vault>/backups/                              copies of the database that Tree MD makes by itself
<vault>/tree-md.lock                          keeps a second tree-md from opening the same vault
```

The first start makes a vault in `~/.local/share/tree-md/vault`, on Windows in `%LOCALAPPDATA%\tree-md\vault`. *File, Open another vault* or `tree-md <directory>` opens
another one. When a newer version of Tree MD changes the format of the database, it first puts a copy of it next to it
(`tree-md.sqlite3.v2.bak` for format 2); to go back, rename the copy to `tree-md.sqlite3`.

Once a day a checked copy of the database goes to `<vault>/backups`, and the last ten stay. How often, how many and where is in
*Settings, Backups*; a folder on another disk also helps when a disk fails.

*File, Back up the database* writes a checked copy of it, `tree-md-<date>-<time>.sqlite3`, to a folder of your choice, also while you
work. It has everything but the files of attachments. To go back to it, close Tree MD, move `tree-md.sqlite3` and, if they are there,
`tree-md.sqlite3-wal` and `tree-md.sqlite3-shm` away, and put the copy there as `tree-md.sqlite3`. For a backup with the attachments, close
Tree MD and copy the whole directory.

The window and the last vault are remembered in
`~/.config/tree-md/config`, on Windows in `%APPDATA%\tree-md\config`.

Every release keeps the notes of the ones before: it opens a vault of any older format and upgrades it. The tests do this with a
vault of each release (`tests/data`). An older program refuses a vault that a newer one has upgraded. So **try a version that is
still being worked on with another directory** (`./build/tree-md /some/other/vault`), not with the vault you use.

## Encrypted notes

*Note, Encryption, Encrypted* (`Ctrl+Shift+X`) encrypts the text of a note and its earlier states. One password, chosen the first time,
is for all of the vault. The notes are locked again when the program ends or was not used for ten minutes (*Settings, Encryption*).

- **Nobody can bring the texts back if you forget the password.** It is stored nowhere.
- Titles, tags, properties, tasks, the names of attachments and the attached files are **not** encrypted.
- The search does not find encrypted texts, exports have a remark in their place, and links in them are not followed when a title changes.
- Copies of the database that were made before, by you, by *Backups* or by an upgrade (`tree-md.sqlite3.v4.bak`), still have the text readable.
  Delete them yourself if they should not.

The key of the vault is random and locked with the password through Argon2id (64 MiB); the texts are sealed with XChaCha20-Poly1305. Both
come from [Monocypher](https://monocypher.org).

## Search

Words are found by their beginning and all of them must occur. `"several words"` in quotes must follow each other. Conditions keep
only some of the notes, and a minus before one (`-tag:old`) keeps the others:

| Written | Keeps |
|---|---|
| `tag:name`, `tag:"two words"` | notes with the tag |
| `status:done`, `status:do*`, `status:*` | notes whose property `status` is `done`, begins so, or is there at all |
| `changed:7d`, `changed:today`, `created:2026-12`, `changed:>2026-12-01` | notes changed or made in that time (`d`, `w`, `m`, `y`; also `<`, `>=`, `<=`) |
| `tree:garden` | notes of the trees whose name begins so |
| `is:favourite`, `is:protected`, `is:encrypted` | such notes |

*Keep…* gives a search a name; the kept ones are listed when the field is empty.

## Claude

With a key of the [Claude API](https://platform.claude.com) in the settings (or in `ANTHROPIC_API_KEY`), the menu *AI* has Claude
work on the text that is selected in the source: *Correct the selected text* (`Ctrl+Shift+G`) corrects it in its own language, and
*Own instruction* (`Ctrl+Shift+J`) does what you write. The result is shown first and can be edited; nothing changes before you press *Apply*.

Below the result stand the tokens that were used and what they cost, worked out from the list of prices of 2026-12-23; the
[Claude Console](https://platform.claude.com) has the exact amounts.

Only the selected text and the instruction are sent, to Anthropic, and only when you ask for it. The use is billed by Anthropic.
Model, effort and the instructions for corrections are in the settings. The key is kept in the file of the configuration, not
encrypted, but readable for your account only.

## Settings

*File, Settings* (`Ctrl+,`): the colours of headings 1 to 6, the sizes of letters, the rules of the history, the sound, and Claude. They hold
for all vaults and are kept in `~/.config/tree-md/config`.

## Building

Needed: CMake 3.25, Ninja, GCC 14, SQLite 3 with FTS5 (`libsqlite3-dev`),
libcurl (`libcurl4-openssl-dev`), nlohmann-json (`nlohmann-json3-dev`), ccache for the preset, and
[cna-ui](https://github.com/libcna/cna-ui) with what it needs (see its README) in the directory next to this one.

```sh
cmake --preset default
cmake --build --preset default
ctest --preset default
./build/tree-md
```

`treemd_tests` tests the core. `treemd_ui_tests` runs the whole window in a host of CNAUI without a display, plays the keyboard
and the mouse and answers the dialogs; see `tests/ui/WindowFixture.hpp`.

`-DTREEMD_BUILD_APP=OFF` builds only the core library and its tests, without CNAUI. `tools/run_in_window.sh` plays input to the
program in a private X server and takes pictures.

## Releases

`cpack` in the build directory writes `dist/tree-md-<version>-linux-x86_64.tar.gz`. The program in it does not need the build
directory. It installs or updates Tree MD for one user like this, and does not touch notes or settings:

```sh
tar -xzf tree-md-0.1.1-linux-x86_64.tar.gz -C ~/.local --strip-components=1
```

`tools/package_windows.sh` makes `dist/tree-md-<version>-windows-x86_64.zip` on Linux with MinGW-w64; its head lists what it needs. On
Windows 10 (1903) or later, unpack it anywhere and start `tree-md.exe`. To update, put the new files over the old ones; the notes are
elsewhere. Emoji are in one colour there, because the emoji font of Windows has no pictures that the preview can take.

For a new release: set the version in `CMakeLists.txt`, write `CHANGELOG.md`, and add a vault of it to the tests with
`TREEMD_NEW_VAULT=tests/data/vault-<version>.sqlite3 ./build/treemd_tests --gtest_also_run_disabled_tests --gtest_filter='*WriteOne'`.
A schema that was released is never changed; changes are a new one after it.

## The code

- `src/core` has no user interface: `Store` (the database), `Tasks` (tasks and reminders in it), `Vault` (the directory with attachments), `WikiLink`, `Markdown` (a
  text as a tree of blocks), `MarkdownEdit` (what the tool bar does to a text).
- `src/ui` is the window. `Host` in `Ui.hpp` is what its parts ask of `MainWindow`.
- `third_party/md4c` is [md4c](https://github.com/mity/md4c) 0.5.2 by Martin Mitáš, under the MIT license.
- `third_party/noto-emoji` is [Noto Emoji](https://github.com/google/fonts/tree/main/ofl/notoemoji) by Google at weight 400, under the
  SIL Open Font License 1.1. The preview takes coloured emoji from Noto Color Emoji if the system has it.

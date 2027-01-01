# Changes

## 0.9.0 (unreleased)

- Code was refactored and split into namespaces.

## 0.8.1 (2026-12-31)

- **One vault on several computers**, one after the other, by way of a private repository on GitHub: *File, GitHub* connects the vault, sends it and fetches it. It goes there as a whole and encrypted with a password of yours; the token and the
  key are kept on your computer only. Tree MD offers to send changes when it is closed, and to fetch a newer version when the vault is opened. It never mixes two vaults and writes nothing over: with changes on both sides you choose which vault
  goes on, and the other one is kept as a whole. The last 30 versions stay, and each can be made a vault of its own.
- The list of vaults at the start can open a vault from GitHub.
- The database keeps format 10.

## 0.8.0 (2026-12-31)

- **A wanted note may have the name of another note**, its title or an alias. Until now such a name was refused; now Tree MD tells which note has it and asks. The list and the suggestions after `[[` say so, too. When the
  note is made, Tree MD asks whether the other one, in whatever tree it is, loses the alias, so that links to the name lead to the new note. In the internal API, `POST /trees/{id}/wanted` takes `separate`.
- **Moves in the tree can be taken back**: `Ctrl+Z` in the tree undoes the last move of a note, `Ctrl+Y` does it again. Notes that were put into the trash come back in the same way. The menu *Note* has both and tells what
  they mean. Tree MD remembers the last hundred steps until it is closed. A note that was moved in another way since, such as by a request of a program, stays where it is.
- **Several notes can be selected in the tree**: `Shift` and a click selects all up to that note, `Ctrl+Shift` and a click one more, `Ctrl+A` all that is shown. They are dragged, moved and deleted together, and the menu of the
  right button adds tags to all of them or exports them into one folder, where links between them lead to each other. `Ctrl` and a click still opens a new tab.
- **The title of a note may be the alias of another one**: Tree MD tells it now when a note gets such a title, and offers to remove the alias, so that links to the name lead to the note. If another note has the same title, the
  line at the bottom tells it.
- **Tasks come again on a day of the week or of the month**: besides after a number of days, now also every Monday or on the 1st of every month. Day 31 is always the last day of the month. In the internal API it is `repeat_on`,
  and Claude can propose it.
- **Tags and properties have a history, too**: a state of a note is kept before they are changed, the history shows what has changed, and *Restore this version* brings them back with the title and the text.
- **A note can be shown inside of another one**: `![[Note]]` in a text shows the whole text of that note in the preview, `![[Note#Heading]]` only what stands below this heading. It is always the present text, with its pictures, links and
  tables of notes, and its title above it leads to the note. After `![[` notes are suggested besides attachments. Such a note counts as linked, and follows a new title. An encrypted note is not shown, nor does a note show itself.
  Exported web pages show it in place, too; in markdown files it is a link.
- Links whose names have a backslash before a sign, such as `[[snake\_case]]`, are kept as what the preview shows: they are in *Linked from* of that note and follow its new title.
- `!\[[Note]]`, with a backslash before a bracket, is shown as it is written, without the backslash. Until now it showed the attachment of that name all the same.
- **The menu of a link** in the preview: a click with the right button offers to open the note, also in a new tab.
- **The database has format 10** for tasks, tags and properties. When a vault is opened, it is upgraded, and a copy of the database is put next to it before (`tree-md.sqlite3.v9.bak`). Version 0.7.3 and older ones cannot open an upgraded vault.
- In lists such as that of the wanted notes, a line that has no room shows its whole text while the pointer rests on it.

## 0.7.3 (2026-12-29)

- **Find in a sheet**: `Ctrl+F`, or *Find* in the tool bar, finds a text in the cells of the present sheet, as it does in a note. It looks for what the cells show, so for the result of a formula; capitals and accents make no
  difference. `Enter` goes to the next cell in the order that is seen, `Shift+Enter` to the one before. Rows that a filter hides are not shown, but it tells if the text is there, too.
- **Cells with several lines**: `Alt+Enter` or `Ctrl+Enter` begins a new line in a cell of a sheet, and the row becomes higher, up to eight lines. Line ends of a text that is pasted stay; until now they became blanks. They go to
  other spreadsheets and come from them, too. Version 0.7.2 can open such a vault, but shows the text on one line and makes blanks of the line ends if the cell is changed there.
- **Depth of the graph**: *Around this note* shows the notes that are up to 20 steps away from it, as many as you choose. Until now it was always two. The graph remembers the number.
  Another note can be put into the middle there, and *Around this note* is offered while a sheet is shown, too.
- The database keeps format 9.

## 0.7.2 (2026-12-28)

- **Daily notes are kept by year and month**: that of 2026-12-24 is *Daily notes / 2026 / 12 / 2026-12-24*, the newest first everywhere. The daily notes that are there already are moved to their months when the vault is
  opened. Links to them stay as they are. Version 0.7.1 can open the vault, too, but looks for the note of today right below *Daily notes* and makes a second one there.
- A note that is dragged into the window of another vault moves nothing there any more. With Wayland, 0.7.1 moved the note of that vault that had the same number. A text field takes the link to the note, now also with X11.
- What is copied from the preview and looked for there is the text itself, also with rare signs such as a separator of lines (U+2028), for which another sign was copied.
- The database keeps format 9.

## 0.7.1 (2026-12-28)

- The window is made with **Qt 6** now, and not with a library of its own. It looks and works as before. On Linux Qt comes from the system: the package needs Debian 13, Ubuntu 25.04 or later. On Windows it lies beside
  the program, a driver with OpenGL is not needed any more, and emoji have their colours in the preview.
- On Linux with Wayland the window is drawn by Wayland itself, and so its letters are sharp at every scale of the screen.
- The sound of reminders is played by a program of the system on Linux: `pw-play`, `paplay` or `aplay`. *Settings* tell if there is none.
- **Tree MD in a browser is gone.** A vault that is there comes to the desktop with *File, Back up the whole vault…* in the page of version 0.7.0 and *Restore a full backup…* here.
- The database keeps format 9, so 0.7.0 and 0.7.1 can open the same vaults.

## 0.7.0 (2026-12-27)

- **Duplicate a note**: *Note, Duplicate…* (`Shift+F2`), also in the menu of the tree, asks for a title and puts a note with the same text right behind the present one. The files that the text shows or links to come along;
  tags, properties and sources do if you tick it. The copy of an encrypted note is encrypted, too.
- **Search with conditions**: *Conditions…* in the panel *Search* (`Shift+F3`) puts a search together from conditions that you choose, groups of them with *or* between, and shows how many notes fit. The text of the search
  stands below and can be written there as before; each follows the other. A name keeps the search, and **✎** beside a kept one changes its conditions or its name.
- **Linked to** in the details, behind *Linked from*, lists the notes that the note has a link to.
- *Find in the note* works in the preview, too: it stays there and marks the place in the text that is read. In *Split* both sides show it.
- **Unlinked mentions** in the details: where a text has the title or an alias of another note but no link to it, in this note and in others. **Link** makes a link of the words; the text before is in the history.
- **Similar notes** in the details: notes of the same tree that share seldom words or tags with this one and are not linked with it. Everything is found on your computer.
- Claude can propose to remove aliases of a note. The proposal tells in which notes links are written with such a name.
- The graph remembers what it shows: this tree, all trees, or what is around the note.
- **Sheets**: every tree has its own small spreadsheet, in a tab beside the notes (*Sheets* in the menu, `Shift+F4`). It has a heading that stays in sight, fixed columns, filters, an order that changes only what is seen,
  columns that take only what is allowed, about a hundred functions, and charts. Everything is stored at once and can be undone. Sheets are not encrypted, and the search does not look into them.
- On Windows an answer of Tree MD to Claude Code is not lost any more if its file cannot be read for a moment.
- *File, Import from Memory Galaxy…* is gone.
- The database has **format 9** now. Tree MD puts a copy of a vault of an earlier format next to it (`tree-md.sqlite3.v8.bak`) before it upgrades it. Version 0.6.0 cannot open the vault afterwards.

## 0.6.0 (2026-12-26)

- **A backup of the whole vault**: *File, Back up the whole vault…* writes the database and the files of all attachments into one ZIP archive, while Tree MD is open, and reads it again to
  check it. *File, Restore a full backup…*, or *Restore a backup…* in the list of vaults, makes a new vault of it. Any program that unpacks ZIP archives makes a vault of it, too.
- **Links to headings**: `[[Note#Heading]]`, and `[[#Heading]]` in the same note. The headings are suggested after `#`, a click goes to the heading, and both exports write links that lead there.
  They count as links to the note, follow its new title, and *Check links and attachments* finds those whose heading is not there.
  A note whose title has the `#` itself goes before a heading. A link such as `[[Garden#Trees]]` that was in a vault before now leads to the note *Garden*, if no note is called *Garden#Trees*.
- **Raw links** for names with signs that a link is made of: `[[[[||]]]]` leads to the note *||*, and `[[[[std::map::operator[]]]]]` to *std::map::operator[]*. All between the four brackets is the name, as in a raw
  string of C++. The suggestions, *Copy link* and a new title write them where the identifier had to be used until now.
- **Tables of notes**: a block of code of the language `notes` shows the notes that fit a search as a table, with the columns, the order and the number of rows that you choose. It is always up to date.
- **More conditions of the search**: `title:`, `alias:`, `parent:`, `below:`, `links-to:`, `linked-from:`, `has:tags` and the like, `year:>=2020` for properties, and `OR` between two searches. A property that is called
  as one of these, such as *title*, is `property.title:` now.
- **Sources**: a note can refer to one or more sources, such as a book, an article or a page of the web, each with a page, a chapter and a remark. They are at the right of the note, and all sources with the notes
  that refer to them at *Note, Sources…* (`Shift+F9`). The search knows `source:hobbit`, both exports write them, and a new note of a template gets those of the template.
- **The database has format 8**, because of the sources. A vault is upgraded when it is opened, after a copy `tree-md.sqlite3.v6.bak` was put beside it; nothing in it is lost, but 0.5.1 and older versions cannot
  open it any more, only the copy. Format 7 was never released: such a vault is refused and left as it is, see `tools/format_7_to_6.py`.
- **Tree MD in a browser**: `tools/build_for_browser.sh` makes a page of it. It needs no server but one for its files; the notes are in the storage of the browser. The README says what is different there.
- **Questions about your notes**: *AI, Ask Claude about your notes…* (`F12`). Claude searches and reads the notes itself and answers with links to them; you can ask on. It can only read, sees no text of an encrypted note,
  and can be kept to one tree. What it finds and reads is sent to Anthropic.
- **Changes that Claude proposes**: tags, a title, properties, links and other changes to a text, moving a note, splitting one, merging several, putting one into the trash, new notes and trees, other names for
  trees and tags, tasks and reminders. You see what each would change and apply or refuse it, one by one or all at once; an applied one can be taken back. In the next question Claude is told what you have decided.
- **Pages of a PDF for Claude**: *Add a PDF…* in the conversation sends the pages that you choose with the next question. Claude can answer from them, or propose how to bring what they say into the notes that you
  have. It works with the API and through Claude Code.
- **Claude through Claude Code**: *Settings, Claude, Claude is asked by* can be the program Claude Code on this computer instead of the API with a key. What Claude does then takes from the limits of your plan,
  without a bill for each request, or is billed if you have signed in to Claude Code with a key. It works for everything in the menu *AI*. Claude Code gets no tools but those that read your notes.
- Links in the preview can be clicked again where the text behind them is broken into lines, which was so most of all beside the source, and a text beside a link that is broken is no part of it any more.
- On Windows a message tells why Tree MD cannot start, for example without OpenGL 3.3. Before, it ended without a word.
- The graph of notes remembers whether *Parents and children* is ticked.
- The prices of Claude count what is read from the cache with the discount of each model, and the number of these tokens is shown.
- Internal API: `linked_from` of a note says in which `tree` each note is, `GET /search` can be kept to one `tree`, and `POST /together` changes several notes or none,
  also when they are moved or taken out of the trash. `/sources`, `GET /properties`, `GET /links`, `GET /tags` of one tree, `last_done_at` in `PATCH /tasks/{id}`,
  and `DELETE` of an empty tree are new.

## 0.5.1 (2026-12-25)

Tree MD is an application for the desktop, and nothing else. The format of the database is the same as in 0.4.0 and 0.5.0: vaults go to and fro between these versions.
A vault that was opened with a version built from the sources between 0.5.0 and this one may have format 7, which was never released, and is refused as one of a newer version.
`tools/format_7_to_6.py` makes a database of format 6 of it, with everything that is in it; its head tells how.

- **The REST server is gone**, and with it *Settings, REST*, the tokens, `tree-md --serve` and `tree-md --new-token`. Tree MD opens no port, and other programs cannot use the notes
  through it any more. What 0.5.0 has kept about it in the configuration, also the tokens, is taken out at the first start. Scripts that used it have to stay with 0.5.0.
- **Tree MD in a browser (`tree-md-web`) is gone**, as it needed that server. The installer for Windows and the package for Debian take its files away at the update. Who updates with the `tar.gz`
  does it with one more command, see *Releases* in `README.md`.
- **The internal API stays**: the requests in the window, without a server, are at *File, Internal API…* now. `docs/internal-api.md` describes them.
  - `If-Match` is not compulsory for `PATCH` any more. With it, a request is not done if the note has changed since; without it, it still does not write over a text that was being typed.
  - A title and the title of before as an alias can be set in one request.
  - The revision of a note (`ETag`) changes with *favourite*, too.
  - The `id` of a wanted note and of a kept search is not given to another one after it was removed. It is a text now, such as `1798204525980-5f3a9c01d2e4b678`.
  - All requests that change a note compare `If-Match`, also those for its files and reminders and the one that takes it out of the trash. Before, these passed over it.
  - `{{name.etag}}` in a text of requests is an error if that answer has no revision, as a list. Before, the request was done without comparing.
  - `POST /wanted/{id}/keep` is new: the name stays in the list also when its last link goes.
  - Two properties whose names differ only in blanks around them are refused; before, one of them was lost.
  - A note of a template that is refused leaves no copied files behind.
  - Aliases and properties get the order of the request, also if they were there before.
  - `POST /daily` and `POST /inbox` with a `tree` other than the one that has "Daily notes" or "Inbox" are refused. Before, the note was put into that other tree without a word.
  - The time of a reminder keeps its thousandths of a second, and one such as `00.xyzZ` is refused.
  - A text that is replaced can be brought back only while the history is on. `GET /` tells whether it is, and the console warns if it is not.
  - `POST /markdown`, `GET /changes` and the `parts` of a hit in the search are gone. They were for a program that shows notes.
- **The installer for Windows does not install into a folder that has other files in it** and offers a new one inside it. Before, files of the same names were replaced, such as the
  `uninstall.exe` of another program, and removed when Tree MD was uninstalled.
  A file called `tree-md.exe` alone does not make a folder one of Tree MD. If Tree MD is installed in two folders, uninstalling one leaves the shortcuts and the entry in Windows of the other.
- **Pasting in Windows** takes only what was selected. Before, the text around it came, too, if the other program had put its whole page on the clipboard. A part of a link, of code or of bold text stays one.
- **Export as markdown files**: properties that look like a date are texts (`"2026-12-24"`), as they are in Tree MD, and `2026-02-31` is no error for other programs. `![[photo.png]]` leads to this file, also if there is a `Photo.png`. A note with thousands of links to files
  is exported at once; before, the window stood still for many seconds.
- **Protecting a note with all below it** leaves the files of notes in the trash alone. Those that were locked so before can be written again when their note is taken out of the trash.
- **What you are typing at the right stays**: a tag, an alias or a property that is half typed, and the place of the caret in it, also stays when anything else changes in the vault.
- **A new text by Claude in a block of code**: only the language is told, if it is a known one. Before, everything behind the fence was sent, also when Claude was
  not to read the note. The dialog says what is sent.

## 0.5.0 (2026-12-24)

The format of the database is the same as in 0.4.0.

- **The notes for other programs (REST).** Programs on the same computer can read the notes, and change them if you allow it: trees, notes, tags, the
  search, attachments, the trash, tasks and reminders, the calendar, the history, wanted notes. It is off until you make a token in *Settings, REST* and switch it on. What a program changes is shown at once,
  and it cannot write over what you are typing. `tree-md --serve <directory>` does the same without a window. See `docs/rest-api.md`.
- **The same requests in the window**, without a server and without a token: *File, Requests as over REST…*. One request with its method, address, parameters and
  body, or several written as a text, where later ones can use the answers of earlier ones.
- **Tree MD in a browser**: `tree-md-web`, a page without any other software, which uses REST. It looks like the window, and on small screens it has a look of its own.
- **Help as a tree of notes**: *Help, Make the help tree 'Tree MD'…* writes a manual into the vault. If there is a tree of this name, Tree MD asks whether to overwrite it.
- *AI, Write a new text here* (`Ctrl+G`): Claude writes a text by your instruction, and it is put where the caret is. Only the instruction is sent, unless
  you let Claude read the note, so that the new text fits in.
- The model and the effort can be chosen where an instruction for Claude is written. They hold for all that Claude does from then on, until Tree MD ends; after
  the next start those of the settings are used again.

## 0.4.1 (2026-12-24)

The format of the database is the same as in 0.4.0.

- The list of wanted notes can be ordered by name or by the time when a name came into it, the newest or the oldest first. The vault remembers the order.
- A link in a note leads to the other note of the same name. Before, it asked which one is meant, though nobody links from a note to itself. The preview, the
  list of the notes that link here, the graph, new titles and both exports see it the same way.
- *Parents and children* in the graph: the notes without a parent hang on a point "Root", one for each tree. It is no note, and a click on it does nothing.
- A wanted note that was removed from the list does not come back when a note is thrown away, restored or moved below which the note of that name was already
  in the trash.

## 0.4.0 (2026-12-24)

The format of the database is new (6). A vault is upgraded only after *Upgrade and open* (or at once with
`tree-md <directory>`), and a copy of its database, `tree-md.sqlite3.v5.bak`, is made first. Older versions do not open an upgraded vault.

- **Wanted notes**: names of notes that are still to be made, a list for each tree (*Wanted* at the left). While you type a name, Tree MD shows
  the notes and the wanted ones that are called so. A new link to a name that no note of the tree has puts it there by itself, and it goes
  with the last such link unless you have added or kept it. Links to notes that are not there are in the list after the upgrade, too, and when the note
  that they lead to is thrown away, moved to another tree or loses the alias.
  When a note gets the name of a wanted one, by its title or an alias, Tree MD asks whether it goes off the list.
  Links in encrypted notes want nothing, as the names would be readable.
- **Aliases**: a note may have other names, in its details at the right. Links by them lead to it, they are suggested after `[[`, and searches find them.
  An alias takes no link away from another note: if both are called so, a click asks which one is meant, and Tree MD says so before the alias is added.
  Export as markdown writes them as `aliases`.

Corrections:

- *Replace in many notes*: a note that was left out stays so when the texts are changed. If more than 300 notes have the text, those that are not listed
  are changed only when you say so. The dialog says how many notes will change, and does not promise a history when *Settings* keeps none.
  It looks through large vaults faster, and not at all when only the new text is changed.
- *Backups*: the copy that was just made is never removed, also after the clock was set back.
- A copy of a vault does not remove the backups of the original in a folder that both use. For this a vault gets a new mark when its place or the
  computer changes, and once with this version: copies with the old mark in such a folder stay there until you remove them. In the vault's own folder all goes on as before.
- `Tab` in a table and *Format, Table* leave alone what stands directly below the table, such as a heading, a quotation or a list with a `|` in it.
  They work in a table that begins in the line of a list item, too.
- An idea for the *Inbox* becomes one note also when its file cannot be removed, and Tree MD says so. If another text comes into that file, it is a note of
  its own. One bad file does not hold up the others, and a file that another program is still writing is left until it is done.
- `tree-md --capture` refuses a text of more than 16 MiB, which would never have come into the vault.
- Several windows of Tree MD keep the settings that the others have changed, and quick notes go to the vault that was opened last.
  If the settings cannot be written, the window says so.
- When an earlier state of a note comes back, other notes whose links change with its title keep their earlier states.
- If a note cannot be made from a template, nothing of it stays.
- Export to markdown: a link of a note to itself is right also when the file gets another name, and no property comes twice.

## 0.3.0 (2026-12-24)

The format of the database is the same as in 0.2.0.

- At the start Tree MD asks which vault to open: one that was open before, another one or a new one. It does not open the last one by itself any more.
  A vault of an older version is marked, and it is upgraded only after *Upgrade and open*. `tree-md <directory>` still opens a vault at once.
- *File, Open another vault* shows the same list.
- *File, Back up the database* puts the copy next to the database, with the date and the time in its name, and does not ask for a folder any more.
- The menus say *Protect* or *Unprotect*, as the note needs it.
- Pictures with an address of the web are shown in the preview. *Settings, Appearance* can switch this off.
- The preview shows WebP and SVG, too.
- A click on a picture in the preview shows it over the whole window. The right mouse button gives it a width, which is written into the text: `![name|300](address)`, `![[picture.png|300]]`.
- *Keep it as an attachment* in the same menu stores a picture of the web in the vault, and the text shows that one from then on.
- `Ctrl+V` pastes a part of a web page or of a document as markdown, with its headings, lists, links, tables and pictures. `Ctrl+Shift+V` pastes the plain text.
- Cells of a spreadsheet are pasted as a table. *Format, Table* makes one of CSV on the clipboard or of a CSV file.
- A note can have an icon and a colour in the tree: *Note, Icon and colour*.
- Two notes can be shown side by side: *Open beside the note that is shown* in the tree, or `Ctrl+Shift+B` for the note that is shown.
- `Ctrl+J` lists the notes that were opened last.
- *Search, Check the vault* checks the database and finds attachments whose files are missing or were changed.
- Tree MD is under the MIT licence.

## 0.2.0 (2026-12-24)

The database gets format 5; a copy of it as it was is made first.

- Notes can be encrypted with a password (`Ctrl+Shift+X`): their text and their earlier states, not their titles, tags and attachments.
  A forgotten password can be replaced; what it has encrypted stays so until it comes back to mind.
- Blocks of code can be run (*Run* in the preview, or `F5`), with a terminal below the note for their output and input. *Settings, Code* has the compilers and interpreters.
- The search takes conditions: properties (`status:done`), times (`changed:7d`), trees and more, and `-` turns one round. A search can be kept under a name.
- Code blocks in the preview have syntax colours, for about thirty languages.
- `Tab` goes from cell to cell in a table and writes its columns below each other; *Format, Table* adds, moves and removes rows and columns. Columns are aligned in the preview as the table says.
- Words that are spelled wrong are underlined, in Czech and English at once; the right mouse button shows what could be meant. More dictionaries can be added.
- The text has a menu for cutting, copying and pasting under the right mouse button.
- *Tasks, Calendar* (`Ctrl+Shift+C`) shows a month with the daily notes, deadlines and reminders. The note of any day can be made there.
- *Quick note* (`Ctrl+Shift+A`) puts an idea into the note "Inbox". `tree-md --capture` does it from outside, in a small window or with a text, also while Tree MD is open.
- When a reminder comes or a task gets overdue while the window is not in front, the system shows a message.
- The database is copied by itself once a day, and the last ten copies are kept; see *Settings, Backups*.
- *Search, Replace in many notes* shows what would change before it changes the notes that you choose.
- The title of the window is right on Linux when it has letters with accents.
- *Search, Graph of notes* (`Ctrl+Shift+W`) draws the notes and the links between them.
- *Help, Look for a new version* asks GitHub; the settings can switch it on for once a day.
- There is a package for Debian and Ubuntu and an installer for Windows.
- *Search, Check links and attachments* lists links to nowhere, notes without links and attachments that no text shows.

## 0.1.1 (2026-12-24)

- Tree MD runs on Windows, too.
- *File, Back up the database* writes a copy of the database to a folder of your choice.
- Text can be selected and copied in the preview, and a block of code has a button that copies it.
- All reminders are listed in the panel *Tasks*, below the tasks.

## 0.1.0 (2026-12-24)

The first release. The database has format 4.

- Notes in trees, with tabs, a path that can be clicked, favourites, tags, properties, attachments, protection and a trash.
- Markdown as source, with a preview at its side, or as preview; contents, templates and a note for every day.
- Links between notes with suggestions, and a search in all texts.
- A history of every note.
- Tasks with deadlines, and reminders of notes.
- Export as web pages and as markdown files.
- Corrections and own instructions with Claude, with a key of the Claude API.
- Light and dark look, sizes of the letters and of the interface.

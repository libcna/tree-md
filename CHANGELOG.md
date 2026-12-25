# Changes

## 0.5.1 (not released yet)

**The database gets a new format (7).** It is changed by itself when the vault is opened for the first time, and a copy of the vault as it was is written beside it before
(`tree-md.sqlite3.v6.bak`). All notes stay as they are. Versions before 0.5.1 cannot open the vault afterwards, but they can open the copy.
`tree-md --serve` upgrades no vault: open it in the window once before.

- **Tree MD in a browser does not write over what others change, and does not lose what you write:**
  - When you change the title and somebody else the text, both stay. Before, the text that the page had read earlier was written back.
  - If you close the question which of two texts shall stay, the note stays open with your text, also when you were about to go to another note or back.
  - If the note is moved to the trash, removed, protected or encrypted elsewhere while you write, its tab stays. You can restore the note, copy your text or drop it.
  - If Tree MD does not answer, storing is tried again by itself. If the token is not valid any more, you can copy what was not stored.
  - If you go to another note while the server is still busy with this one, its answer does not come into the other one: no text, no alias, no file, nothing pasted.
  - What you type while a tab is being closed, or while another note is being opened, is stored, too.
  - A tag, an alias or a property that is half typed stays when the note changes elsewhere.
  - A tag, an alias or a property that the server did not take is kept: it stands above the note, is tried again, and goes only if you drop it, also when its tab is closed or shows another note.
    What you wrote after it counts: an older value never takes the place of a newer one, also when you write the one of before again. What you drop is not sent once more.
  - Ctrl+S stores also the property in whose field the caret is, and *Saved* is not said before. What is written in the details while another note is being opened is stored, too.
  - When a property was changed, renamed or removed elsewhere while you change it, you are asked which one counts, and the field shows it then.
  - A note that was removed elsewhere and is made anew never gets the text of another note that was opened meanwhile.
  - A property cannot get the name of another one of the note, whose value would be gone.
  - *Keep it there* keeps a wanted note in the list also when its last link goes.
- **A title or a property that you are typing in the window** is not lost when a program changes the same note by REST: the program has to wait until you are done.
  A tag, an alias or a property that is half typed, and the place of the caret in it, also stays when anything else changes in the vault.
- **A new text by Claude in a block of code**: only the language is told, if it is a known one. Before, everything behind the fence was sent, also when Claude was
  not to read the note. The dialog says what is sent.
- REST:
  - A title and the title of before as an alias can be set in one request.
  - The revision of a note (`ETag`) changes with *favourite*, too.
  - The `id` of a wanted note and of a kept search is a UUID now, as that of a note, and never comes to mean another one. A program that treated it as a number has to be changed.
  - `POST /wanted/{id}/keep` is new.
  - Two properties whose names differ only in blanks around them are refused; before, one of them was lost.
  - A note of a template that is refused leaves no copied files behind.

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

#include "treemd/core/Help.hpp"

// The text of the help, note by note. Links between the notes are written by title; no two notes have the same one. A table
// must have no link in it, because the "|" that writeHelp() puts there would end the cell.
namespace treemd::core
{
    const std::vector<HelpPage>& helpPages()
    {
        static const std::vector<HelpPage> pages{

{0, "Start here", "🌳", R"md(# Welcome to Tree MD

Tree MD keeps **markdown notes in trees**. This tree is its manual. You can read it, search it and change it like your own notes; *Help, Make the help tree* writes it anew.

- New here? Read [[The window]] and [[Your first notes]].
- Want to be quick? See [[All keys]].
- Looking for something? Press `Ctrl+Shift+F` and type a word, with `tree:"Tree MD"` in front if you want only this manual.

## What is in here

1. [[Trees and notes]]: where notes live and how to move them
2. [[Writing]]: markdown, pictures, tables, templates
3. [[Links between notes]]: links, aliases, wanted notes, the graph
4. [[Finding things]]: search, tags, properties
5. [[Tasks and time]]: tasks, reminders, the calendar, daily notes
6. [[Sheets]]: small spreadsheets with formulas and charts
7. [[Running code]]: programs in your notes
8. [[Keeping notes safe]]: protection, encryption, history, backups
9. [[Claude]]: help with writing, if you want it
10. [[Taking notes out]]: web pages and markdown files
11. [[Behind the window]]: the internal API and the command line
12. [[Vaults and settings]]: where everything is kept
)md"},

{1, "The window", "🪟", R"md(# The window

**At the left** are seven parts, as tabs or in one of them:

- *Notes*: the notes of one tree. The box above them chooses the tree. See [[Trees and notes]].
- *Search*: all texts. See [[Search all notes]].
- *★*: your favourites. See [[Favourites and recent notes]].
- *Tags*, *Tasks* and *Wanted*. See [[Tags]], [[Tasks]] and [[Wanted notes]].

**In the middle** is the note: its title, the tool bar, the source and the preview. Notes open in tabs. See [[Tabs and the path]].

**At the right** are the details: contents, tasks, tags, aliases, properties, sources, attachments and the notes that link here. `F4` hides or shows them.

**At the top** stands the path of the note. When something is overdue, or a reminder comes, you see it there, too.

**At the bottom** the status line tells what has just happened, whether the note is saved, and how long it is.

The lines between the parts can be dragged. `F6` jumps between the tree and the text, and `F11` fills the screen.
)md"},

{1, "Your first notes", "🌱", R"md(# Your first notes

1. Choose a tree in the box at the left, or make one: *New tree…* in the same box.
2. Press `Ctrl+N`. A note appears, and you can type its title at once.
3. Press `Enter` or click into the text, and write. You do not have to save: Tree MD does that by itself.
4. `Ctrl+Shift+N` makes a note **below** the one that is shown. So a tree grows.
5. Type `[[` in the text and choose another note. Now the two know each other. See [[Write a link]].

A small example of a tree:

```
Garden
├── Vegetables
│   ├── Tomatoes
│   └── Garlic
└── Tools
```

Do not think too long about the right place. Notes can be moved at any time, and links to them stay right. See [[Moving notes]].

For an idea that has no place yet there is the [[Inbox]].
)md"},

{1, "All keys", "⌨️", R"md(# All keys

`F1` shows them at any time.

## Going somewhere

| Keys | What they do |
|---|---|
| `Ctrl+P` | open a note by its title |
| `Ctrl+J` | the notes that were opened last |
| `Ctrl+Shift+F`, `Shift+F3` | search all notes, put a search together from conditions |
| `Ctrl+F` | find in this note, or in this sheet |
| `Ctrl+Shift+O` | go to a heading |
| `Alt+Left`, `Alt+Right` | back, forward |
| `Ctrl+Tab`, `Alt+1` to `Alt+9` | the next tab, a tab by its number |
| `Ctrl+W` | close the tab |
| `F6` | tree or text |

## Notes

| Keys | What they do |
|---|---|
| `Ctrl+N`, `Ctrl+Shift+N` | new note behind this one, below it |
| `Ctrl+Shift+D`, `Ctrl+Shift+U` | the note of today, a note from a template |
| `Ctrl+Shift+A` | quick note for the Inbox |
| `F2`, `F7`, `Delete` | rename, move elsewhere, into the trash (in the tree) |
| `Shift+F2` | duplicate the note |
| `Alt+Up`, `Alt+Down` | move the note among its siblings |
| `Ctrl+D`, `Ctrl+Shift+L` | favourite, copy a link |
| `Ctrl+Shift+H` | history |
| `Ctrl+Shift+P`, `Ctrl+Shift+X` | protect, encrypt |
| `Ctrl+Shift+E`, `Ctrl+Shift+K` | export as web pages, as markdown |

## Writing

| Keys | What they do |
|---|---|
| `Ctrl+B`, `Ctrl+I`, `Ctrl+Shift+S`, `Ctrl+M` | bold, italic, strikethrough, code |
| `Ctrl+H`, `Ctrl+1` to `Ctrl+6`, `Ctrl+0` | next level of heading, a level, none |
| `Ctrl+U`, `Ctrl+O`, `Ctrl+T`, `Ctrl+Shift+Q` | bullets, numbers, check boxes, quotation |
| `Ctrl+K`, `Ctrl+L`, `Ctrl+Shift+I` | link to an address, to a note, attachment |
| `Ctrl+Shift+M`, `Ctrl+Shift+T`, `Ctrl+Shift+R` | code block, table, line |
| `Tab`, `Shift+Tab` | move lines right and left; in a table, go from cell to cell |
| `Ctrl+Enter` | in a table: a row below |
| `Ctrl+Z`, `Ctrl+Y` | undo, redo |
| `Ctrl+Shift+V` | paste the plain text |
| `F5` | run the block of code |
| `Shift+F7` | the next spelling mistake |

## Sheets

| Keys | What they do |
|---|---|
| `Shift+F4` | the sheets of this tree |
| `Enter`, `Tab`, with `Shift` back | take the cell over and go on |
| `F2`, `Esc` | change what is in the cell, leave it as it was |
| `Alt+Enter`, `Ctrl+Enter` | a new line in the cell |
| `Ctrl` and an arrow, `Ctrl+Home`, `Ctrl+End` | to the end of what is written, to the first cell, to the last |
| `Ctrl+D` | fill the first selected row down |
| `Alt+Down` | the list of allowed values; in the heading, filter and order |
| `Ctrl+F` | find in this sheet |
| `Ctrl+Page Up`, `Ctrl+Page Down` | the sheet before, the next one |

## Time and the rest

| Keys | What they do |
|---|---|
| `Ctrl+F9`, `F9` | new task, show the tasks |
| `Ctrl+Shift+Y` | remind me of this note |
| `Ctrl+Shift+C` | calendar |
| `Ctrl+Shift+W` | graph of notes |
| `Ctrl+Shift+B` | the note at the other side |
| `Ctrl+E`, `F4` | source, split, preview; details |
| `Ctrl+G`, `Ctrl+Shift+G`, `Ctrl+Shift+J` | Claude: new text, correct, own instruction |
| `F12` | Claude: ask about your notes, or for changes of them |
| `Shift+F9` | all sources |
| `Ctrl++`, `Ctrl+-` | larger, smaller letters |
| `F8`, `F11` | light or dark, full screen |
| `Ctrl+,` | settings |
)md"},

{0, "Trees and notes", "🌲", R"md(# Trees and notes

A **vault** has any number of trees, and each tree has notes. A note belongs to exactly one tree and stands either at its top or below another note of the same tree. There is no limit to the depth.

The box above the notes chooses the tree. The same box makes, renames, orders and deletes trees.

> Deleting a tree removes all its notes, their files and its [[Sheets]] **for good**, also those in the trash. Tree MD asks before.

- [[Making and renaming notes]]
- [[Moving notes]]
- [[Icons and colours]]
- [[Tabs and the path]]
- [[Two notes side by side]]
- [[Favourites and recent notes]]
- [[The trash]]
)md"},

{1, "Making and renaming notes", "📝", R"md(# Making and renaming notes

- `Ctrl+N` makes a note behind the one that is selected, `Ctrl+Shift+N` one below it. The buttons **+** and **+↳** above the tree do the same.
- `Ctrl+Shift+U` makes one from a template. See [[Templates]].
- Click a link to a note that does not exist, and Tree MD offers to make it. See [[Wanted notes]].

To **rename** a note, click its title or press `F2`. Links to it in other notes follow the new title.

*Note, Duplicate…* or `Shift+F2` makes a **copy** with the same text right behind the note and asks for its title. The files that the text shows or links to come along, and if you want also the tags, properties and sources. Other names, tasks, reminders, the history and the notes below stay with the first note only.

Several notes may have the same title; the line at the bottom tells it when you write one that is there already. When a link could mean more than one of them, Tree MD asks.
)md"},

{1, "Moving notes", "↔️", R"md(# Moving notes

A note takes everything below it along.

- **Drag** it in the tree: onto another note to put it below that one, or between two notes.
- `Alt+Up` and `Alt+Down` change its place among its siblings.
- `Alt+Right` in the tree puts it below the note before it, `Alt+Left` one level up. The buttons **▲ ▼ ◀ ▶** below the tree do the same.
- `F7`, *Move to…*, finds any place, also in **another tree**.

Links stay right, and so do attachments and the history.

## Taking it back

`Ctrl+Z` in the tree takes the last move back, `Ctrl+Y` does it again; the menu *Note* has both and tells what they mean. Notes that you have put into the trash come back in the same way. Tree MD remembers the last hundred steps until you close it.

What was changed in another way since is left alone, and Tree MD tells you: a note that a program has moved again stays where it is, and a new note below a deleted one does not go into the trash with it when you press `Ctrl+Y`.

## Several notes at once

- `Shift` and a click selects all notes up to that one, and so does `Shift` with the arrows.
- `Ctrl+Shift` and a click selects one more note, or one less. `Ctrl+A` selects all that the tree shows.
- `Esc` or a click on one note ends it.

While several notes are selected, dragging, the keys and buttons above, `F7` and `Delete` are for all of them. The menu of the right button can also **add tags** to all, or **export** them together. What is below a selected note goes with it.
)md"},

{1, "Icons and colours", "🎨", R"md(# Icons and colours

*Note, Icon and colour…* gives a note an emoji and a colour in the tree, as the notes of this manual have.

Both are ordinary properties, so you can write them yourself in the details at the right:

| Key | Value |
|---|---|
| `icon` | an emoji |
| `color` | a name such as `red`, or `#3b82e6` |

A template can have them, too: every note that is made of it looks alike. See [[Templates]] and [[Properties]].
)md"},

{1, "Tabs and the path", "🗂️", R"md(# Tabs and the path

A click on a note shows it in the tab that is open. `Ctrl` and a click, or the middle button, opens a **new tab**.

- Each tab has its own history: `Alt+Left` and `Alt+Right`, or **◀ ▶** at the top, go back and forward.
- `Ctrl+Tab` goes to the next tab, `Alt+1` to `Alt+9` to one by its number, `Ctrl+W` closes one.
- The open tabs are there again at the next start.

The **path** at the top shows where the note is: the tree, then all notes above it. Click any part to go there.
)md"},

{1, "Two notes side by side", "📖", R"md(# Two notes side by side

`Ctrl+Shift+B` moves the note to the other side of the window. Now you can read one note and write in another.

*Open beside the note that is shown* in the menu of the tree does it for a note there.

- Each side has its own tabs. The side that you have clicked last has a coloured line; notes are opened there.
- A note is open at one side only.
- The details are hidden meanwhile. `F4` shows them.

When the last tab of a side is closed, the side goes away.
)md"},

{1, "Favourites and recent notes", "⭐", R"md(# Favourites and recent notes

- The star beside the title, or `Ctrl+D`, puts a note among your **favourites**. They are in the panel *★* at the left.
- `Ctrl+J` lists the notes that were opened **last**. The one before is chosen already, so `Ctrl+J`, `Enter` jumps between two notes.
- `Ctrl+P` opens any note by a part of its title or by one of its other names. See [[Aliases]].
)md"},

{1, "The trash", "🗑️", R"md(# The trash

*Delete* puts a note, with all notes below it, into the trash. *File, Trash…* shows what is there.

- **Restore** takes a note back to where it was. If the note above it is gone, it comes back at the top of its tree.
- **Delete for good** and **Empty the trash** remove notes with their files. This cannot be undone.

A protected note cannot be thrown away, and neither can a note that has one below it. See [[Protected notes]].
)md"},

{0, "Writing", "✍️", R"md(# Writing

Notes are written in **markdown**: plain text with a few signs that say what is a heading, a list or a link. The tool bar and the menu *Format* write the signs for you.

- [[Source, split and preview]]
- [[Markdown in short]]
- [[Pictures and attachments]]
- [[Pasting from elsewhere]]
- [[Spelling]]
- [[Templates]]
- [[Contents and headings]]

Notes are saved by themselves a moment after you stop typing. `Ctrl+S` does it at once. What you wrote earlier can be brought back: see [[History]].
)md"},

{1, "Source, split and preview", "👁️", R"md(# Source, split and preview

`Ctrl+E` goes through the three, and the buttons beside the title choose one:

- **Source**: only the text
- **Split**: the text and what it looks like. Both scroll together
- **Preview**: only what it looks like

In the preview you can

- click links and **check boxes**,
- select and copy text,
- copy or run a block of code: the buttons come with the mouse,
- click a picture to see it over the whole window.
)md"},

{1, "Markdown in short", "🔤", R"md(# Markdown in short

| You write | You get |
|---|---|
| `**bold**` | **bold** |
| `*italic*` | *italic* |
| `~~struck~~` | ~~struck~~ |
| `` `code` `` | `code` |
| `# Heading` | a heading, up to `######` |
| `- item` | a list |
| `1. item` | a numbered list |
| `- [ ] item` | a check box |
| `> text` | a quotation |
| `[text](https://…)` | a link to an address |
| `[[Note]]` | a link to a note |
| `---` | a line |

An empty line begins a new paragraph. Two blanks at the end of a line, or a `\`, break the line.

To show a sign itself, put a `\` before it: `\*` is \*.

More about [[Lists and check boxes]], [[Tables]], [[Code blocks]] and [[HTML in notes]].
)md"},

{2, "Lists and check boxes", "☑️", R"md(# Lists and check boxes

```
- fruit
    - apples
    - pears
- bread

1. first
2. second

- [x] done
- [ ] still to do
```

- fruit
    - apples
    - pears
- bread

1. first
2. second

- [x] done
- [ ] still to do

`Enter` at the end of an item begins the next one, and `Tab` and `Shift+Tab` change the level.

Check boxes can be clicked in the preview: try it here. For things with a deadline there are real [[Tasks]].
)md"},

{2, "Tables", "▦", R"md(# Tables

```
| Plant  | Sow   | Plants |
|--------|:-----:|-------:|
| Tomato | March |     12 |
| Garlic | Oct   |     40 |
```

| Plant  | Sow   | Plants |
|--------|:-----:|-------:|
| Tomato | March |     12 |
| Garlic | Oct   |     40 |

The colons in the second line align a column: left, in the middle or right.

- `Ctrl+Shift+T` writes a new table.
- `Tab` goes to the next cell and puts the columns below each other. At the last cell it adds a row.
- `Ctrl+Enter` adds a row below.
- *Format, Table* adds, moves and removes rows and columns, and makes a table of **CSV** on the clipboard or in a file.
- Cells that were copied in a spreadsheet are pasted as a table.

A `|` in a cell is written `\|`.
)md"},

{2, "Code blocks", "💻", R"md(# Code blocks

Three backticks before and behind, with the name of the language:

````
```python
for i in range(3):
    print("Hello", i)
```
````

```python
for i in range(3):
    print("Hello", i)
```

About thirty languages have colours. Such a block can also be **run**: see [[Running code]].

`Ctrl+M` marks a few words in a line as `code`, `Ctrl+Shift+M` makes a block.
)md"},

{2, "HTML in notes", "🏷️", R"md(# HTML in notes

The common tags of HTML work, too, when markdown has nothing for it: `<b>`, `<i>`, `<br>`, `<a>`, `<img>`, headings, lists and tables.

Tags that Tree MD does not know are shown as they are. Scripts are never run.
)md"},

{1, "Pictures and attachments", "🖼️", R"md(# Pictures and attachments

Drop files on the text or on *Attachments* at the right, press *Attach…*, or paste a picture with `Ctrl+V`. The files are **copied** into the vault, where they stay ordinary files. *Insert* writes one into the text.

| You write | You get |
|---|---|
| `![[picture.png]]` | a picture among the attachments |
| `![[picture.png\|300]]` | the same, 300 points wide |
| `![name](https://…/p.png)` | a picture on the web |
| `![[report.pdf]]` | a link that opens the file |

- A click on a picture in the preview shows it large.
- The right mouse button gives it a width, or keeps a picture of the web as an attachment.
- Shown are PNG, JPEG, GIF, BMP, WebP and SVG.

Pictures on the web are loaded when you look at the note, so their servers see your address. *Settings, Appearance* can switch that off.
)md"},

{1, "Pasting from elsewhere", "📋", R"md(# Pasting from elsewhere

`Ctrl+V` understands what was copied:

- a part of a **web page** or a document becomes markdown, with headings, lists, links, tables and pictures,
- cells of a **spreadsheet** become a table,
- a **picture** becomes an attachment and is shown in the text,
- **files** from the file manager become attachments.

`Ctrl+Shift+V` pastes the plain text only.
)md"},

{1, "Spelling", "🔎", R"md(# Spelling

Words that are spelled wrong are underlined. The right mouse button suggests what could be meant, or adds the word to your own ones. `Shift+F7` goes to the next one.

Czech and English come with Tree MD and are checked at once, so a note may have both. *Settings, Spelling* chooses the languages.

Other dictionaries of **Hunspell** (a file `.dic` and one `.aff`) can be put into

- `~/.config/tree-md/dictionaries` on Linux,
- `%APPDATA%\tree-md\dictionaries` on Windows.
)md"},

{1, "Templates", "🧩", R"md(# Templates

Any note with the tag `template` is a template. `Ctrl+Shift+U` makes a new note of it, with its text, tags, properties and attachments.

These are filled in:

| You write | You get |
|---|---|
| `{{title}}` | the title of the new note |
| `{{date}}` | the day, as 2026-12-24 |
| `{{time}}` | the time |
| `{{weekday}}` | the day of the week |
| `{{cursor}}` | nothing, but you go on writing there |

An example for a meeting:

```
# {{title}}

**Date:** {{date}}, {{weekday}}

## Who was there

{{cursor}}

## What we decided
```

A template with the title *Daily note* is used for [[Daily notes]].
)md"},

{1, "Contents and headings", "🧭", R"md(# Contents and headings

The headings of a note are listed at the top of its details at the right. A click goes to one, and so does `Ctrl+Shift+O` with a part of its name.

`Ctrl+1` to `Ctrl+6` make the line a heading of that level, `Ctrl+H` goes to the next level, and `Ctrl+0` takes it away.

Each level has a colour of its own, for the light and for the dark look: *Settings, Appearance*.
)md"},

{0, "Links between notes", "🔗", R"md(# Links between notes

A tree gives every note one place. Links connect notes across all trees.

- [[Write a link]]
- [[A note inside of another]]
- [[Links in both directions]]
- [[Aliases]]: other names of a note
- [[Wanted notes]]: notes that you still want to write
- [[The graph]]: all of it as a picture
- [[Checking links]]
)md"},

{1, "Write a link", "✒️", R"md(# Write a link

Type `[[` and a part of the title. Tree MD suggests notes; `Enter` takes the chosen one. `Ctrl+L` lets you choose from a list, too.

| You write | It leads to |
|---|---|
| `[[Tomatoes]]` | the note with this title or alias |
| `[[Tomatoes\|the red ones]]` | the same, with another text |
| `[[Tomatoes#Watering]]` | the heading *Watering* of this note |
| `[[#Watering]]` | a heading of the same note |
| `[[0b9f6c1e-5a52-…]]` | the note with this identifier |
| `[[[[a[0]]]]]` | the note *a[0]* |

- After `#` Tree MD suggests the headings of the note. A heading that gets another text is not followed by its links; *Search, Check links and attachments…* finds those that lead nowhere then.
- A title may have a `#` itself, such as *C#*. If a note has the whole name, the link leads to it, and not to a heading.
- Four brackets make a **raw link**: all between them is the name of a note, also signs such as `[`, `]` and `|`. Nothing else can stand in it, neither a heading nor another text. *Copy link* writes one where it is needed.
- If several notes have the title, Tree MD asks which one you mean. The note in which the link stands is not counted.
- If no note has it, the link has another colour, and a click offers to make the note.
- *Copy link* (`Ctrl+Shift+L`) copies a link to the note that is shown. It uses the **identifier** when the title is not unique. The identifier never changes.

When a note gets another title, links to it are changed in all other notes, but not in protected ones.

In the preview, a click with the right button on a link offers to open the note **in a new tab**. `Ctrl` and a click does the same.
)md"},

{1, "A note inside of another", "🪆", R"md(# A note inside of another

With a `!` before the brackets, the text of the other note is shown in the preview, in the place of the link:

| You write | You get |
|---|---|
| `![[Tomatoes]]` | the whole text of the note |
| `![[Tomatoes#Watering]]` | what stands below the heading *Watering*, up to the next one of its level |
| `![[#Watering]]` | the same from this note |
| `![[Tomatoes\|the red ones]]` | the whole text, with another title above it |

There is still only **one text**: what you change in the other note is changed here, too. The title above it leads to that note. Its pictures, links and tables of notes are those of the other note. Its boxes can only be ticked there.

- After `![[` Tree MD suggests the attachments of the note and other notes. If an attachment has the name, it is shown; see [[Pictures and attachments]].
- In the cell of a table or in a heading, there is no room for a text, so it is a link.
- The text of an encrypted note is not shown. A note does not show itself, and notes are shown in each other up to five levels deep.
- It counts as a link: the other note tells where it is shown, and a new title is followed.
- Exported web pages show the text, too, if the other note is exported with them. In markdown files it is a link.
)md"},

{1, "Links in both directions", "🔁", R"md(# Links in both directions

*Linked from* in the details at the right lists the notes that have a link to this one. This page, for example, is linked from [[Links between notes]]. *Linked to* below it lists the notes that this one has a link to, in the order of the text.

**Unlinked mentions** and **Similar notes** are below that. A click on the heading opens them:

- *Unlinked mentions* are places where a text has the title or an alias of a note but no link to it: names of other notes in this one, and the name of this one in others. **Link** makes a link of the words, and the text before is kept in the history. Case and diacritics do not count, but other forms of a word are not found; an alias helps there. A single ordinary word that many notes have is not looked for.
- *Similar notes* have the same seldom words or tags as this one and are not linked with it yet. The tooltip tells what both have.

Both look only at notes of the same tree, not at the texts of encrypted notes, and nothing leaves your computer.

So a note can be a meeting point: write `[[Peter]]` wherever you mention him, and the note *Peter* shows all these places by itself.
)md"},

{1, "Aliases", "🎭", R"md(# Aliases

A note can have other names: a nickname, a short form, a word in another language. Add them below *Aliases* in the details at the right.

- `[[another name]]` leads to the note.
- `Ctrl+P` and the suggestions after `[[` find it by them.

An alias takes no link away from a note that has the same title: if both are called so, a click asks which one is meant. When you give a note a title that another one has as an alias, Tree MD tells you and offers to remove that alias.

When a note gets another title, its aliases stay as they are. It can be handy to keep the old title as an alias.
)md"},

{1, "Wanted notes", "🌠", R"md(# Wanted notes

The panel *Wanted* lists names of notes that you still want to write, for each tree.

A name comes there

- when you write a **link** to a note that is not there,
- when you **add** it in the panel.

*Create the note* makes it and takes the name off the list. A name that came by a link goes by itself when the last such link is gone.

You can also want a note whose name another one has already, as its title or as one of its [[Aliases]]: Tree MD tells you and asks. Links to an alias lead to the note that has it until the new note is made. Then Tree MD asks whether the other note loses the alias, also one in another tree. If it does, the links lead to the new note; if both have the name, a click may ask which one is meant.

The list can be ordered by name or by the time.
)md"},

{1, "The graph", "🕸️", R"md(# The graph

`Ctrl+Shift+W` draws the notes as circles and the links as lines. Choose this tree, all trees, or what is **around** the note that is shown, or selected in the tree.

Beside *Around this note* stands the title of the note in the middle; a click on it chooses another one.

*Depth* tells how far **around** goes: 1 is the note with those that are linked with it, 2 also those that are linked with these, and so on.

*Parents and children* draws the tree itself, too, and its lines are steps from note to note as links are. The notes at the top hang on a point called *Root*. Tree MD remembers these choices for the next time.

- Drag to move the picture, turn the wheel to come nearer.
- A click on a note opens it.

Up to 600 notes are drawn, those with the most links.
)md"},

{1, "Checking links", "🩺", R"md(# Checking links

*Search, Check links and attachments…* lists

- links that lead **nowhere**,
- notes **without** any link,
- attachments that no text shows.

A click goes to the note, so that you can put it right.
)md"},

{0, "Finding things", "🔍", R"md(# Finding things

- `Ctrl+P` opens a note by its title.
- `Ctrl+Shift+F` searches all texts: [[Search all notes]].
- `Ctrl+F` searches this note: [[Find and replace]].

Notes can also be sorted by what they are: [[Tags]] and [[Properties]]. [[Sources]] tell where something comes from.
)md"},

{1, "Search all notes", "🔦", R"md(# Search all notes

`Ctrl+Shift+F` opens the panel. The list follows every letter that you type.

- All words must occur, in the title or in the text.
- A word is found by its beginning: `tom` finds *Tomatoes*.
- Capitals and accents do not matter: `kun` finds *Kůň*.
- `"several words"` in quotes must follow each other.

Notes in the trash are not found, and neither are encrypted texts.

*Conditions…* in the panel, or `Shift+F3`, puts a search together without writing it: choose what a note has to fit, and see at once how many notes do. The same search stands there **as text**, too, and you can write in it; both follow each other.

Make it precise with [[Conditions of a search]], and keep a good one as one of your [[Kept searches]].
)md"},

{1, "Conditions of a search", "🎚️", R"md(# Conditions of a search

*Conditions…* in the panel (`Shift+F3`) lets you choose them. This is how they are written:

| You write | It keeps |
|---|---|
| `tag:garden`, `tag:"two words"` | notes with the tag |
| `status:done` | notes whose property *status* is *done* |
| `status:do*`, `status:*` | it begins so; it is there at all |
| `changed:7d` | changed in the last seven days (`d`, `w`, `m`, `y`) |
| `changed:today`, `created:2026-12` | in that time |
| `changed:>2026-12-01` | after that day (also `<`, `>=`, `<=`) |
| `tree:garden` | notes of trees whose name begins so |
| `source:hobbit` | notes with a source whose title or author has this in it |
| `title:tom`, `alias:tom` | with this in the title, or in another name |
| `year:>=2020` | a property compared, as numbers or as texts (also `<`, `>`, `<=`) |
| `parent:Garden` | notes directly below the note *Garden* |
| `below:Garden` | notes anywhere below it |
| `links-to:Garden` | notes with a link to it |
| `linked-from:Garden` | notes that it has a link to |
| `has:tags` | that have some; also `aliases`, `properties`, `sources`, `attachments`, `children`, `parent`, `links`, `backlinks` (links from other notes), `tasks` (open ones), `reminders` |
| `is:favourite`, `is:protected`, `is:encrypted` | such notes |

A minus turns a condition round: `-tag:old` keeps the notes without that tag.

They can be combined with words:

```
tomato tag:vegetable -status:done changed:1y
```

`OR` in capitals stands between two searches, and a note needs to fit only one of them: `tag:apple tree:garden OR tag:pear`.

If a property has the name of a condition, such as *title* or *parent*, write `property.title:value`.

The same conditions make [[Tables of notes]].
)md"},

{1, "Tables of notes", "🗂️", R"md(# Tables of notes

A note can show a table of the notes that fit a search. Write a block of code whose language is `notes`, or choose *Format, Table, Table of notes*:

````
```notes
parent:"Finding things" -title:kept
columns: title, linked-from
sort: title
```
````

In the preview it is this table:

```notes
parent:"Finding things" -title:kept
columns: title, linked-from
sort: title
```

It is always up to date. The titles are links.

## What stands in it

All lines but the three below are the search, with everything that [[Conditions of a search]] has. A note has to fit every line, so `OR` stands between parts of one line only: `tag:apple OR tag:pear` and below it `tree:garden`. `this` means the note in which the table stands: `below:this`, `links-to:this`, `tree:this`.

- `columns:` what is shown, separated by commas. Without it: `title, tags, changed`.
- `sort:` by which of them, with `desc` for the other way round: `sort: changed desc, title`. Notes without a value come last.
- `limit:` how many rows, 100 without it and 500 at most.

| Column | It shows |
|---|---|
| `title`, `tags`, `aliases`, `sources`, `attachments` | these of the note |
| `parent`, `path`, `tree` | where it is |
| `children` | the notes directly below it |
| `links`, `linked-from` | the notes that it has links to, and those with a link to it |
| `created`, `changed` | when |
| any other name | the property of that name; `property.title` if a column is called so |

`status as State` gives a column another heading.

## Examples

Open matters, the most urgent first:

````
```notes
status:* -status:done
columns: title, status as State, priority, parent
sort: priority desc
```
````

Notes that nobody has put in order yet: `-has:tags -has:parent`. Notes that no other one leads to: `-has:backlinks`.

## Good to know

- Names of notes in a table are no links: if you rename *Garden*, change `below:Garden`, too. `this` and the identifier of a note stay right.
- An export as a web site has the table as it is at that time, with the exported notes only. An export as markdown keeps the block as it is written.
)md"},

{1, "Kept searches", "📌", R"md(# Kept searches

*Keep…* in the panel *Search* gives the present search a name, and so does *Keep as* in the window of the conditions. When the field is empty, the kept ones are listed there, one click away. **✎** changes the conditions or the name of one, **✕** forgets it.

Some useful ones:

- `changed:7d` as *This week*
- `status:open` as *Open matters*
- `is:favourite tag:work` as *Work*
)md"},

{1, "Find and replace", "♻️", R"md(# Find and replace

`Ctrl+F` finds in the note that is shown. `Enter` goes to the next place, `Shift+Enter` to the one before, `Esc` closes the line. In the preview it finds in what is shown there; when the source stands beside it, both show the place. In a tab with [[Sheets]] it finds in the cells of the present sheet.

`Ctrl+R`, *Replace in many notes…*, changes a text in many notes at once. It shows every change first, and you choose which notes get it. Protected and encrypted notes are left alone.

The texts before are kept in the [[History]] of each note, unless you have switched it off.
)md"},

{1, "Tags", "🏷️", R"md(# Tags

A tag is a word that you put on a note, in the details at the right. A note may have many.

- The panel *Tags* at the left lists all tags with the number of their notes.
- `tag:name` in the search keeps the notes with it.
- The tag `template` is special: see [[Templates]].

Tags or trees? A note has only **one place** in a tree, but as many tags as you like. Use the tree for where something belongs, and tags for what is true of notes in many places, such as *idea* or *to read*.
)md"},

{1, "Properties", "🧾", R"md(# Properties

A property is a pair of a key and a value, such as `status: open` or `author: Čapek`. They are in the details at the right.

- `status:open` in the search finds the notes with it.
- The keys `icon` and `color` change how the tree shows the note: [[Icons and colours]].
- When notes are exported as markdown, tags and properties become YAML front matter.
)md"},

{1, "Sources", "📚", R"md(# Sources

A source tells where something in a note comes from: a book, an article, a page of the web, a video. A note can have one or more of them, each with the page, the chapter and a remark.

*Add a source…* is at the right of the note. Choose a source that is there already, or press *New source…*; then say on which page it is. A note may refer to several places of the same source.

`Shift+F9`, or *Note, Sources…*, lists all sources. Choose one, and the notes that refer to it stand beside it; a double click opens one. A source can be removed when no note refers to it any more, not even one in the trash.

- A source belongs to the whole vault: what you change in it holds for all notes.
- `source:hobbit` in the search finds the notes whose source has this in its title or author. See [[Conditions of a search]].
- The exports write the sources of each note, with a link to the address.
- The sources of a protected note stay as they are.
)md"},

{0, "Tasks and time", "⏰", R"md(# Tasks and time

- [[Tasks]]: things to do, with a deadline
- [[Reminders]]: a note comes back to mind
- [[Calendar]]: both, and your daily notes, in a month
- [[Daily notes]]: a note for every day
- [[Inbox]]: ideas in a hurry
)md"},

{1, "Tasks", "✅", R"md(# Tasks

`Ctrl+F9` makes a task. It belongs to a tree, or to one note of it. `F9` shows all of them in the panel *Tasks*, ordered by when they are due.

A task can have

- a **deadline**: when it is over, the task is told in red at the top of the window, with a sound,
- **ASAP**, for what cannot wait,
- a **group**, any word, to look at some of the tasks only,
- a **description**,
- a time at which it **comes again**: after a number of days, every week on a day such as Monday, or every month on a day such as the 1st. When you tick it, it gets its next deadline.

Day 31 of a month is always the last one, also in February. If a task of a week or a month has no deadline yet, it gets the next of its days.

The tasks of a note are also in its details at the right.

Small steps inside a text do not need a task: a list with check boxes will do. See [[Lists and check boxes]].
)md"},

{1, "Reminders", "🔔", R"md(# Reminders

`Ctrl+Shift+Y` brings the note back to mind after some days: a line above the notes shows it when the time has come.

- **Done** settles it.
- **Later** puts it off, from ten minutes to any number of days, or makes a task of it.

All reminders are listed in the panel *Tasks*, below the tasks.

While the window of Tree MD is behind others, the system shows a message about reminders and overdue tasks. *Settings, Appearance* can switch off the message and the sound.
)md"},

{1, "Calendar", "📅", R"md(# Calendar

`Ctrl+Shift+C` shows a month. Each day has its daily note (✎), the deadlines of tasks and the reminders.

- A click on a day shows what belongs to it. From there you go to the notes.
- A double click opens the note of that day, or makes it.
- Days on which a repeated task will come again are shown, too.
)md"},

{1, "Daily notes", "☀️", R"md(# Daily notes

`Ctrl+Shift+D` opens the note of today. The first time in a day it is made, below the note *Daily notes*, in a note for its month and one for its year: the note of 2026-12-24 is *Daily notes / 2026 / 12 / 2026-12-24*. The newest stands first everywhere.

If there is a template with the title *Daily note*, the new note is made of it. See [[Templates]].

Notes for other days, also in the future, are made in the [[Calendar]].

Up to version 0.7.1 all days stood right below *Daily notes*. They are moved to their months when the vault is opened; links to them stay as they are.
)md"},

{1, "Inbox", "📥", R"md(# Inbox

`Ctrl+Shift+A` asks for an idea and makes a note of it below the note *Inbox*, the newest first. You stay where you are and sort the ideas later.

It works from outside, too. Give a key in the settings of your desktop to one of these:

| Command | What it does |
|---|---|
| `tree-md --capture` | opens a small window for the idea |
| `tree-md --capture some words` | needs no window |
| `… \| tree-md --capture -` | takes what another program writes |

Tree MD may be open or not. If it is not, the idea waits for the next start.
)md"},

{0, "Sheets", "🧮", R"md(# Sheets

Every tree has its own **sheets**: tables for numbers, lists and small calculations, as one file of a spreadsheet for each tree. `Shift+F4`, *Sheets* in the menu, or **▦** at the tree opens them in a tab beside the notes.

- **New sheets** come with **+** at the bottom. They begin with ten rows and ten columns. A double click on a name renames a sheet, dragging moves it, and the right mouse button has the rest.
- **Rows and columns** are added at the end with the buttons above, one or ten at once. The menu of a cell inserts them in front of or behind the present one, and deletes the selected ones.
- **The first row is the heading.** It always stays in sight. *Fixed columns* keeps columns at the left in sight, too.
- **Writing**: type into a cell and press `Enter` or `Tab`. `F2` or a double click changes what is there; the line above the cells does, too. `Esc` leaves it as it was.
- **Several lines** in a cell: `Alt+Enter`, or `Ctrl+Enter`, begins a new one while you write. The row becomes higher, with up to eight lines in sight; `F2` shows all of them. A text of several lines that is pasted onto a cell goes into the cells below each other, and into one cell if that is being written.
- **Whole cells** can be bold (`Ctrl+B`), italic (`Ctrl+I`) or struck through (`Ctrl+Shift+S`). There are no other formats, and cells cannot be joined.
- `Ctrl+C`, `Ctrl+X` and `Ctrl+V` work with other spreadsheets, too. `Ctrl+D` fills the first selected row into those below.
- `Ctrl+F` finds what the cells of this sheet show, capitals and accents or not. `Enter` goes to the next cell, `Shift+Enter` to the one before, `Esc` closes the line. It tells if there is more in rows that a filter hides.
- `Ctrl+Z` and `Ctrl+Y` undo and redo everything, also a deleted sheet, as long as the tab is open.

More: [[Filters and order]], [[Allowed values]], [[Formulas]] and [[Charts]].

> Sheets are in the database of the vault, and so in every backup. They are **not encrypted**, *Search all notes* does not find what is in them, and web pages and markdown files are made without them. A deleted tree takes its sheets along; Tree MD says so before.

A sheet has at most 10 000 rows and 200 columns.
)md"},

{1, "Filters and order", "🔽", R"md(# Filters and order

The button at the right of each heading, or `Alt+Down` in the heading, shows the values of the column. Untick those whose rows you do not want to see. A coloured button tells that its column filters, and the sheet remembers it.

The same window sorts by the column. **Only what you see changes**: the rows keep their places and their numbers in the sheet, and *Show all rows*, or *As in the sheet*, brings the old order back. So the numbers at the left are not in a row while the sheet is sorted; they are coloured then.

While you write, the rows stay where they are. *Apply again* filters and sorts by what the cells are now.

Empty rows are always there, at the end. Numbers and days are sorted by their size, and stand in front of texts.

[[Formulas]] count hidden rows, too. [[Charts]] show only the rows that you see. [[Sheets]] tells the rest.
)md"},

{1, "Allowed values", "🚦", R"md(# Allowed values

*Allowed values…* in the tool bar chooses what may stand in a column of a sheet:

- **Integer**, **Decimal number**, **Date** and **Time**, also with bounds: at least 0, between two days
- **List**: only the values that you write there. The cells offer them with the small button at their right, or with `Alt+Down`.
- **Text length**: so many characters
- **Custom formula**: a formula that is TRUE for what is allowed. Write it for the row 2, such as `=B2>A2`; for the other rows it moves along.

You also choose whether cells may be empty. An empty cell counts as missing only if something else is in its row.

What does not fit is not taken: the line above the cells tells why, and you can put it right or press `Esc`. What was there before the rule stays and is marked red, with a corner. The heading may have any text.

See also [[Sheets]].
)md"},

{1, "Formulas", "🧠", R"md(# Formulas

A cell that begins with `=` is calculated: `=B2*1.21`. It is calculated anew as soon as a cell changes that it uses.

- **Cells**: `B2`, an area `B2:B10`, a whole column `B:B`, and `Sheet2.B2` in another sheet. A name with spaces stands between apostrophes: `'My costs'.B2`.
- **Copied formulas move along.** `$B$2` always stays the same cell, `$B2` the same column, `B$2` the same row.
- **Signs**: `+ - * / ^`, `%`, `&` puts texts together, and `= <> < > <= >=` compare.
- Numbers in formulas have a **point**, and **semicolons** stand between the arguments: `=ROUND(B2*1.5; 2)`. In a cell you may write `3,14` as well as `3.14`.
- Texts stand between quotation marks: `=IF(B2>100; "much"; "little")`.
- Days are numbers: `=B2-A2` tells how many days are between two of them, and `=A2+7` is a week later.

While you write a function, the line above the cells tells its arguments. If a formula has a mistake, it tells what is wrong.

## Functions

- **Sums and statistics**: `SUM`, `PRODUCT`, `SUMPRODUCT`, `AVERAGE`, `MEDIAN`, `MIN`, `MAX`, `LARGE`, `SMALL`, `RANK`, `COUNT`, `COUNTA`, `COUNTBLANK`, `STDEV`, `STDEVP`, `VAR`, `VARP`
- **With conditions**: `COUNTIF`, `COUNTIFS`, `SUMIF`, `SUMIFS`, `AVERAGEIF`, `AVERAGEIFS`
- **Numbers**: `ABS`, `SIGN`, `ROUND`, `ROUNDUP`, `ROUNDDOWN`, `TRUNC`, `INT`, `CEILING`, `FLOOR`, `MOD`, `POWER`, `SQRT`, `EXP`, `LN`, `LOG10`, `LOG`, `PI`, `SIN`, `COS`, `TAN`, `ASIN`, `ACOS`, `ATAN`, `RADIANS`, `DEGREES`
- **Decisions**: `IF`, `IFS`, `SWITCH`, `CHOOSE`, `IFERROR`, `IFNA`, `AND`, `OR`, `XOR`, `NOT`
- **Looking up**: `VLOOKUP`, `HLOOKUP`, `XLOOKUP`, `MATCH`, `INDEX`, `ROW`, `COLUMN`, `ROWS`, `COLUMNS`
- **Texts**: `LEN`, `LEFT`, `RIGHT`, `MID`, `UPPER`, `LOWER`, `PROPER`, `TRIM`, `CONCAT`, `CONCATENATE`, `TEXTJOIN`, `SUBSTITUTE`, `REPLACE`, `FIND`, `SEARCH`, `EXACT`, `REPT`, `VALUE`, `TEXT`
- **Days and times**: `TODAY`, `NOW`, `DATE`, `DATEVALUE`, `YEAR`, `MONTH`, `DAY`, `TIME`, `HOUR`, `MINUTE`, `SECOND`, `WEEKDAY`, `ISOWEEKNUM`, `EDATE`, `EOMONTH`, `DAYS`, `DATEDIF`, `NETWORKDAYS`
- **What a cell is**: `ISBLANK`, `ISNUMBER`, `ISTEXT`, `ISLOGICAL`, `ISERROR`, `ISNA`, `ISEVEN`, `ISODD`, `NA`

They mean what they mean in LibreOffice Calc.

## When something is wrong

| The cell shows | Why |
|---|---|
| `#DIV/0!` | something is divided by zero, or there is no average of nothing |
| `#VALUE!` | a text stands where a number should |
| `#REF!` | the cell, the column or the sheet was deleted |
| `#NAME?` | there is no function or sheet with this name |
| `#N/A` | what was looked for is not there |
| `#NUM!` | the number cannot be calculated |
| `#CYCLE!` | the cell uses itself, maybe through others |
| `#ERROR!` | the formula cannot be read |

`=IFERROR(A2/B2; 0)` takes something else instead of an error. See also [[Sheets]].
)md"},

{1, "Charts", "📊", R"md(# Charts

Select cells of a sheet with their names and numbers, and press *Chart…*. The window shows at once what the chart looks like.

- **Bars** compare, **Stacked bars** show parts and their sum, **Lines** and **Areas** show how something changes, a **Pie** shows parts of a whole, and **Points** show how two numbers go together.
- **Names** come from one column, for *Points* the numbers across. Each other column with numbers gets a colour of its own, up to eight.
- *Rows* leaves out what does not belong to it, such as a line with a sum.

The charts stand at the right of the cells and change with them. They show the rows that you see, in the same order: see [[Filters and order]]. *Charts* hides them and shows them again. The mouse over a bar or a point tells its number.

Bars show at most 200 rows, lines and points 1 000. A pie puts everything but its seven largest parts together. If something is left out, the chart says so.

See also [[Sheets]] and [[Formulas]].
)md"},

{0, "Running code", "▶️", R"md(# Running code

*Run* on a block of code in the preview, or `F5` in the source, runs it. A terminal opens below the note with the output, and with a field for what the program asks.

```python
name = input("What is your name? ")
print("Hello", name)
```

- *Stop* ends the program, also when it would run for ever.
- *End of input* tells it that nothing more will come, as `Ctrl+D` does.
- *Settings, Code* has the commands for each language: C++, C, Python, JavaScript, Java, Go, Rust, shell and others. You can change them and add your own.

The compilers and interpreters are not part of Tree MD; install those that you need.

> **Read code before you run it.** It runs with all your rights and is not locked in.
)md"},

{0, "Keeping notes safe", "🛡️", R"md(# Keeping notes safe

- [[Protected notes]] cannot be changed by accident.
- [[Encrypted notes]] can be read only with your password.
- [[History]] brings back what you wrote before.
- [[Backups]] help when the disk fails.
- [[Two computers]]: the same vault here and there, by way of GitHub.
- [[Checking the vault]] finds damage early.
)md"},

{1, "Protected notes", "🔒", R"md(# Protected notes

`Ctrl+Shift+P` protects a note: its title, text, tags, properties and files cannot be changed, it cannot be thrown away, and no note can be made directly below it. A lock stands beside it in the tree.

If there are notes below, Tree MD asks whether they are meant, too.

The same key takes the protection away.

> This keeps you from accidents. It is no secret: everybody can read a protected note. For that there are [[Encrypted notes]].
)md"},

{1, "Encrypted notes", "🔐", R"md(# Encrypted notes

`Ctrl+Shift+X` encrypts the text of a note and its earlier states. The first time you choose a password; it is for all encrypted notes of the vault.

The notes lock themselves when Tree MD ends, or when it was not used for ten minutes. *Note, Encryption* locks and unlocks them at once.

> **Nobody can bring the texts back if you forget the password.** It is stored nowhere.

*Not* encrypted are titles, tags, properties, aliases, tasks and attached files.

- The search does not find encrypted texts.
- Exports and other programs do not get them.
- Backups that were made before still have the text readable. Delete them yourself if they should not.

*Password forgotten…* in the same menu gives the vault a new password. Notes that are locked at that moment stay so, until the old password comes back to your mind.
)md"},

{1, "History", "🕰️", R"md(# History

`Ctrl+Shift+H` shows the earlier states of a note. What was removed since is red, what was added is green. *Restore this version* brings a state back; the present one is kept, too.

A state is kept every ten minutes while you write, and the last hundred of each note. *Settings, History* changes both. With 0 states the history is off: then nothing can be brought back, whatever is replaced.

Titles, texts, tags and properties have a history, and all four come back together. Aliases, sources and attachments do not. States that version 0.7.3 or an older one has kept have only the title and the text; when one of them comes back, the tags and properties stay as they are.
)md"},

{1, "Backups", "💾", R"md(# Backups

Once a day Tree MD copies the database into the folder `backups` of the vault, and keeps the last ten copies. *Settings, Backups* says how often, how many, and where. A folder on **another disk** also helps when a disk fails.

*File, Back up the database* makes a copy at once, next to the database. It stays until you delete it.

These copies have everything but the files of attachments.

*File, Back up the whole vault…* writes **one ZIP archive with the database and the files of all attachments** into a folder that you choose, and checks it. You can go on working with the vault afterwards; while it is written, a window shows how far it is.

*File, Restore a full backup…* makes a new vault of such an archive. Your present vault is not touched. The list of vaults at the start has a button for it, too.

**To go back to a copy of the database:**

1. Close Tree MD.
2. Move `tree-md.sqlite3` away, and `tree-md.sqlite3-wal` and `tree-md.sqlite3-shm` if they are there.
3. Put the copy in its place, with the name `tree-md.sqlite3`.
)md"},

{1, "Two computers", "🖥️", R"md(# Two computers

You can use one vault on several computers, **one after the other**. It goes from one to the other by way of a private repository on GitHub, always as a whole and encrypted.

**On the first computer**

1. Make a new, **private** repository at github.com/new. It is for this vault only.
2. Make a token at github.com/settings/personal-access-tokens/new: *Only select repositories* with this one, and *Contents: Read and write*.
3. *File, GitHub, Connection…* asks for both, and for a new password. Then send the vault.

**On the other computer** choose *From GitHub…* in the list of vaults at the start, and write the same address, token and password.

> **Nobody can read what is on GitHub if you forget the password.** Write it down in another place. As long as you have the vault on one computer, you can choose another one there: *Connection…, Another password…*

## Every day

- When you close Tree MD, it offers to send what you have changed.
- When you open the vault, it tells you if there is a newer version, and offers to fetch it.
- It also tells you if the other computer has changes that were not sent.

The words about GitHub in the line at the bottom say how things are; a click on them compares the vault with GitHub at once. *File, GitHub* has *Send to GitHub* and *Fetch from GitHub*.

## When both were changed

Tree MD never mixes two vaults and writes nothing over. It stops and asks which vault goes on. The other one is kept as a whole:

- the one of GitHub stays in *File, GitHub, Versions…*
- the one of this computer comes into the folder `backups` of the vault, with a name that begins with `not-sent-`. *File, Open another vault* opens it.

## Versions

The last 30 versions stay on GitHub. *Versions…* makes a vault of its own of any of them, so you can look into it and copy what you miss.

Before a version from GitHub takes the place of your vault, the vault is copied into `backups`. The last three of these copies stay.

This is no replacement for [[Backups]]: what you delete here is deleted there with the next version, too.
)md"},

{1, "Checking the vault", "🧪", R"md(# Checking the vault

*Search, Check the vault…* looks whether

- the database is sound,
- the search knows all notes,
- the file of every attachment is there and has its right size.

It changes nothing by itself.
)md"},

{0, "Claude", "✨", R"md(# Claude

Claude helps you with writing, answers questions about your notes and proposes changes to them. Until you choose one of the two ways to it, this part sleeps, and nothing is sent anywhere.

*Settings, Claude, Claude is asked by* has them:

- **The Claude API, with a key.** Put your key in there. Anthropic bills each request.
- **Claude Code on this computer.** Install Claude Code, start `claude` in a terminal once and sign in there. No key is needed. With a plan such as Pro or Max there is no bill for each request, but it takes from the limits of your plan. Claude Code gets no access to your files, only to the tools with which it reads the notes. It begins a little slower.

What it can do is the same:

- `Ctrl+G` writes a **new text** where the caret is, by your instruction.
- `Ctrl+Shift+G` **corrects** the text that you have selected.
- `Ctrl+Shift+J` does with the selected text what you write.

You see the result first and can edit it. Nothing changes before you press *Apply*. Below it stand the tokens that were used and what they cost, or that they came from your plan.

**What is sent:** only the selected text and your instruction. For a new text it is the instruction alone, and the language of the code if the caret is in a block of code, unless you tick *Let Claude read this note*.

The model and the effort can be chosen where you write the instruction. They hold until Tree MD ends; after the next start those of the settings are used again.

[[Asking about your notes]] is another thing that Claude can do.
)md"},

{1, "Asking about your notes", "💬", R"md(# Asking about your notes

`F12` asks Claude a question that your notes can answer: *What did I decide about the roof?* Claude searches the notes, reads those that matter and answers with links to them. A click on a link closes the dialog and opens the note; `F12` brings the conversation back, as long as the vault is open.

You can ask on: Claude knows what was said before. *New conversation* forgets it. A long conversation costs more with every question.

**What is sent:** what Claude finds and reads: titles, paths, tags, aliases, properties, sources, texts of notes, your tasks and reminders, and which note is open. *Only the tree* keeps all others from it. The text of an encrypted note is never sent, also while the notes are unlocked; its title and tags can be. What Claude looks up is only read.

## Pages of a PDF

*Add a PDF…* gives Claude pages of a PDF together with your next question. You choose which ones, such as `1-10, 15`; the others are not sent. Then ask about them, or have your notes enriched: *Suggestions, Pages of a PDF into the notes* writes such a question, which you can change. Claude looks which notes belong to the subjects of the pages and proposes changes; you agree to each one.

The pages are counted from the first one of the file. A conversation can have 100 of them; for the next chapter begin a *New conversation*, which is cheaper, too. A PDF that is encrypted has to be saved without its protection first.

## Changes that Claude proposes

Ask for changes, and Claude proposes them. It can propose

- tags and properties for a note, another title, or to remove aliases,
- changes to its text, such as links to other notes,
- to move a note, to split a long one, or to merge several,
- to put a note into the trash,
- a new note, such as an overview, or a new tree,
- another name for a tree, or for a tag in all notes that have it,
- tasks and reminders.

*Suggestions* has questions of this kind for the note that is open.

**Nothing changes by itself.** You see each proposal with its reason, look at what it would change, and press *Apply* or *Refuse*. With several, refuse those that you do not want and press *Apply all*. *Take it back* undoes one, as long as the note was not changed since. Text that was replaced is in the [[History]] of the note, too, while that is switched on. Protected and encrypted notes cannot be changed so.
)md"},

{0, "Taking notes out", "📤", R"md(# Taking notes out

The notes are yours. A note and all notes below it can be exported at any time.

**As web pages** (`Ctrl+Shift+E`): pages with the tree, the links, the tags and the pictures. They need no server and no scripts. Open `index.html`, or put the folder on a web server.

**As markdown files** (`Ctrl+Shift+K`): the folders are the tree, tags, aliases and properties become YAML front matter, and links lead to the files. Other programs for markdown can read them.

The text of an encrypted note is never exported; a remark stands in its place.
)md"},

{0, "Behind the window", "🔌", R"md(# Behind the window

- [[The internal API]] reads and changes notes by requests that you write.
- [[The command line]]
)md"},

{1, "The internal API", "🛰️", R"md(# The internal API

*File, Internal API…* opens a console for those who like it technical: it reads and changes trees, notes, tags, tasks and all the rest by requests in the manner of REST. They stay inside Tree MD. There is no server, and other programs cannot use it.

- **One request**: choose the method, write the address, its parameters and the body in JSON. *Examples* fills them in.
- **Several requests** are written as a text and done one after the other, up to the first that fails:

```http
### tree
POST /trees

{"name": "Recipes"}

### soup
POST /trees/{{tree.id}}/notes

{"title": "Soup"}
```

`###` begins a request and may give it a name, and `{{tree.id}}` is the `id` in the answer of the one named *tree*. `Ctrl+Enter` sends.

- Protected notes cannot be changed, and texts of encrypted notes are not shown.
- Notes can be put into the trash, but not removed for good. A text that is replaced is in the [[History]], unless you have switched it off; then it is lost, and the console says so.

All requests are described in `docs/internal-api.md`, which comes with Tree MD.
)md"},

{1, "The command line", "🖥️", R"md(# The command line

| Command | What it does |
|---|---|
| `tree-md` | asks which vault to open |
| `tree-md <directory>` | opens or makes the vault there |
| `tree-md --capture [words]` | an idea for the Inbox |
| `tree-md --version` | the version |

A vault can be open in one program at a time.
)md"},

{0, "Vaults and settings", "🗄️", R"md(# Vaults and settings

- [[Vaults]]: where the notes are
- [[Settings]]
- [[New versions]]
- [[Questions and answers]]
)md"},

{1, "Vaults", "📦", R"md(# Vaults

A vault is a folder with everything that belongs to your notes:

```
tree-md.sqlite3       the notes, in one SQLite database
attachments/          the files of the notes, as ordinary files
inbox/                ideas that wait for Tree MD
backups/              copies of the database
```

At the start Tree MD asks which vault to open. *File, Open another vault…* shows the same list, and *Show the folder of the vault* opens the folder.

You may have several vaults, for example for work and for home. To move one, close Tree MD and move the folder.

> A folder that a cloud service keeps in step is no good place for a vault that is open on two computers: the database could be damaged. Copies of it may well go there.
)md"},

{1, "Settings", "⚙️", R"md(# Settings

`Ctrl+,` opens them. They hold for all vaults.

- **Appearance**: dark look (`F8`), colours of headings, sizes of the letters and of the whole interface, sounds and messages, pictures of the web
- **Spelling**: the languages
- **History**: how often a state is kept, and how many
- **Backups**: how often, how many, where
- **Encryption**: after how many minutes the notes are locked
- **Code**: the commands that run code
- **Claude**: the key or Claude Code, the model, your own instructions
)md"},

{1, "New versions", "🚀", R"md(# New versions

*Help, Look for a new version…* asks GitHub for the newest one. *Settings, Appearance* can do it once a day. Nothing about you or your notes is sent.

Every version opens the vaults of the ones before. When the format of the database changes, a copy is put next to it first. An older version does not open an upgraded vault.

A newer package takes the place of the older one and never touches your notes.

After an update, *Help, Make the help tree* writes this manual anew.
)md"},

{1, "Questions and answers", "💡", R"md(# Questions and answers

**Do I have to save?** No. Notes are saved by themselves.

**I deleted a note.** It is in [[The trash]].

**I deleted a paragraph.** Press `Ctrl+Z`, or look into the [[History]].

**A note cannot be changed.** It has a lock, so it is protected: `Ctrl+Shift+P`. See [[Protected notes]].

**Does it work without the internet?** Yes. Only pictures of the web, Claude and the look for new versions need it.

**Can I open a vault on two computers at once?** No. One program at a time.

**May I change this manual?** Yes, it is yours. But *Help, Make the help tree* writes it anew, and then your changes in it are gone. Keep your own notes in another tree.
)md"},
        };
        return pages;
    }
}

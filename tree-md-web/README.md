# Tree MD in a browser

`tree-md-web` shows and changes the notes of a running [Tree MD](../README.md) in a browser. It looks like the window of the application as far as a
browser allows, and on small screens it has a look of its own. It is plain HTML, CSS and JavaScript: nothing has to be built or installed, and it loads
nothing from the internet, except the pictures of the web that your notes show.

## Starting it

1. In Tree MD: *File, Settings, REST*. Make a token that *Reads and changes*, copy it, and switch the server on. See [docs/rest-api.md](../docs/rest-api.md).
   Without a window it is `tree-md --serve <directory of the vault>`.
2. Open `index.html` of this directory in a browser. A web server is not needed, but any will do, such as `python3 -m http.server`.
3. Write the host (`127.0.0.1`), the port (`8737`) and the token, and press *Connect*.

The token is kept until the tab is closed, or longer if you tick *Remember the token on this device*. *File, Leave this vault* forgets it. With a token that
*Reads only*, everything can be read and nothing changed.

## What it can do

The tree of notes with dragging, tabs, two notes beside each other, source and preview that scroll together, the tool bar and the keys, tables, suggestions
after `[[`, pasting web pages and pictures, attachments, tags, aliases, properties, tasks, reminders, the calendar, the graph, search, favourites, wanted
notes, the history, the trash, templates, daily notes, the Inbox, and light and dark. Notes are saved by themselves. If a note is changed elsewhere while you
write in it, you are asked which text stays, and the other one is in the history.

**Small screens** (up to 760 pixels) show one thing at a time: a list that goes down into the tree level by level, a note to be read with *Edit* for writing, its details as a sheet
from below, and the bar at the bottom.

What only Tree MD itself can do: Claude, running code, reading encrypted notes, protecting notes, exports, replacing in many notes, spelling (the browser has its own), removing
for good, backups. Browsers keep `Ctrl+N`, `Ctrl+T` and `Ctrl+W` for themselves, so these are `Alt+N`, `Alt+T` and `Alt+W` here; `F1` shows all keys.

## From another device

Tree MD listens on its own computer only, and the connection is not encrypted. A phone therefore cannot connect directly. Do not open the port to a network;
a tunnel such as `ssh -L 8737:127.0.0.1:8737 <computer>` is a safe way, also from a phone with an app for SSH.

## The files

| File | What is in it |
|---|---|
| `js/api.js` | the requests |
| `js/app.js` | what is open, reading again after changes |
| `js/page.js`, `js/edit.js`, `js/preview.js` | a note: its fields, what the keys do to the text, the preview |
| `js/changes.js` | tags, aliases and properties on their way to the server; they do not belong to a tab |
| `js/panels.js`, `js/tasks.js`, `js/dialogs.js`, `js/graph.js` | the panels at the left and the dialogs |
| `js/commands.js` | menus, keys and what they do |
| `js/desktop.js`, `js/mobile.js` | the two looks |

`node --experimental-websocket tools/test_web.mjs` in the directory above goes through all of it in a Chromium, with a vault of its own.

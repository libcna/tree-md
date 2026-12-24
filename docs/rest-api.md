# The notes for other programs (REST)

Tree MD can let other programs on the same computer read and change the notes, by HTTP and JSON. This is off until you switch it on.
The same requests can be made in Tree MD itself without any server, see [Requests in the window](#requests-in-the-window).
[tree-md-web](../tree-md-web/README.md) is a program that uses this: Tree MD in a browser.

## Switching it on

1. *File, Settings, REST*: make a token. It says what a program may do: *Reads only*, or *Reads and changes*. Copy it at once; Tree MD keeps
   only a fingerprint of it and cannot show it again.
2. Tick *Let other programs on this computer use the notes* and press *OK*.

The server runs as long as the window is open, and gives the notes of the vault that is open. It listens on `127.0.0.1` only, so other
computers cannot connect. The port is 8737 unless you choose another one. Two windows of Tree MD need two ports; the second one says so if the port is taken.

Without a window: `tree-md --serve <directory of the vault> [port]`, until it is ended with Ctrl+C. A vault can be open in one program at a time, so
the window must not have it open. This server makes no automatic copies of the database, and it does not upgrade a vault of an older version.
`tree-md --new-token <name> [write]` makes a token on the command line. The program for Windows writes nothing to the console.

## Requests

All addresses begin with `http://127.0.0.1:8737/api/v1`, and every request needs the token:

```sh
TOKEN=treemd_…
API=http://127.0.0.1:8737/api/v1
curl -H "Authorization: Bearer $TOKEN" $API/trees
```

| Request | What it does |
|---|---|
| `GET /` | the version, the name of the vault, how many notes there are, and whether the token may `read` or `write` |
| `GET /trees` | all trees |
| `POST /trees` | makes a tree: `name` |
| `GET /trees/{id}` | one tree |
| `PATCH /trees/{id}` | `name`, `position` |
| `GET /trees/{id}/notes` | all notes of a tree without their texts, each parent with its children in their order |
| `POST /trees/{id}/notes` | makes a note: `title`, and if you like `content`, `parent`, `position`, `tags`, `aliases`, `properties`, `favorite`; or `template`, the id of a note that it is made of |
| `GET /notes` | the notes that were changed last; or those with `?title=` (what a link of this name means; with `&from=` in that note), `?find=` (words in titles), `?tag=` or `?favorite=true`. `&tree=` keeps one tree, `&limit=` says how many (100, at most 1000) |
| `GET /notes/{id}` | the whole note, with its `path`, the notes `above` it, the `link` to it, its files and the notes that it is `linked_from` |
| `PATCH /notes/{id}` | changes `title`, `content`, `tags`, `aliases`, `properties`, `favorite`. Needs `If-Match`, see below |
| `POST /notes/{id}/append` | adds `text` in a new line at the end |
| `POST /notes/{id}/move` | `parent` (`null`: to the roots), `tree`, `position` among its siblings |
| `DELETE /notes/{id}` | puts the note and all below it into the trash |
| `POST /notes/{id}/restore` | takes it out again |
| `GET /trash` | what is in the trash |
| `GET /search?q=` | the full-text search, with all its conditions such as `tag:work changed:7d` |
| `GET /tags` | all tags and how many notes have them |
| `GET /notes/{id}/attachments` | the files of a note |
| `POST /notes/{id}/attachments?name=plan.pdf` | attaches a file, whose content is the body; at most 64 MB |
| `GET /attachments/{id}` | the content of a file |
| `POST /daily` | the note of today, or of `day`, in the first `tree` or another one; it is made if it is not there |
| `POST /inbox` | makes a note of `text` below "Inbox", in the first `tree` or another one |

**Tasks and reminders**

| Request | What it does |
|---|---|
| `GET /tasks` | the open tasks, those with the nearest deadline first, and the names of all `groups`. `?done=true` adds those that are done; `?tree=`, `?note=`, `?group=` and `?overdue=true` keep some |
| `POST /tasks` | makes a task: `title`, and `tree` or `note`; if you like `description`, `group`, `deadline` (`"2027-01-31"` or `null`), `repeat_days` (0: never), `asap` |
| `GET /tasks/{id}` | one task |
| `PATCH /tasks/{id}` | changes any of these |
| `POST /tasks/{id}/complete` | it is done; one that repeats comes again with a later deadline |
| `POST /tasks/{id}/reopen` | it is not done after all |
| `DELETE /tasks/{id}` | removes it at once and for good |
| `GET /reminders` | all reminders; `?due=true`: those whose time has come; `?tree=` |
| `GET /notes/{id}/reminders` | those of a note |
| `POST /notes/{id}/reminders` | brings the note back to mind after `days`, with a `text` if you like |
| `GET /reminders/{id}` | one reminder |
| `PATCH /reminders/{id}` | puts it off until `due` (`"2027-01-31T08:00:00Z"`) |
| `DELETE /reminders/{id}` | it is settled, and removed for good |
| `GET /calendar?from=2027-01-01&to=2027-01-31` | the daily notes, deadlines and reminders of each day; at most a year |

**The history, wanted notes, kept searches, the graph**

| Request | What it does |
|---|---|
| `GET /notes/{id}/versions` | the earlier states of a note, the newest first |
| `GET /notes/{id}/versions/{number}` | the text of one, and `since`: the lines that were added and removed after it |
| `POST /notes/{id}/versions/{number}/restore` | brings it back; the present text goes into the history |
| `GET /trees/{id}/wanted` | the names of notes that are wanted in a tree |
| `POST /trees/{id}/wanted` | adds a name: `title` |
| `GET /wanted/{id}` | one of them, and the notes that link to it |
| `POST /wanted/{id}/keep` | the name stays in the list until it is taken off, also when no link leads to it any more |
| `POST /wanted/{id}/create` | makes the note, below `parent` if you like, and takes the name off the list |
| `DELETE /wanted/{id}` | takes the name off the list |
| `GET /searches` | the searches that were kept |
| `POST /searches` | keeps one: `name`, `query` |
| `DELETE /searches/{id}` | forgets one |
| `GET /graph?scope=tree&tree=` | the notes of a tree and the links between them; `scope=all`, or `scope=around&note=`. `&parents=true` adds the lines from parents to children |

**For programs that show notes**

| Request | What it does |
|---|---|
| `POST /markdown` | reads a markdown `text` as Tree MD does and gives its `blocks`: headings, lists, tables, code with the colours of its words and so on. `notes` says which notes its links mean, as seen `from` a note. With `html` instead, a page or a part of one becomes markdown. It changes nothing, so a token that may only read is enough |
| `GET /changes` | a mark that is another one after every change in the vault, and `today`: ask now and then, and read again what you show when it is different |
| `POST /help` | writes the help as a tree "Tree MD"; `409` if there is such a tree |

The `id` of notes, trees, files, tasks and reminders is a UUID that never changes; earlier states have a number. The `id` of a
wanted name or a kept search is a short text such as `7-3f9c0a12be45`; when the name is taken off the list, its `id` never comes to mean another one. (In 0.5.0 it was
a number, which could.) Lists (`tags`, `aliases`) and `properties` are replaced as a whole. A new title is
followed by the links in other notes, as in the window. Times are in UTC.

```sh
curl -H "Authorization: Bearer $TOKEN" "$API/search?q=copy+on+write"
curl -H "Authorization: Bearer $TOKEN" -d '{"title": "From a script", "content": "# Hello"}' $API/trees/$TREE/notes
curl -H "Authorization: Bearer $TOKEN" -d '{"text": "- one more line"}' $API/notes/$NOTE/append
curl -H "Authorization: Bearer $TOKEN" --data-binary @plan.pdf "$API/notes/$NOTE/attachments?name=plan.pdf"
curl -H "Authorization: Bearer $TOKEN" -d "{\"title\": \"Buy salt\", \"note\": \"$NOTE\", \"deadline\": \"2027-01-31\"}" $API/tasks
```

## Changes at the same time

You may be writing in a note while a program changes it. So that neither writes over the other, a note comes with its revision in the header `ETag`, and
`PATCH` has to send it back. The revision stands for all that `PATCH` can change: title, text, tags, aliases, properties, favourite.

```sh
curl -i -H "Authorization: Bearer $TOKEN" $API/notes/$NOTE                       # ETag: "5e0c…"
curl -X PATCH -H "Authorization: Bearer $TOKEN" -H 'If-Match: "5e0c…"' -d '{"content": "new"}' $API/notes/$NOTE
```

If the note has changed since, also by what is being typed in the window, the answer is `412`: read the note again and make your change anew. `If-Match: *`
writes over whatever is there. The other requests that change a note take `If-Match` too, but do not need it.

A title or a property that is being typed in the window is not stored before it is finished, because links in other notes follow a title. Until then, `PATCH`, `DELETE` and
bringing back an earlier state are answered with `503` for this note: try again a little later.

The window shows a change at once. A text that `PATCH` replaces is always kept in the history of the note, so you can bring it back there.

## Requests in the window

*File, Requests as over REST…* does the same requests in Tree MD itself. No server runs for it, no port is opened, and no token is needed, because it is
you who asks. What a request changes is seen at once, as if it had come from another program.

- *One request*: the method, the address, its parameters, `If-Match` and the body. *Examples* fills them in, with the note and the tree that are shown.
- *Several requests*: a text in the format of the `.http` files that many editors know. They are done one after the other, up to the first that fails; what was done before it stays.

```http
### tree
POST /trees

{"name": "Recipes"}

### soup
POST /trees/{{tree.id}}/notes

{"title": "Soup", "content": "Water and salt."}

###
PATCH /notes/{{soup.id}}
If-Match: {{soup.etag}}

{"tags": ["cooking"]}
```

`###` begins a request and may give it a name. `{{soup.id}}` is then the `id` in its answer, `{{found.notes.0.id}}` that of the first note in a list, and
`{{soup.etag}}` its revision. `Ctrl+Enter` sends. Files cannot be attached this way.

## Pages in a browser

A page in a browser may use the interface if you give it a token; `tree-md-web` does. A browser sends no token by itself, so other pages get nothing but
`401`. Give a token only to pages that you trust, as it is as good as your notes.

## What is not possible

- Changing or moving a **protected** note, or putting it into the trash.
- Reading or changing the text of an **encrypted** note, or its files, also while it is unlocked in the window. Its title, tags and properties can be read.
- Removing a note, a tree or a file for good: notes go into the trash, and trees and files cannot be removed. Tasks, reminders, wanted names and kept searches have no trash and are gone at once.
- Connecting from another computer. The connection is not encrypted, so do not pass the port on to a network. `ssh -L 8737:127.0.0.1:8737 <computer>` is a safe way.

## Errors

```json
{ "error": { "code": "changed_meanwhile", "message": "The note has changed since. Read it again." } }
```

| Status | Codes |
|---|---|
| 400 | `bad_request`: something is missing, unknown or of the wrong kind |
| 401 | `no_token` |
| 403 | `read_only`, `protected`, `encrypted`, `wrong_host` |
| 404 | `not_found`, `file_missing` |
| 405 | `method_not_allowed`; the header `Allow` has the methods that there are |
| 409 | `in_trash`, `not_in_trash`, `done_already`, `exists`, `not_possible`: a rule of the notes forbids it, and the message says which |
| 412 | `changed_meanwhile` |
| 413 | `too_large`: more than 16 MB of JSON or 64 MB of a file |
| 415 | `bad_request`: a form was sent |
| 428 | `revision_required` |
| 503 | `busy`: a dialog is open in the window, the title or a property of the note is being written there, or Tree MD is about to end. Try again a little later |

A token is as good as your notes: whoever has it can read them all. Remove it in the settings when it is not needed any more.

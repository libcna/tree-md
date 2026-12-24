# The notes for other programs (REST)

Tree MD can let other programs on the same computer read and change the notes, by HTTP and JSON. This is off until you switch it on.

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
| `GET /` | the version, the name of the vault, how many notes there are |
| `GET /trees` | all trees |
| `POST /trees` | makes a tree: `name` |
| `GET /trees/{id}` | one tree |
| `PATCH /trees/{id}` | `name`, `position` |
| `GET /trees/{id}/notes` | all notes of a tree without their texts, each parent with its children in their order |
| `POST /trees/{id}/notes` | makes a note: `title`, and if you like `content`, `parent`, `position`, `tags`, `aliases`, `properties`, `favorite` |
| `GET /notes` | the notes that were changed last; or those with `?title=` (what a link of this name means), `?find=` (words in titles) or `?tag=`. `&tree=` keeps one tree, `&limit=` says how many (100, at most 1000) |
| `GET /notes/{id}` | the whole note |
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

The `id` of notes, trees and files is a UUID that never changes. Lists (`tags`, `aliases`) and `properties` are replaced as a whole. A new title is
followed by the links in other notes, as in the window. Times are in UTC.

```sh
curl -H "Authorization: Bearer $TOKEN" "$API/search?q=copy+on+write"
curl -H "Authorization: Bearer $TOKEN" -d '{"title": "From a script", "content": "# Hello"}' $API/trees/$TREE/notes
curl -H "Authorization: Bearer $TOKEN" -d '{"text": "- one more line"}' $API/notes/$NOTE/append
curl -H "Authorization: Bearer $TOKEN" --data-binary @plan.pdf "$API/notes/$NOTE/attachments?name=plan.pdf"
```

## Changes at the same time

You may be writing in a note while a program changes it. So that neither writes over the other, a note comes with its revision in the header `ETag`, and
`PATCH` has to send it back:

```sh
curl -i -H "Authorization: Bearer $TOKEN" $API/notes/$NOTE                       # ETag: "5e0c…"
curl -X PATCH -H "Authorization: Bearer $TOKEN" -H 'If-Match: "5e0c…"' -d '{"content": "new"}' $API/notes/$NOTE
```

If the note has changed since, also by what is being typed in the window, the answer is `412`: read the note again and make your change anew. `If-Match: *`
writes over whatever is there. The other requests that change a note take `If-Match` too, but do not need it.

The window shows a change at once. A text that `PATCH` replaces is always kept in the history of the note, so you can bring it back there.

## What is not possible

- Changing or moving a **protected** note, or putting it into the trash.
- Reading or changing the text of an **encrypted** note, or its files, also while it is unlocked in the window. Its title, tags and properties can be read.
- Removing anything for good: notes go into the trash, and trees and files cannot be removed.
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
| 409 | `in_trash`, `not_in_trash`, `not_possible`: a rule of the notes forbids it, and the message says which |
| 412 | `changed_meanwhile` |
| 413 | `too_large`: more than 16 MB of JSON or 64 MB of a file |
| 415 | `bad_request`: a form was sent |
| 428 | `revision_required` |
| 503 | `busy`: a dialog is open in the window, or Tree MD is about to end. Try again a little later |

A token is as good as your notes: whoever has it can read them all. Remove it in the settings when it is not needed any more.

# The internal API

Everything in a vault can be read and changed by requests that are made like those of REST: a method, an address, a body in JSON, and an answer with a status.
They stay inside Tree MD. There is no server, no port is opened, no token is needed, and no other program can ask. Nothing is sent over a network, with one exception that you start yourself:
when you ask Claude about your notes, what it searches for and reads is sent to Anthropic.

It has two uses:

- **The console**, *File, Internal API…*, where you write requests yourself, one or several in a row. See [The console](#the-console).
- **Parts of Tree MD** that work with the notes without the window. *AI, Ask Claude about your notes…* is one: Claude searches and reads by requests with the access `Read`, and only a proposal that you apply is
  a request that writes. See [For the code of Tree MD](#for-the-code-of-tree-md).

## Requests

| Request | What it does |
|---|---|
| `GET /` | the version, the name of the vault, how many notes there are, whether the one who asks may only `read`, or `write`, and whether replaced texts are kept (`history`) |
| `GET /trees` | all trees |
| `POST /trees` | makes a tree: `name` |
| `GET /trees/{id}` | one tree |
| `PATCH /trees/{id}` | `name`, `position` |
| `DELETE /trees/{id}` | removes an empty tree; `409` if there are notes in it, also in the trash, tasks, wanted names or sheets |
| `GET /trees/{id}/notes` | all notes of a tree without their texts, each parent with its children in their order |
| `POST /trees/{id}/notes` | makes a note: `title`, and if you like `content`, `parent`, `position`, `tags`, `aliases`, `properties`, `favorite`; or `template`, the id of a note that it is made of |
| `GET /notes` | the notes that were changed last; or those with `?title=` (what a link of this name means, also with `#` and a heading; with `&from=` in that note), `?find=` (words in titles), `?tag=` or `?favorite=true`. `&tree=` keeps one tree, `&limit=` says how many (100, at most 1000) |
| `GET /notes/{id}` | the whole note, with its `path`, the notes `above` it, the `link` to it, its files and the notes that it is `linked_from` |
| `PATCH /notes/{id}` | changes `title`, `content`, `tags`, `aliases`, `properties`, `favorite`; see [Changes meanwhile](#changes-meanwhile) |
| `POST /notes/{id}/append` | adds `text` in a new line at the end |
| `POST /notes/{id}/move` | `parent` (`null`: to the roots), `tree`, `position` among its siblings |
| `DELETE /notes/{id}` | puts the note and all below it into the trash |
| `POST /notes/{id}/restore` | takes it out again |
| `GET /trash` | what is in the trash |
| `GET /search?q=` | the full-text search, with all its conditions such as `tag:work changed:7d`; `&tree=` keeps one tree |
| `POST /together` | several changes of notes, all of them or none: `PATCH` and `DELETE` of `/notes/{id}`, `POST` of its `move`, `restore` and `sources`, `PATCH` and `DELETE` of one of its sources. `requests` is a list of 1 to 1000 objects with `method`, `path`, and if you like `if_match` and `body`. Gives the `status`, `revision` and `location` of each in `answers`; if one is refused, its error is the answer and nothing was changed |
| `GET /tags` | all tags and how many notes have them; `?tree=` counts those of one tree |
| `GET /properties` | the names of all properties, how many notes have each, and up to ten of its `values`, the most frequent first; `?tree=` |
| `GET /links` | `broken`: links that lead nowhere; `alone`: notes without a link to or from another one; `files`: attachments that are `missing` or that no text shows; `?tree=` |
| `GET /notes/{id}/attachments` | the files of a note |
| `POST /notes/{id}/attachments?name=plan.pdf` | attaches a file, whose content is the body |
| `GET /attachments/{id}` | where the file is |
| `POST /daily` | the note of today, or of `day`; it is made if it is not there. That of 2026-12-24 is "Daily notes / 2026 / 12 / 2026-12-24" |
| `POST /inbox` | makes a note of `text` below "Inbox" |

**Sources**

A source is a book, an article, a page of the web or the like. It belongs to the whole vault; a note refers to places in it.

| Request | What it does |
|---|---|
| `GET /sources` | all sources, and how many notes refer to each; `?find=` keeps those with these words in the title, author, year, address or description |
| `POST /sources` | makes one: `title`, and if you like `kind` (`Book`, `Article`, `Website`, `Video`, `Paper`, `Other`), `author`, `year`, `url`, `description` |
| `GET /sources/{id}` | one source, and the notes that it is `cited_by` |
| `PATCH /sources/{id}` | changes any of these |
| `DELETE /sources/{id}` | removes it for good; `409` while a note refers to it, also one in the trash |
| `GET /notes/{id}/sources` | what the note refers to: the `source`, `page`, `chapter`, `remark`, and all of it as `text` |
| `POST /notes/{id}/sources` | adds a reference: `source`, and if you like `page` (any text, such as `12–15`), `chapter`, `remark` |
| `PATCH /notes/{id}/sources/{reference}` | changes any of these |
| `DELETE /notes/{id}/sources/{reference}` | the note does not refer to it any more; the source stays |

A vault has one note "Daily notes" and one "Inbox". The first request makes it, in the `tree` that is named or else in the first one. From then on it is where it is: a request that names
another `tree` is refused (`409 elsewhere`), and one without it always works.

**Tasks and reminders**

| Request | What it does |
|---|---|
| `GET /tasks` | the open tasks, those with the nearest deadline first, and the names of all `groups`. `?done=true` adds those that are done; `?tree=`, `?note=`, `?group=` and `?overdue=true` keep some |
| `POST /tasks` | makes a task: `title`, and `tree` or `note`; if you like `description`, `group`, `deadline` (`"2027-01-31"` or `null`), `repeat_days` (0: never, also not on a day that was set before) or `repeat_on` (`"monday"` for every week, `"1"` to `"31"` for every month, where 31 is always the last day, or `null`), `asap` |
| `GET /tasks/{id}` | one task |
| `PATCH /tasks/{id}` | changes any of these, and `last_done_at` of a task that repeats (a time in UTC, or `null`), to take back that it was ticked off |
| `POST /tasks/{id}/complete` | it is done; one that repeats comes again with a later deadline |
| `POST /tasks/{id}/reopen` | it is not done after all |
| `DELETE /tasks/{id}` | removes it at once and for good |
| `GET /reminders` | all reminders; `?due=true`: those whose time has come; `?tree=` |
| `GET /notes/{id}/reminders` | those of a note |
| `POST /notes/{id}/reminders` | brings the note back to mind after `days`, with a `text` if you like |
| `GET /reminders/{id}` | one reminder |
| `PATCH /reminders/{id}` | puts it off until `due` (`"2027-01-31T08:00:00Z"`, or with up to thousandths of a second: `"2027-01-31T08:00:00.250Z"`) |
| `DELETE /reminders/{id}` | it is settled, and removed for good |
| `GET /calendar?from=2027-01-01&to=2027-01-31` | the daily notes, deadlines and reminders of each day; at most a year |

**The history, wanted notes, kept searches, the graph**

| Request | What it does |
|---|---|
| `GET /notes/{id}/versions` | the earlier states of a note, the newest first |
| `GET /notes/{id}/versions/{number}` | the text of one, its `tags` and `properties` (`null` if it was kept by version 0.7.3 or before), and `since`: the lines that were added and removed after it |
| `POST /notes/{id}/versions/{number}/restore` | brings it back; the present state goes into the history, if that is on |
| `GET /trees/{id}/wanted` | the names of notes that are wanted in a tree |
| `POST /trees/{id}/wanted` | adds a name: `title`; `409` if a note of the tree has it as its title or an alias, unless `separate` is `true`: then another note of this name is wanted |
| `GET /wanted/{id}` | one of them, and the notes that link to it |
| `POST /wanted/{id}/keep` | the name stays in the list until it is taken off, also when no link leads to it any more |
| `POST /wanted/{id}/create` | makes the note, below `parent` if you like, and takes the name off the list |
| `DELETE /wanted/{id}` | takes the name off the list |
| `GET /searches` | the searches that were kept |
| `POST /searches` | keeps one: `name`, `query` |
| `DELETE /searches/{id}` | forgets one |
| `GET /graph?scope=tree&tree=` | the notes of a tree and the links between them; `scope=all`, or `scope=around&note=` with `&depth=`, the number of steps from the note (1 to 20; 2 without it). `&parents=true` adds the lines from parents to children |

**The help**

| Request | What it does |
|---|---|
| `POST /help` | writes the help as a tree "Tree MD"; `409` if there is such a tree |

The `id` of notes, trees, files, sources, references, tasks and reminders is a UUID that never changes. That of a wanted name or a kept search, such as `1798204525980-5f3a9c01d2e4b678`, is its number in
the database and a mark of what it stands for. Take it from an answer, as it is. The one of something that was removed finds nothing (`404`), also when the same was made
again, because this version gives no number twice. Version 0.5.0 does: if a vault was changed with it, an `id` of before can mean one that it has made of the very same content.
The `id` of a kept search is another one when its text changes. Earlier states of a note have a number.

Lists (`tags`, `aliases`) and `properties` are replaced as a whole. Aliases and properties get the order of the request; tags have none, and come in that of the alphabet. A new title is followed by the links in other notes, as in the window. Times are in UTC.

A request is done as a whole or not at all.

## Changes meanwhile

Between reading a note and changing it there may be some time, in which the note gets another text. So that this is not written over, an answer with a note has its
revision (`ETag`), which stands for its title, text, tags, aliases, properties, sources and favourite. A request that sends it back as `If-Match` is done only if the
note is still the same; otherwise the answer is `412`: read the note again and make the change anew. This holds for every request that changes something and whose
address begins with `/notes/{id}`, also for its files, sources and reminders. Any other change that sends a revision is refused with `400`, as there is nothing to compare it with. `If-Match` is not compulsory:
without it, or with `*`, the request holds whatever is there.

What is being typed in the window counts, too:

- The text is stored before a request is done. If a `PATCH`, or bringing back an earlier state, would write over a text that was not stored until then and has no `If-Match`, the answer
  is `412`: it cannot know of that text.
- A title or a property is not stored before it is finished, because links in other notes follow a title. Until then, `PATCH`, `DELETE` and bringing back an earlier state are
  answered with `503` for this note. When the console opens, everything is finished first.

What a request has changed is seen in the window at once. A text that `PATCH` replaces is kept in the history of the note, also if one was kept a moment
ago, so you can bring it back there. This is so **only while the history is on**: with *Settings, History* at 0 earlier states nothing is kept, and what a request replaces is lost. `GET /` tells it as
`history`, and the console warns. As many states are kept as the settings say, so many changes of one note in a row can push out the oldest.

## The console

*File, Internal API…*

- *One request*: the method, the address, its parameters, `If-Match` if you like, and the body. *Examples* fills them in, with the note and the tree that are shown.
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

###
GET /search?q=water tag:cooking
```

`###` begins a request and may give it a name. `{{soup.id}}` is then the `id` in its answer, `{{found.notes.0.id}}` that of the first note in a list, and
`{{soup.etag}}` its revision. If an answer has no such part, as a list has no revision, the request is not done (`400`). `Ctrl+Enter` sends.

## For the code of Tree MD

- `api::answer(vault, request, access)` in `src/core/Api.hpp` does a request and gives the answer. It is a plain call in the same thread, throws nothing, and needs no window; the
  tests in `tests/ApiTests.cpp` use it so.
- `access` is `Read` for one that may only look. Every request that would change something is then answered with `403`. `api::isChange(request)` tells the two kinds apart.
- `MainWindow::request(request, access)` is to be used in its place while a window is open. It takes care of what is being typed, as described above, and shows what has changed.
- `src/core/AiTalk.hpp` is the conversation with Claude; `ai::Talk` gets a function that does its requests, and `ai::apply()` another one for the proposals.
- `src/core/ApiScript.hpp` reads and writes requests as a text and does several of them.

## What is not possible

- Changing or moving a **protected** note, or putting it into the trash.
- Reading or changing the text of an **encrypted** note, or its files, also while it is unlocked in the window. Its title, tags and properties can be read.
- Removing a note, a tree or a file for good: notes go into the trash, and trees and files cannot be removed. Tasks, reminders, wanted names and kept searches have no trash and are gone at once.

## Errors

```json
{ "error": { "code": "changed_meanwhile", "message": "The note has changed since. Read it again." } }
```

| Status | Codes |
|---|---|
| 400 | `bad_request`: something is missing, unknown or of the wrong kind |
| 403 | `read_only`, `protected`, `encrypted` |
| 404 | `not_found`, `file_missing` |
| 405 | `method_not_allowed`; `Allow` names the methods that there are |
| 409 | `in_trash`, `not_in_trash`, `done_already`, `exists`, `elsewhere`, `not_possible`: a rule of the notes forbids it, and the message says which |
| 412 | `changed_meanwhile` |
| 413 | `too_large`: more than 16 MB of JSON |
| 500 | `failed`: such as a disk that is full |
| 503 | `busy`: a title or a property of the note is being written in the window, or what is typed there could not be stored |

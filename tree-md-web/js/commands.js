'use strict';
/* What the menus, the buttons and the keys do. */
{
    const {h} = TM;
    const app = TM.app;
    const page = () => app.current();
    const noteOf = async id => { const open = app.pages().find(each => each.noteId === id); if (open && (!open.takeDetails() || !await open.save())) return null; await TM.changes.running; return app.attempt(() => TM.api.get('/notes/' + id)); };
    const siblingsOf = note => note.tree === app.treeId ? app.children(note.parent) : [];

    async function create(reference, child) {
        if (!app.treeId) { await run.newTree(); if (!app.treeId) return; }
        const known = reference && app.byId.get(reference), wish = {title: 'Untitled'};
        if (known && child) { wish.parent = known.id; app.expanded.add(known.id); }
        else if (known) { wish.parent = known.parent; wish.position = app.children(known.parent).findIndex(note => note.id === known.id) + 1; }
        const made = await app.act(() => TM.api.post(`/trees/${app.treeId}/notes`, wish));
        if (!made) return;
        app.shell.showPanel('notes');
        const open = await app.openNote(made.id);
        if (!open) return;
        if (open.mode === 'preview') open.setMode(open.isMobile ? 'source' : 'split', true);
        open.focusTitle();
    }
    /** Moves a note by a change of its place: @p where gets the note, its siblings and its index. */
    async function move(id, where) {
        const note = app.byId.get(id);
        if (!note) return;
        const siblings = app.children(note.parent), to = where(note, siblings, siblings.indexOf(note));
        if (!to) return;
        if (to.parent) app.expanded.add(to.parent);
        await app.act(() => TM.api.post(`/notes/${id}/move`, to));
    }
    async function showMade(made) { if (made) { app.shell.showPanel('notes'); const open = await app.openNote(made.id); if (open && open.isMobile === false && open.mode === 'preview') open.setMode('split', true); } }

    const run = {
        newSibling: id => create(id, false),
        newChild: id => create(id, true),
        async newTree() {
            const name = await TM.askText('New tree', 'Name:', '');
            const made = name && await app.act(() => TM.api.post('/trees', {name}));
            if (made) await app.showTree(made.id);
        },
        async renameTree() {
            const tree = app.trees.find(each => each.id === app.treeId), name = tree && await TM.askText('Rename the tree', 'Name:', tree.name);
            if (name) await app.act(() => TM.api.patch('/trees/' + tree.id, {name}));
        },
        openInNewTab: id => app.openNote(id, {newTab: true}),
        async openBeside(id) {
            const note = id || page() && page().noteId;
            if (!note) return;
            if (app.sides.length === 1) app.sides.push({pages: [], active: -1});
            const other = app.sides.length === 2 && app.side === 0 ? 1 : 0;
            const here = app.sides[app.side];
            const isOnly = here.pages.length === 1 && here.pages[0].noteId === note;
            const isShown = await app.openNote(note, {side: isOnly ? app.side : other, newTab: true});
            if (!isShown) { app.sides = app.sides.filter(side => side.pages.length); app.side = Math.min(app.side, app.sides.length - 1); }
            if (isOnly) { app.sides = app.sides.filter(side => side.pages.length); app.side = 0; app.status('A note is open once only. Open another one first.'); }
            app.shell.refresh();
        },
        async rename(id) {
            const note = await noteOf(id);
            if (!note) return;
            if (note.protected) return app.status('The note is protected.');
            const title = await TM.askText('Rename the note', 'Title:', note.title);
            if (!title || title === note.title) return;
            const done = await app.act(() => TM.api.patch('/notes/' + id, {title}, note.revision));
            if (done) await app.attempt(() => app.nameGiven(note.tree, title));
        },
        async appearance(id) {
            const note = await noteOf(id), look = note && await TM.chooseLook(note);
            if (!look) return;
            const properties = {...note.properties, icon: look.icon, color: look.color};
            for (const name of ['icon', 'color']) if (!properties[name]) delete properties[name];
            await app.act(() => TM.api.patch('/notes/' + id, {properties}, note.revision));
        },
        async favorite(id) {
            const note = await noteOf(id);
            if (note) await app.act(() => TM.api.patch('/notes/' + id, {favorite: !note.favorite}, note.revision));
        },
        async history(id) {
            const note = await noteOf(id);
            if (!note) return;
            if (note.encrypted) return app.status('The history of an encrypted note can be seen in Tree MD itself only.');
            const version = await TM.showHistory(note);
            if (version && await app.act(() => TM.api.post(`/notes/${id}/versions/${version}/restore`))) app.status('The version is restored. The text before it is in the history now.');
        },
        async copyLink(id) {
            const note = await noteOf(id);
            if (!note) return;
            await TM.copy(note.link);
            app.status('The link is in the clipboard. Paste it into another note.');
        },
        async newTask() { if (!app.treeId) await run.newTree(); if (app.treeId) await TM.editTask({title: '', tree: app.treeId}); },
        async newNoteTask(id) { const note = await noteOf(id); if (note) await TM.editTask({title: '', tree: note.tree, note: note.id, note_title: note.title}); },
        async deleteTask(task) { if (await TM.confirm(`Delete the task '${task.title}'?`, 'It cannot be brought back. A task that is done can also be ticked off.', 'Delete')) await app.act(() => TM.api.remove('/tasks/' + task.id)); },
        async newReminder(id) { const note = await noteOf(id); if (note) await TM.newReminder(note); },
        moveUp: id => move(id, (note, all, at) => at > 0 && {parent: note.parent, position: at - 1}),
        moveDown: id => move(id, (note, all, at) => at < all.length - 1 && {parent: note.parent, position: at + 1}),
        outdent: id => move(id, note => { const parent = app.byId.get(note.parent); return parent && {parent: parent.parent, position: siblingsOf(parent).indexOf(parent) + 1}; }),
        indent: id => move(id, (note, all, at) => at > 0 && {parent: all[at - 1].id}),
        async moveTo(id) {
            const note = await noteOf(id);
            if (!note) return;
            // Below itself it cannot go.
            const inside = new Set([id]);
            for (const each of app.notes) if (inside.has(each.parent)) inside.add(each.id);
            const to = await TM.pick('Move', `Where shall '${note.title}' go?`, 'Move', async text => {
                const trees = app.trees.filter(tree => TM.key(tree.name).includes(TM.key(text))).map(tree => ({text: tree.name, detail: 'The top of this tree', value: {tree: tree.id, parent: null}}));
                const {notes} = await TM.api.get('/notes', {find: text, limit: 60}).catch(() => ({notes: []}));
                return [...trees, ...notes.filter(each => !inside.has(each.id)).map(each => ({text: each.title, detail: 'Below ' + each.path, value: {tree: each.tree, parent: each.id}}))];
            });
            if (to) await app.act(() => TM.api.post(`/notes/${id}/move`, to));
        },
        async trash(id) {
            const note = await noteOf(id);
            if (!note) return;
            if (note.protected) return app.status('The note is protected.');
            const below = [id];
            for (const each of app.notes) if (below.includes(each.parent)) below.push(each.id);
            const more = below.length - 1;
            if (!await TM.confirm(`Move '${note.title}' to the trash?`, more ? `${TM.plural(more, 'note')} below it ${more === 1 ? 'goes' : 'go'} with it. They can be restored from the trash.` : 'It can be restored from the trash.', 'Move to the trash')) return;
            await app.act(() => TM.api.remove('/notes/' + id));
        },
        async today() { showMade(await app.act(() => TM.api.post('/daily', {day: app.today, ...(app.treeId ? {tree: app.treeId} : {})}))); },
        async fromTemplate() {
            const found = await app.attempt(() => TM.api.get('/notes', {tag: 'template', limit: 200}));
            if (!found) return;
            if (!found.notes.length) return TM.inform('There is no template yet.', "Give a note the tag 'template', and new notes can be made of it. {{date}}, {{time}}, {{weekday}} and {{title}} in it are filled in.\n\nA template with the title 'Daily note' is used for daily notes.");
            const chosen = await TM.pick('Template', 'Which template should the new note be made of?', 'Next', text => found.notes.filter(note => TM.key(note.title).includes(TM.key(text))).map(note => ({text: note.title, detail: note.path, value: note})));
            const title = chosen && await TM.askText(`New note of the template '${chosen.title}'`, 'Title:', '');
            if (!title) return;
            const here = app.byId.get(app.selected);
            showMade(await app.act(() => TM.api.post(`/trees/${app.treeId}/notes`, {title, template: chosen.id, ...(here ? {parent: here.parent, position: app.children(here.parent).indexOf(here) + 1} : {})})));
        },
        async quickNote() {
            const text = h('textarea.field', {rows: 7, placeholder: 'What is on your mind? Ctrl+Enter keeps it.', autofocus: true});
            const written = await TM.dialog({title: 'Quick note'}, done => {
                text.addEventListener('keydown', event => { if (event.key === 'Enter' && (event.ctrlKey || event.metaKey) && text.value.trim()) { event.preventDefault(); done(text.value); } });
                return [h('div.dim', 'It becomes a note below "Inbox". The first line is its title.'), text];
            }, [['Keep', () => text.value.trim() ? text.value : undefined, 'first'], ['Cancel', null]]);
            const made = written && await app.act(() => TM.api.post('/inbox', {text: written, ...(app.treeId ? {tree: app.treeId} : {})}));
            if (made) app.status(`'${made.title}' is in the Inbox.`);
        },
        async save() { if (await app.saveAll()) app.status(app.pages().some(page => page.isBegun()) ? 'Saved. What is only begun in the details counts with Enter.' : 'Saved.'); },
        closeTab: () => app.closePage(page()),
        async openByTitle() { const note = await TM.chooseNote('Open a note'); if (note) await app.openNote(note.id); },
        async recent() {
            const found = (await Promise.all(app.recent.slice(0, 20).map(id => TM.api.get('/notes/' + id).catch(() => null)))).filter(note => note && !note.trashed);
            const id = await TM.pick('Notes', 'Recently opened', 'Open', text => found.filter(note => TM.key(note.path).includes(TM.key(text))).map(note => ({text: note.title, detail: note.path, value: note.id})), {choose: 1});
            if (id) await app.openNote(id);
        },
        async trashList() { await TM.showTrash(); },
        async calendar() {
            const chosen = await TM.showCalendar();
            if (!chosen) return;
            if (chosen.note) return app.openNote(chosen.note);
            showMade(await app.act(() => TM.api.post('/daily', {day: chosen.day, ...(app.treeId ? {tree: app.treeId} : {})})));
        },
        async graph() { if (!await app.saveAll()) return; const note = await TM.showGraph(page() && page().noteId); if (note) await app.openNote(note); },
        async heading() {
            const open = page();
            if (!open) return;
            const chosen = await TM.pick('Contents', 'Go to a heading', 'Go there', text => open.outline.filter(each => TM.key(each.text).includes(TM.key(text))).map(each => ({text: '\u2003'.repeat(each.level - 1) + each.text, value: each})));
            if (chosen) open.goTo(chosen);
        },
        find: () => page() && page().showFind(),
        searchAll: () => app.shell.showPanel('search', true),
        wanted: () => app.shell.showPanel('wanted', true),
        tasks: () => { app.shell.showPanel('tasks'); app.shell.panels.tasks.showAll(); },
        showTag: name => { app.shell.showPanel('tags'); app.shell.panels.tags.showTag(name); },
        mode: () => page() && page().cycle(),
        details: () => app.shell.toggleDetails(),
        treeOrText() { const open = page(); if (!open || !app.shell.panels.notes.element.contains(document.activeElement)) { app.shell.showPanel('notes'); app.shell.panels.notes.focus(); } else open.editor.focus(); },
        dark: () => app.saveSettings({dark: !app.settings.dark}),
        zoom(id, by) {
            app.saveSettings(by ? {sourceSize: Math.max(8, Math.min(40, app.settings.sourceSize + by)), previewSize: Math.max(8, Math.min(40, app.settings.previewSize + by))} : {sourceSize: 13, previewSize: 14});
            app.pages().forEach(each => { each.places = null; });
            app.status(`Letters: ${app.settings.sourceSize} in the source, ${app.settings.previewSize} in the preview.`);
        },
        settings: () => TM.showSettings(),
        keys: () => TM.showKeys(),
        async helpTree() {
            const there = app.trees.find(tree => tree.name.toLowerCase() === 'tree md');
            if (there) {
                if (await TM.confirm("There is a tree 'Tree MD' already.", 'Only Tree MD itself can write it anew, because that removes for good what you have changed there. Shall the tree that is there be shown?', 'Show it')) await app.showTree(there.id);
                return;
            }
            const made = await app.act(() => TM.api.post('/help'));
            if (!made) return;
            await app.showTree(made.tree);
            app.shell.showPanel('notes');
            await app.openNote(made.id);
            app.status("The help is in the tree 'Tree MD'.");
        },
        about: () => TM.inform('Tree MD ' + app.about.version, `Markdown notes in trees, in a browser.\n\nThis vault: ${app.about.vault}, with ${TM.plural(app.about.notes, 'note')}\nThe server: ${TM.api.base}${TM.api.readOnly ? '\nThe token may only read.' : ''}`),
        signOut: () => app.signOut(),
        async format(what) {
            const open = page();
            if (!open || !open.mayWrite()) return;
            if (what === 'attach') return open.chooseFiles(true);
            if (what === 'noteLink') {
                if (open.mode === 'preview') open.setMode(open.isMobile ? 'source' : 'split');
                const id = open.noteId, note = await TM.chooseNote('Link to which note?');
                if (!note || !open.shows(id)) return;
                const {selectionStart: from, selectionEnd: to} = open.editor, chosen = open.editor.value.slice(from, to); // the text may have changed elsewhere
                return open.insert(chosen && !chosen.includes('\n') ? note.link.replace(/(\|[^\]]*)?\]\]$/, `|${chosen}]]`) : note.link);
            }
            if (what === 'csvFile') {
                const input = h('input', {type: 'file', accept: '.csv,.tsv,.txt', onchange: async () => { const id = open.noteId, rows = TM.csv(await input.files[0].text()); if (rows.length && open.shows(id)) open.insert(TM.tableOf(rows) + '\n'); }});
                return input.click();
            }
            open.format(what);
        },
        async table(action) { const open = page(); if (open && open.mayWrite() && !TM.editTable(open.editor, action)) app.status('The caret is in no table.'); }
    };
    const OF_NOTE = new Set(['newSibling', 'newChild', 'openInNewTab', 'rename', 'appearance', 'favorite', 'history', 'copyLink', 'newNoteTask', 'newReminder', 'moveUp', 'moveDown', 'outdent', 'indent', 'moveTo', 'trash']);

    TM.command = function (name, id, more) {
        if (OF_NOTE.has(name) && !id) id = page() ? page().noteId : app.selected;
        if (OF_NOTE.has(name) && !id && !name.startsWith('new')) return app.status('No note is chosen.');
        return app.attempt(() => run[name](id, more));
    };

    // --- the menus ------------------------------------------------------------------------------------------------

    TM.menus = function () {
        const may = app.mayWrite(), open = page(), text = Boolean(open && open.mayWrite()), detail = Boolean(open && open.mayWriteDetails());
        const item = (name, command, keys, disabled, arg) => ({text: name, keys, disabled, action: () => TM.command(command, arg)});
        const format = (name, what, keys) => ({text: name, keys, disabled: !text, action: () => TM.command('format', what)});
        const table = (name, what, keys) => ({text: name, keys, disabled: !text, action: () => TM.command('table', what)});
        return [
            ['File', [item('New note', 'newSibling', 'Alt+N', !may), item('New note below', 'newChild', 'Alt+Shift+N', !may), item('Note of today', 'today', 'Ctrl+Shift+D', !may), item('Quick note for the Inbox…', 'quickNote', 'Ctrl+Shift+A', !may), item('New note from a template…', 'fromTemplate', 'Ctrl+Shift+U', !may), null,
                item('Save', 'save', 'Ctrl+S'), item('Close tab', 'closeTab', 'Alt+W', !open), null, item('Trash…', 'trashList'), item('Settings…', 'settings', 'Ctrl+,'), null, item('Leave this vault', 'signOut')]],
            ['Note', [item('Open by title…', 'openByTitle', 'Ctrl+P'), item('Recently opened…', 'recent', 'Ctrl+J'), item('Wanted notes', 'wanted'), null, item('Rename', 'rename', 'F2', !detail), item('Icon and colour…', 'appearance', '', !detail), item('Favourite', 'favorite', 'Ctrl+D', !detail), item('History…', 'history', 'Ctrl+Shift+H', !open), item('Copy link', 'copyLink', 'Ctrl+Shift+L', !open), null,
                item('Move up', 'moveUp', '', !may), item('Move down', 'moveDown', '', !may), item('Move one level up', 'outdent', '', !may), item('Move below the note before', 'indent', '', !may), item('Move to…', 'moveTo', 'F7', !may), null, item('Delete', 'trash', '', !detail)]],
            ['Format', [format('Bold', 'bold', 'Ctrl+B'), format('Italic', 'italic', 'Ctrl+I'), format('Strikethrough', 'strike', 'Ctrl+Shift+S'), format('Code', 'code', 'Ctrl+M'),
                {text: 'Heading', items: [format('Next level', 'nextHeading', 'Ctrl+H'), null, ...[1, 2, 3, 4, 5, 6].map(level => format('Heading ' + level, 'heading' + level, 'Ctrl+' + level)), format('No heading', 'heading0', 'Ctrl+0')]}, null,
                format('Bullet list', 'bullets', 'Ctrl+U'), format('Numbered list', 'numbers', 'Ctrl+O'), format('Task list', 'tasks', 'Alt+T'), format('Quotation', 'quote', 'Ctrl+Shift+Q'), null,
                format('Link to an address', 'link', 'Ctrl+K'), format('Link to a note…', 'noteLink', 'Ctrl+L'), format('Attachment…', 'attach', 'Ctrl+Shift+I'), null, format('Code block', 'codeBlock', 'Ctrl+Shift+M'),
                {text: 'Table', items: [format('New table', 'table'), format('From a CSV file…', 'csvFile'), table('Put the columns below each other', 'align'), null, table('Row above', 'rowAbove'), table('Row below', 'rowBelow', 'Ctrl+Enter'), table('Move the row up', 'rowUp'), table('Move the row down', 'rowDown'), table('Delete the row', 'deleteRow'), null,
                    table('Column to the left', 'columnLeft'), table('Column to the right', 'columnRight'), table('Move the column left', 'moveLeft'), table('Move the column right', 'moveRight'), table('Delete the column', 'deleteColumn'), null, table('Align left', 'left'), table('Centre', 'center'), table('Align right', 'right')]},
                format('Horizontal line', 'rule', 'Ctrl+Shift+R')]],
            ['Tasks', [item('New task…', 'newTask', 'Ctrl+F9', !may), item('New task for this note…', 'newNoteTask', '', !may || !open), item('Remind me of this note…', 'newReminder', 'Ctrl+Shift+Y', !may || !open), null, item('Show the tasks and reminders', 'tasks', 'F9'), item('Calendar…', 'calendar', 'Ctrl+Shift+C')]],
            ['Search', [item('Go to a heading…', 'heading', 'Ctrl+Shift+O', !open), item('Find in the note', 'find', 'Ctrl+F', !open), item('Search all notes', 'searchAll', 'Ctrl+Shift+F'), null, item('Graph of notes…', 'graph', 'Ctrl+Shift+W')]],
            ['View', [item('Source, split, preview', 'mode', 'Ctrl+E', !open), item('Show the note at the other side', 'openBeside', 'Ctrl+Shift+B', !open), item('Tree or text', 'treeOrText', 'F6'), item('Details of the note', 'details', 'F4', !open), null,
                {text: 'Larger letters', action: () => TM.command('zoom', 0, 1)}, {text: 'Smaller letters', action: () => TM.command('zoom', 0, -1)}, {text: 'Letters of the usual size', action: () => TM.command('zoom')}, null,
                {text: 'Size of the whole interface', items: [80, 90, 100, 110, 125, 150, 175, 200].map(scale => ({text: scale + ' %', checked: scale === app.settings.scale, action: () => app.saveSettings({scale})}))}, item('Light or dark', 'dark', 'F8'), {text: 'Full screen', keys: 'F11', action: () => document.fullscreenElement ? document.exitFullscreen() : document.documentElement.requestFullscreen()}]],
            ['Help', [item('Keys', 'keys', 'F1'), item("Make the help tree 'Tree MD'…", 'helpTree', '', !may), item('About Tree MD', 'about')]]
        ];
    };

    // --- the keys -------------------------------------------------------------------------------------------------

    const KEYS = {
        'alt+n': ['newSibling'], 'alt+shift+n': ['newChild'], 'ctrl+shift+d': ['today'], 'ctrl+shift+a': ['quickNote'], 'ctrl+shift+u': ['fromTemplate'], 'ctrl+s': ['save'], 'alt+w': ['closeTab'], 'ctrl+,': ['settings'], 'ctrl+p': ['openByTitle'], 'ctrl+j': ['recent'], 'f2': ['rename'], 'ctrl+d': ['favorite'],
        'ctrl+shift+h': ['history'], 'ctrl+shift+l': ['copyLink'], 'f7': ['moveTo'], 'ctrl+f9': ['newTask'], 'ctrl+shift+y': ['newReminder'], 'f9': ['tasks'], 'ctrl+shift+c': ['calendar'], 'ctrl+shift+o': ['heading'], 'ctrl+f': ['find'], 'ctrl+shift+f': ['searchAll'], 'ctrl+shift+w': ['graph'], 'ctrl+e': ['mode'],
        'ctrl+shift+b': ['openBeside'], 'f6': ['treeOrText'], 'f4': ['details'], 'f8': ['dark'], 'f1': ['keys'], 'ctrl+b': ['format', 'bold'], 'ctrl+i': ['format', 'italic'], 'ctrl+shift+s': ['format', 'strike'], 'ctrl+m': ['format', 'code'], 'ctrl+h': ['format', 'nextHeading'], 'ctrl+u': ['format', 'bullets'], 'ctrl+o': ['format', 'numbers'],
        'alt+t': ['format', 'tasks'], 'ctrl+shift+q': ['format', 'quote'], 'ctrl+k': ['format', 'link'], 'ctrl+l': ['format', 'noteLink'], 'ctrl+shift+i': ['format', 'attach'], 'ctrl+shift+m': ['format', 'codeBlock'], 'ctrl+shift+r': ['format', 'rule']
    };
    for (let level = 0; level <= 6; ++level) KEYS['ctrl+' + level] = ['format', 'heading' + level];

    addEventListener('keydown', event => {
        if (!app.about || event.defaultPrevented || event.isComposing || TM.isDialogOpen() || TM.isMenuOpen()) return;
        const ctrl = event.ctrlKey || (TM.isMac && event.metaKey);
        // With Shift the letter of a digit is another one, so the place on the keyboard counts there.
        const key = /^Digit\d$/.test(event.code) && !event.shiftKey ? event.code.slice(5) : event.key.toLowerCase();
        if (event.altKey && !ctrl && /^[1-9]$/.test(key)) {
            const side = app.sides[app.side], wanted = side.pages[key === '9' ? side.pages.length - 1 : Number(key) - 1];
            if (!wanted) return;
            event.preventDefault();
            return void app.openNote(wanted.noteId);
        }
        if (event.altKey && !ctrl && (key === 'arrowleft' || key === 'arrowright')) { event.preventDefault(); return void app.history(key === 'arrowleft' ? -1 : 1); }
        if (ctrl && event.shiftKey && key === 'v') { // the browser pastes the plain text itself
            const open = page();
            if (open) { open.pastesPlain = true; setTimeout(() => { open.pastesPlain = false; }, 300); }
            return;
        }
        const command = KEYS[(ctrl ? 'ctrl+' : '') + (event.altKey ? 'alt+' : '') + (event.shiftKey ? 'shift+' : '') + key];
        if (!command) return;
        event.preventDefault();
        TM.command(...command);
    });
}

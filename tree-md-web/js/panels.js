'use strict';
/* The panels at the left: the tree of notes, search, favourites, tags and wanted notes. */
{
    const {h} = TM;
    const COLORS = TM.COLORS = {red: '#e5484d', orange: '#f0803c', yellow: '#e8b90a', green: '#3fa45b', teal: '#1fa3a3', blue: '#3b82e6', purple: '#8e5bd8', pink: '#e0569b', brown: '#9a6a43', grey: '#8a919c'};
    TM.noteColor = function (text) {
        const name = (text || '').trim().toLowerCase();
        return COLORS[name === 'gray' ? 'grey' : name] || (/^#[0-9a-f]{6}$/.test(name) ? name : null);
    };
    TM.isNoteIcon = function (text) {
        const shown = (text || '').trim();
        return shown !== '' && [...shown].length <= 8 && (/^\p{Extended_Pictographic}/u.test(shown) || /^\p{Regional_Indicator}{2}$/u.test(shown) || [...shown].length <= 2);
    };
    /** The point of its colour and the icon of a note. */
    TM.noteMark = function (icon, color) {
        const wanted = TM.noteColor(color), isIcon = TM.isNoteIcon(icon);
        return (wanted || isIcon) && h('span.note-mark', wanted && h('span.dot', {style: {background: wanted}}), isIcon && h('span.icon', icon.trim()));
    };
    TM.noteName = note => [note.protected && TM.lock(), TM.noteMark(note.icon, note.color), h('span.name', (note.favorite ? '★ ' : '') + (note.encrypted ? '🔑 ' : '') + note.title)];

    TM.noteMenu = function (note) {
        const may = TM.app.mayWrite(), free = may && !note.protected, item = (text, command, keys, disabled) => ({text, keys, disabled, action: () => TM.command(command, note.id)});
        const all = [item('Open in a new tab', 'openInNewTab'), TM.app.shell === TM.desktop && item('Open beside the note that is shown', 'openBeside'), null, item('New note below this one', 'newChild', '', !free), item('New note behind this one', 'newSibling', '', !may), null,
            item('Rename', 'rename', 'F2', !free), item('Icon and colour…', 'appearance', '', !free), item('Favourite', 'favorite', '', !free), item('History…', 'history', '', note.encrypted), item('Copy link', 'copyLink'), item('New task…', 'newNoteTask', '', !may), item('Remind me…', 'newReminder', '', !may), null,
            item('Move up', 'moveUp', '', !may), item('Move down', 'moveDown', '', !may), item('Move one level up', 'outdent', '', !may), item('Move below the note before', 'indent', '', !may), item('Move to…', 'moveTo', 'F7', !may), null, item('Delete', 'trash', 'Del', !free)];
        return all.filter(each => each !== false);
    };

    // --- the tree -------------------------------------------------------------------------------------------------

    TM.treeMenu = function () {
        const {app} = TM, at = app.trees.findIndex(tree => tree.id === app.treeId), may = app.mayWrite();
        const move = by => () => app.act(() => TM.api.patch('/trees/' + app.treeId, {position: at + by}));
        return [...app.trees.map(tree => ({text: tree.name, checked: tree.id === app.treeId, action: () => app.showTree(tree.id)})), app.trees.length > 0 && null, {text: 'New tree…', disabled: !may, action: () => TM.command('newTree')},
            {text: 'Rename the tree…', disabled: !may || at < 0, action: () => TM.command('renameTree')}, {text: 'Move the tree up', disabled: !may || at < 1, action: move(-1)}, {text: 'Move the tree down', disabled: !may || at < 0 || at === app.trees.length - 1, action: move(1)}].filter(each => each !== false);
    };

    TM.NotesPanel = class {
        constructor() {
            this.button = TM.menuButton('Tree', 'Choose the tree whose notes are shown; make and rename trees', () => TM.treeMenu(), {class: 'grow tree-choice'});
            this.list = h('div.tree-view.scroll', {tabIndex: 0, role: 'tree', onkeydown: event => this.key(event)});
            const act = command => () => TM.app.selected && TM.command(command, TM.app.selected);
            const tools = [TM.tool('▲', 'Move the note up among its siblings (Alt+Up)', act('moveUp')), TM.tool('▼', 'Move the note down among its siblings (Alt+Down)', act('moveDown')), TM.tool('◀', 'Move the note one level up, behind its parent (Alt+Left)', act('outdent')),
                TM.tool('▶', 'Move the note below the sibling before it (Alt+Right)', act('indent')), TM.spring(), TM.tool('Delete', 'Move the note and the notes below it to the trash', act('trash'))];
            this.element = h('div.side-bar', h('div.side-tools', this.button, TM.tool('+', 'New note behind the selected one (Alt+N)', () => TM.command('newSibling')), TM.tool('+↳', 'New note below the selected one (Alt+Shift+N)', () => TM.command('newChild'))), this.list, h('div.side-tools', tools));
        }
        visible() {
            const {app} = TM, rows = [], walk = (parent, depth) => {
                for (const note of this.children.get(parent) || []) {
                    rows.push([note, depth]);
                    if (note.children && app.expanded.has(note.id)) walk(note.id, depth + 1);
                }
            };
            this.children = new Map();
            for (const note of app.notes) this.children.set(note.parent, [...this.children.get(note.parent) || [], note]);
            walk(null, 0);
            return rows;
        }
        refresh() {
            const {app} = TM, tree = app.trees.find(each => each.id === app.treeId);
            this.button.firstChild.textContent = tree ? tree.name : 'No tree yet';
            const top = this.list.scrollTop;
            this.rows = this.visible();
            TM.set(this.list, this.rows.map(([note, depth]) => this.row(note, depth)));
            if (!this.rows.length) this.list.append(h('div.dim.empty', tree ? "No notes yet. '+' makes one." : 'The box above makes a tree.'));
            this.list.scrollTop = top;
        }
        row(note, depth) {
            const {app} = TM, isOpen = app.expanded.has(note.id);
            const toggle = event => { event.stopPropagation(); this.expand(note, !isOpen); };
            const row = h('div.tree-row', {role: 'treeitem', data: {id: note.id}, draggable: app.mayWrite(), class: note.id === app.selected ? 'selected' : '', style: {paddingLeft: `calc(${depth * 16 + 4}px * var(--scale))`}, title: note.title,
                onclick: event => TM.app.openNote(note.id, {newTab: event.ctrlKey || event.metaKey}), onauxclick: event => { if (event.button === 1) app.openNote(note.id, {newTab: true}); }, onmousedown: event => { if (event.button === 1) event.preventDefault(); },
                oncontextmenu: event => {
                    event.preventDefault();
                    row.classList.add('pointed');
                    TM.menu(TM.noteMenu(note), {x: event.clientX, y: event.clientY}, {closed: () => row.classList.remove('pointed')});
                },
                ondragstart: event => { this.dragged = note.id; event.dataTransfer.setData('text/plain', `[[${note.id}|${note.title}]]`); event.dataTransfer.effectAllowed = 'copyMove'; },
                ondragend: () => { this.dragged = null; },
                ondragover: event => {
                    if (!this.dragged || this.dragged === note.id) return;
                    event.preventDefault();
                    row.dataset.drop = this.place(row, event);
                },
                ondragleave: () => delete row.dataset.drop,
                ondrop: event => {
                    event.preventDefault();
                    const place = this.place(row, event);
                    delete row.dataset.drop;
                    if (this.dragged) this.drop(this.dragged, note, place);
                }
            }, h('span.arrow', {class: note.children ? (isOpen ? 'open' : 'closed') : '', onclick: note.children ? toggle : null}), TM.noteName(note));
            if (note.id === app.selected) this.shown = row;
            return row;
        }
        place(row, event) {
            const box = row.getBoundingClientRect(), at = (event.clientY - box.top) / box.height;
            return at < 0.28 ? 'before' : at > 0.72 ? 'behind' : 'into';
        }
        drop(id, target, place) {
            const {app} = TM, siblings = app.children(target.parent).filter(note => note.id !== id);
            const to = place === 'into' ? {parent: target.id} : {parent: target.parent, position: siblings.findIndex(note => note.id === target.id) + (place === 'behind' ? 1 : 0)};
            if (place === 'into') app.expanded.add(target.id);
            app.act(() => TM.api.post(`/notes/${id}/move`, to));
        }
        expand(note, open) {
            if (open) TM.app.expanded.add(note.id);
            else TM.app.expanded.delete(note.id);
            TM.app.remember();
            this.refresh();
        }
        reveal() { if (this.shown && this.shown.isConnected) this.shown.scrollIntoView({block: 'nearest'}); }
        focus() { this.list.focus(); }
        key(event) {
            const {app} = TM, at = this.rows.findIndex(([note]) => note.id === app.selected), note = at >= 0 ? this.rows[at][0] : null;
            const go = index => { const row = this.rows[Math.max(0, Math.min(this.rows.length - 1, index))]; if (row) app.openNote(row[0].id).then(() => this.focus()); };
            if (event.ctrlKey || event.metaKey) return;
            if (event.altKey) {
                const command = {ArrowUp: 'moveUp', ArrowDown: 'moveDown', ArrowLeft: 'outdent', ArrowRight: 'indent'}[event.key];
                if (!command || !note) return;
                TM.command(command, note.id);
            } else if (event.key === 'ArrowDown') go(at + 1);
            else if (event.key === 'ArrowUp') go(at - 1);
            else if (event.key === 'Home') go(0);
            else if (event.key === 'End') go(this.rows.length - 1);
            else if (!note) return;
            else if (event.key === 'ArrowRight') { if (note.children && !app.expanded.has(note.id)) this.expand(note, true); else if (note.children) go(at + 1); }
            else if (event.key === 'ArrowLeft') { if (note.children && app.expanded.has(note.id)) this.expand(note, false); else if (note.parent) app.openNote(note.parent).then(() => this.focus()); }
            else if (event.key === 'F2') TM.command('rename', note.id);
            else if (event.key === 'Delete') TM.command('trash', note.id);
            else if (event.key === 'Enter') app.openNote(note.id);
            else return;
            event.preventDefault();
            event.stopPropagation();
        }
    };

    // --- lists of notes -------------------------------------------------------------------------------------------

    /** The path of a note without the note itself. */
    const above = note => note.path.endsWith(' / ' + note.title) ? note.path.slice(0, -note.title.length - 3) : note.path;
    function hitRow(note, parts) {
        return h('div.hit', {tabIndex: 0, role: 'link', onclick: event => TM.app.openNote(note.id, {newTab: event.ctrlKey || event.metaKey}), onauxclick: event => { if (event.button === 1) TM.app.openNote(note.id, {newTab: true}); },
            onkeydown: event => {
                const next = {ArrowDown: 'nextElementSibling', ArrowUp: 'previousElementSibling'}[event.key];
                if (event.key === 'Enter') TM.app.openNote(note.id, {newTab: event.ctrlKey});
                else if (next) { const other = event.currentTarget[next]; if (other && other.classList.contains('hit')) other.focus(); }
                else return;
                event.preventDefault();
            }},
            h('div.hit-title', note.title), h('div.dim.small', above(note)), parts && h('div.snippet.small', parts.map(([text, found]) => found ? h('b', text) : text)));
    }
    const show = (list, notes, empty) => TM.set(list, notes.length ? notes.map(note => hitRow(note)) : h('div.dim.empty', empty));

    TM.SearchPanel = class {
        constructor() {
            const soon = TM.delayed(250, () => this.refresh());
            this.field = TM.field('', 'Search all notes', {class: 'grow', type: 'search', oninput: soon, onkeydown: event => {
                if (event.key === 'ArrowDown' || event.key === 'Enter') { const first = this.list.querySelector('.hit'); if (first) { event.preventDefault(); first.focus(); } }
            }, title: `Words are found by their beginning, without regard to case and accents.\n"Several words" in quotes must follow each other.\n\nConditions keep only some notes, and -condition the others:\ntag:name    tree:garden    is:favourite, is:protected, is:encrypted\nchanged:7d, created:2026-12, changed:>2026-12-01\nstatus:done    a property and its value; status:do* and status:* too`});
            this.count = h('span.dim.small');
            this.keep = TM.tool('Keep…', 'Give this search a name, to find it here again', async () => {
                const query = this.field.value.trim(), name = await TM.askText(`Keep the search '${query}'`, 'Name:', '');
                if (name && await TM.app.act(() => TM.api.post('/searches', {name, query}))) TM.app.status('The search is kept. It is listed here when the field is empty.');
            });
            this.saved = h('div');
            this.list = h('div.hits.scroll');
            this.element = h('div.side-bar', h('div.side-tools.column', this.field, h('div.line', this.count, TM.spring(), this.keep), this.saved), this.list);
        }
        set(query) { this.field.value = query; return this.refresh(); }
        focus() { this.field.focus(); this.field.select(); }
        async refresh() {
            const query = this.field.value.trim(), number = this.last = (this.last || 0) + 1;
            this.keep.hidden = !query || !TM.app.mayWrite();
            this.saved.hidden = Boolean(query);
            const found = await TM.app.attempt(() => query ? TM.api.get('/search', {q: query, limit: 200}) : TM.api.get('/searches'));
            if (!found || number !== this.last) return;
            if (query) {
                TM.set(this.list, found.hits.map(hit => hitRow(hit.note, hit.parts)));
                this.count.textContent = !found.hits.length ? 'Nothing found' : found.hits.length >= 200 ? '200+ notes' : TM.plural(found.hits.length, 'note');
                return;
            }
            this.count.textContent = '';
            TM.set(this.list, h('div.dim.empty', 'Type to search.'));
            TM.set(this.saved, found.searches.length > 0 && h('div.side-heading', 'Kept searches'), found.searches.map(search => h('div.side-row', h('button.link-button', {type: 'button', title: search.query, onclick: () => this.set(search.query)}, search.name),
                TM.app.mayWrite() && h('button.chip-remove', {type: 'button', title: 'Forget this search', onclick: () => TM.app.act(() => TM.api.remove('/searches/' + search.id))}, '✕'))));
        }
    };

    TM.FavoritesPanel = class {
        constructor() {
            this.list = h('div.hits.scroll');
            this.element = h('div.side-bar', this.list);
        }
        async refresh() {
            const found = await TM.app.attempt(() => TM.api.get('/notes', {favorite: 'true', limit: 200}));
            if (found) show(this.list, found.notes, 'The star of a note puts it here.');
        }
    };

    TM.TagsPanel = class {
        constructor() {
            this.tags = h('div.chips.padded');
            this.heading = h('div.side-heading.padded');
            this.list = h('div.hits.scroll');
            this.shown = '';
            this.element = h('div.side-bar', this.tags, this.heading, this.list);
        }
        showTag(name) { this.shown = name; return this.refresh(); }
        async refresh() {
            const found = await TM.app.attempt(() => TM.api.get('/tags'));
            if (!found) return;
            TM.set(this.tags, found.tags.length ? found.tags.map(tag => h('button.tag-button', {type: 'button', class: tag.name.toLowerCase() === this.shown.toLowerCase() ? 'selected' : '', onclick: () => this.showTag(tag.name)}, `${tag.name}  ${tag.notes}`)) : h('span.dim', 'No note has a tag yet. Tags are added at the right of a note.'));
            if (!found.tags.some(tag => tag.name.toLowerCase() === this.shown.toLowerCase())) this.shown = '';
            this.heading.textContent = this.shown && 'Notes with the tag ' + this.shown;
            const notes = this.shown ? await TM.app.attempt(() => TM.api.get('/notes', {tag: this.shown, limit: 200})) : {notes: []};
            if (notes) show(this.list, notes.notes, 'Choose a tag.');
        }
    };

    TM.WantedPanel = class {
        constructor() {
            this.order = TM.memory.get('wanted.order', 'By name');
            this.selected = 0;
            this.field = TM.field('', 'Name of a note to be made', {class: 'grow', title: 'Notes that you want to make in this tree one day. A link to a note that is not there puts its name here by itself.', oninput: TM.delayed(150, () => this.refresh()), onkeydown: event => { if (event.key === 'Enter') this.add(); }});
            this.hints = h('div.padded');
            this.heading = h('span.side-heading.grow');
            this.choice = TM.menuButton(this.order, 'The order of the list: by name, or by the time when the names came into it', () => ['By name', 'Newest first', 'Oldest first'].map(each => ({text: each, checked: each === this.order, action: () => { this.order = each; TM.memory.set('wanted.order', each); this.refresh(); }})), {class: 'flat'});
            this.list = h('div.hits.scroll');
            const chosen = action => () => { const wanted = this.all && this.all.find(each => each.id === this.selected); if (wanted) action(wanted); };
            this.create = TM.tool('Create the note', 'Make the selected note and take its name off the list (Enter)', chosen(wanted => this.make(wanted)));
            this.remove = TM.tool('Remove', 'Take the name off the list (Delete)', chosen(wanted => this.drop(wanted)));
            this.element = h('div.side-bar', h('div.side-tools', this.field, TM.button('Add', () => this.add())), this.hints, h('div.line.padded', this.heading, this.choice), this.list, h('div.side-tools', this.create, TM.spring(), this.remove));
        }
        focus() { this.field.focus(); this.field.select(); }
        async add() {
            const title = this.field.value.trim(), tree = TM.app.treeId;
            if (!title || !tree) return;
            try {
                const isThere = this.all.some(each => each.title.toLowerCase() === title.toLowerCase());
                await TM.api.post(`/trees/${tree}/wanted`, {title});
                this.field.value = '';
                TM.app.status(isThere ? `'${title}' was in the list of wanted notes already.` : `'${title}' is in the list of wanted notes.`);
            } catch (error) { TM.app.status(error.message); }
            this.refresh();
        }
        async make(wanted, parent) {
            const made = await TM.app.act(() => TM.api.post(`/wanted/${wanted.id}/create`, parent ? {parent} : {}));
            if (made) TM.app.openNote(made.id);
        }
        async drop(wanted) {
            const text = wanted.links ? `${TM.plural(wanted.links, 'note')} ${wanted.links === 1 ? 'has' : 'have'} a link to it. The links stay as they are.` : 'It was added by you.';
            if (await TM.confirm(`Take '${wanted.title}' off the list of wanted notes?`, text, 'Remove')) TM.app.act(() => TM.api.remove('/wanted/' + wanted.id));
        }
        async links(wanted) {
            const found = await TM.app.attempt(() => TM.api.get('/wanted/' + wanted.id));
            if (!found) return;
            const id = await TM.pick('Notes', `Notes with a link to '${wanted.title}'`, 'Open', text => found.linked_from.filter(note => TM.key(note.title).includes(TM.key(text))).map(note => ({text: note.title, value: note.id})));
            if (id) TM.app.openNote(id);
        }
        origin(wanted) {
            const links = wanted.links === 0 ? '' : `linked in ${TM.plural(wanted.links, 'note')}`;
            const origin = wanted.by_link ? links : links ? 'added by you, ' + links : 'added by you';
            return (this.order === 'By name' ? '' : TM.time(wanted.created).slice(0, 10) + '; ') + (wanted.exists ? 'a note is called so now; ' + origin : origin);
        }
        async showHints(typed) {
            if (!typed || !TM.app.treeId) return TM.set(this.hints);
            const found = await TM.app.attempt(() => TM.api.get('/notes', {find: typed, limit: 8, tree: TM.app.treeId}));
            if (!found || typed !== this.field.value.trim()) return;
            const isNote = TM.app.notes.some(note => note.title.toLowerCase() === typed.toLowerCase()), isWanted = this.all.some(each => each.title.toLowerCase() === typed.toLowerCase());
            TM.set(this.hints, h('div.dim.small', isNote ? 'There is a note of this name already.' : isWanted ? 'This name is in the list already.' : found.notes.length ? 'Notes of this tree with similar names:' : 'No note of this tree is called so.'),
                found.notes.map(note => h('div.line', h('button.link-button', {type: 'button', title: 'Open ' + note.path, onclick: () => TM.app.openNote(note.id)}, note.title), note.alias && h('span.dim.small', note.alias))));
        }
        async refresh() {
            const {app} = TM, tree = app.trees.find(each => each.id === app.treeId), typed = this.field.value.trim();
            const found = tree ? await app.attempt(() => TM.api.get(`/trees/${tree.id}/wanted`)) : {wanted: []};
            if (!found) return;
            this.all = found.wanted;
            const rows = found.wanted.filter(each => TM.key(each.title).includes(TM.key(typed)));
            if (this.order !== 'By name') rows.sort((a, b) => (a.created < b.created ? -1 : a.created > b.created ? 1 : 0) * (this.order === 'Newest first' ? -1 : 1));
            this.heading.textContent = tree ? `Wanted in ${tree.name} (${this.all.length})` : '';
            const mark = () => {
                [...this.list.children].forEach((row, i) => rows[i] && row.classList.toggle('selected', rows[i].id === this.selected));
                this.create.disabled = this.remove.disabled = !app.mayWrite() || !rows.some(each => each.id === this.selected);
            };
            TM.set(this.list, rows.map(wanted => h('div.hit', {tabIndex: 0, onfocus: () => { this.selected = wanted.id; mark(); }, onclick: () => { this.selected = wanted.id; mark(); }, ondblclick: () => app.mayWrite() && this.make(wanted),
                onkeydown: event => {
                    if (event.key === 'Enter' && app.mayWrite()) this.make(wanted);
                    else if (event.key === 'Delete' && app.mayWrite()) this.drop(wanted);
                    else if (event.key === 'ArrowDown' && event.currentTarget.nextElementSibling) event.currentTarget.nextElementSibling.focus();
                    else if (event.key === 'ArrowUp' && event.currentTarget.previousElementSibling) event.currentTarget.previousElementSibling.focus();
                    else return;
                    event.preventDefault();
                },
                oncontextmenu: event => {
                    event.preventDefault();
                    this.selected = wanted.id;
                    mark();
                    const page = app.current(), may = app.mayWrite();
                    TM.menu([{text: 'Create the note', disabled: !may, action: () => this.make(wanted)}, {text: 'Create it below the note that is shown', disabled: !may || !page, action: () => this.make(wanted, page.noteId)}, {text: 'Notes with a link to it…', disabled: !wanted.links, action: () => this.links(wanted)}, {text: 'Remove from the list', disabled: !may, action: () => this.drop(wanted)}], {x: event.clientX, y: event.clientY});
                }}, h('div.hit-title', wanted.title), h('div.dim.small', this.origin(wanted)))));
            if (!rows.length) TM.set(this.list, h('div.dim.empty', this.all.length ? 'No wanted note is called so.' : 'No note is wanted in this tree.'));
            mark();
            this.showHints(typed);
        }
    };
}

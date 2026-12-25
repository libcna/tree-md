'use strict';
/* The look for small screens: a list to go down into the tree, one note at a time, and a bar at the bottom. */
{
    const {h} = TM, app = TM.app;
    const HEADINGS = {search: 'Search', tasks: 'Tasks', favorites: 'Favourites', tags: 'Tags', wanted: 'Wanted notes', more: 'More'};
    let root, state = {screen: 'notes', at: null}, drawn = '', toast, steps = 0;

    const mobile = TM.mobile = {
        panels: null,

        build(element) {
            root = element;
            drawn = '';
            this.panels = {notes: {element: h('div'), refresh: () => this.draw(), focus() {}}, search: new TM.SearchPanel(), favorites: new TM.FavoritesPanel(), tags: new TM.TagsPanel(), tasks: new TM.TasksPanel(), wanted: new TM.WantedPanel()};
            this.reminders = new TM.reminderBar();
            state = {screen: 'notes', at: null};
            history.replaceState(state, '');
            this.draw();
            this.reminders.show(app.due);
        },
        /** Every step can be taken back with the button of the phone. */
        go(next, instead) {
            this.closeSheet();
            const wanted = {screen: 'notes', at: null, ...next};
            if (JSON.stringify(wanted) === JSON.stringify(state)) return this.draw();
            state = wanted;
            ++steps;
            if (instead) history.replaceState(state, '');
            else history.pushState(state, '');
            this.draw();
        },
        async back(to) {
            this.closeSheet();
            const page = app.current(), number = ++steps;
            const isSaved = !page || await page.save(), next = to && to.screen ? to : {screen: 'notes', at: null};
            if (number !== steps) return; // one more step was taken meanwhile
            if (next.screen === 'note' && page && page.noteId !== next.note) {
                const isThere = isSaved && await app.attempt(() => page.go(next.note));
                if (isThere === null || number !== steps) return;
                if (!isThere) {
                    history.pushState(state, ''); // what is written there stays, and so does the note
                    return this.draw();
                }
                app.selected = isThere.noteId;
            }
            state = next;
            if (app.current()) app.current().setMode('preview');
            this.draw();
        },

        draw() {
            const {screen} = state, page = app.current();
            if (screen === 'note' && !page) return this.go({screen: 'notes'}, true);
            const key = screen === 'notes' ? '' : screen + (screen === 'note' ? page.noteId + page.mode : '');
            const isSame = key && key === drawn;
            drawn = key;
            if (screen === 'note') {
                if (isSame && page.element.isConnected) return this.head(page);
                const head = h('div.mobile-head');
                TM.set(root, head, this.reminders.element, TM.changes.element, h('div.screen', page.element));
                this.noteHead = head;
                return this.head(page);
            }
            this.noteHead = null;
            const panel = this.panels[screen];
            if (isSame && panel) return; // the panel does it itself
            const isMain = ['notes', 'search', 'tasks', 'more'].includes(screen);
            TM.set(root, screen === 'notes' ? this.treeHead() : h('div.mobile-head', !isMain && this.round('◀', 'Back', () => history.back()), h('div.heading', h('b', HEADINGS[screen]))), this.reminders.element, TM.changes.element,
                h('div.screen', screen === 'notes' ? this.notes() : screen === 'more' ? this.more() : panel.element), this.nav());
            if (panel && screen !== 'notes') { panel.element.hidden = false; panel.refresh(); }
        },
        round: (text, tip, action) => h('button.round', {type: 'button', title: tip, 'aria-label': tip, onclick: action}, text),
        nav() {
            const chosen = ['notes', 'search', 'tasks'].includes(state.screen) ? state.screen : 'more';
            const item = (screen, sign, text) => h('button', {type: 'button', class: chosen === screen ? 'chosen' : '', onclick: () => this.go({screen})}, h('span.sign', sign), text, screen === 'tasks' && app.overdue.length > 0 && h('span.count', String(app.overdue.length)));
            return h('nav.bottom-nav', item('notes', '🌳', 'Notes'), item('search', '🔍', 'Search'), item('tasks', '☑', 'Tasks'), item('more', '⋯', 'More'));
        },

        // --- the tree: one level at a time ------------------------------------------------------------------------

        treeHead() {
            const here = app.byId.get(state.at), tree = app.trees.find(each => each.id === app.treeId);
            const button = h('button.heading', {type: 'button', title: 'Choose another tree', onclick: () => TM.menu(TM.treeMenu(), button)}, h('b', here ? here.title : (tree ? tree.name : 'No tree yet') + ' ▾'), here && h('span.dim.small', tree.name));
            return h('div.mobile-head', here && this.round('◀', 'One level up', () => this.go({screen: 'notes', at: here.parent})), button, app.mayWrite() && this.round('💡', 'Quick note for the Inbox', () => TM.command('quickNote')), app.mayWrite() && this.round('📅', 'Note of today', () => TM.command('today')));
        },
        notes() {
            const here = app.byId.get(state.at) || null, above = [];
            for (let note = here; note; note = app.byId.get(note.parent)) above.unshift(note);
            const cards = app.children(here && here.id).map(note => this.card(note)), tree = app.trees.find(each => each.id === app.treeId);
            return [above.length > 0 && h('div.crumb-row', h('button', {type: 'button', onclick: () => this.go({screen: 'notes'})}, tree ? tree.name : ''), above.slice(0, -1).map(note => [h('span', '›'), h('button', {type: 'button', onclick: () => this.go({screen: 'notes', at: note.id})}, note.title)]), h('span', '› ' + here.title)),
                h('div.cards', here && this.card(here, true), cards, !cards.length && h('div.dim.empty', !tree ? 'There is no tree yet. A touch on the title above makes one.' : here ? 'No notes below this one.' : "No notes yet. '+' makes one.")),
                app.mayWrite() && tree && h('button.fab', {type: 'button', title: 'New note here', 'aria-label': 'New note here', onclick: async () => {
                    const made = await app.act(() => TM.api.post(`/trees/${app.treeId}/notes`, {title: 'Untitled', parent: here && here.id}));
                    const page = made && await app.openNote(made.id);
                    if (page) { page.setMode('source'); this.draw(); page.focusTitle(); }
                }}, '+')];
        },
        card(note, isHere) {
            return h('div.card', {class: isHere ? 'present' : '', oncontextmenu: event => { event.preventDefault(); TM.menu(TM.noteMenu(note), {x: event.clientX, y: event.clientY}); }},
                h('button.open-note', {type: 'button', onclick: () => app.openNote(note.id)}, isHere && h('span.dim', 'This note:'), TM.noteName(note)),
                !isHere && note.children > 0 && h('button.inside', {type: 'button', title: 'The notes below it', onclick: () => this.go({screen: 'notes', at: note.id})}, note.children + ' ›'));
        },

        more() {
            const item = (sign, text, action) => h('button', {type: 'button', onclick: action}, h('span.sign', sign), text), command = name => () => TM.command(name);
            const may = app.mayWrite();
            return h('div.more-list', item('★', 'Favourites', () => this.go({screen: 'favorites'})), item('#', 'Tags', () => this.go({screen: 'tags'})), item('🔗', 'Wanted notes', () => this.go({screen: 'wanted'})), item('📅', 'Calendar', command('calendar')), item('🕸', 'Graph of notes', command('graph')), item('🕘', 'Recently opened', command('recent')),
                may && item('📄', 'New note from a template', command('fromTemplate')), item('🗑', 'Trash', command('trashList')), item('🌓', 'Light or dark', command('dark')), item('⚙', 'Settings', command('settings')), may && item('📖', "Make the help tree 'Tree MD'", command('helpTree')), item('ℹ', 'About Tree MD', command('about')), item('⏻', 'Leave this vault', command('signOut')));
        },

        // --- one note ---------------------------------------------------------------------------------------------

        head(page) {
            if (!this.noteHead) return;
            const {note} = page, tree = app.trees.find(each => each.id === note.tree), isEdit = page.mode === 'source';
            const item = (text, name, disabled) => ({text, disabled, action: () => TM.command(name, note.id)}), may = app.mayWrite(), detail = page.mayWriteDetails();
            const menu = () => [{text: 'Details', action: () => this.openSheet()}, {text: 'Contents…', disabled: !page.outline.length, action: () => TM.command('heading')}, item('Find in the note', 'find'), null, item(note.favorite ? 'No favourite any more' : 'Favourite', 'favorite', !detail), item('New note below', 'newChild', !detail), item('New task…', 'newNoteTask', !may), item('Remind me…', 'newReminder', !may), null,
                item('Icon and colour…', 'appearance', !detail), item('Move to…', 'moveTo', !may), item('History…', 'history', note.encrypted), item('Copy link', 'copyLink'), null, item('Delete', 'trash', !detail)];
            const more = this.round('⋮', 'More', () => TM.menu(menu(), more));
            const where = [tree && tree.name, ...note.above.map(each => each.title)].filter(Boolean).join(' › ');
            TM.set(this.noteHead, this.round('◀', 'Back', () => history.back()), h('button.heading.dim.small.one-line', {type: 'button', title: 'Show it in the tree', onclick: async () => { if (note.tree !== app.treeId) await app.showTree(note.tree); this.go({screen: 'notes', at: note.parent}); }}, where),
                page.mayWrite() && h('button.action', {type: 'button', onclick: async () => {
                    page.setMode(isEdit ? 'preview' : 'source');
                    if (isEdit) await page.save();
                    else page.editor.focus();
                    drawn = '';
                    this.head(page);
                }}, isEdit ? 'Done' : 'Edit'), this.round('ℹ', 'Details', () => this.openSheet()), more);
        },
        openSheet() {
            const page = app.current();
            if (!page) return;
            this.closeSheet();
            this.sheet = h('div.sheet-shade', {onclick: event => { if (event.target === this.sheet) this.closeSheet(); }}, h('div.sheet', h('button.grip', {type: 'button', 'aria-label': 'Close', onclick: () => this.closeSheet()}), page.details));
            document.body.append(this.sheet);
        },
        closeSheet() {
            if (this.sheet && app.current()) app.current().leaveDetails();
            if (this.sheet) this.sheet.remove();
            this.sheet = null;
        },
        toggleDetails() { if (this.sheet) this.closeSheet(); else this.openSheet(); },

        // --- what the rest of the program asks --------------------------------------------------------------------

        message(text) {
            if (toast) toast.remove();
            const shown = toast = h('div.toast', text);
            document.body.append(shown);
            setTimeout(() => shown.remove(), 4000);
        },
        showPanel(name) { if (state.screen !== name) this.go({screen: name}); },
        showNote(page) {
            const here = {screen: 'note', at: null, note: page.noteId};
            if (state.screen !== 'note' || state.note !== page.noteId) { page.setMode('preview'); this.go(here); } else this.draw();
        },
        refresh() {
            if (state.screen === 'notes' || state.screen === 'note' || state.screen === 'more') this.draw();
            else this.panels[state.screen].refresh();
        },
        due() {
            this.reminders.show(app.due);
            const nav = root.querySelector('.bottom-nav');
            if (nav) nav.replaceWith(this.nav());
            if (state.screen === 'tasks') this.panels.tasks.refresh();
        },
        pageChanged(page) { if (page === app.current() && state.screen === 'note') this.head(page); }
    };
    addEventListener('popstate', event => { if (app.shell === mobile) mobile.back(event.state); });
}

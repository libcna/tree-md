'use strict';
/* What is open, and what changes it. How it looks is the work of a shell: TM.desktop or TM.mobile. */
{
    const DEFAULTS = {dark: matchMedia('(prefers-color-scheme: dark)').matches, sourceSize: 13, previewSize: 14, scale: 100, webPictures: true, mode: 'split', details: true, sideWidth: 285, detailsWidth: 232, sourceShare: 0.5};

    const app = TM.app = {
        settings: {...DEFAULTS, ...TM.memory.get('settings', {})},
        shell: null,
        about: null,
        trees: [],
        treeId: '',
        notes: [],            // those of the tree that is shown: each parent before its children, in their order
        byId: new Map(),
        selected: '',         // in the tree
        expanded: new Set(),
        sides: [{pages: [], active: -1}],
        side: 0,
        panel: 'notes',
        recent: [],
        today: TM.dayOf(new Date()),
        overdue: [],
        dueToday: [],
        due: [],

        // --- settings and what was open ---------------------------------------------------------------------------

        saveSettings(change) {
            Object.assign(this.settings, change);
            TM.memory.set('settings', this.settings);
            this.look();
        },
        look() {
            const root = document.documentElement, {dark, sourceSize, previewSize, scale} = this.settings;
            root.classList.toggle('dark', dark);
            root.style.setProperty('--source-size', sourceSize + 'px');
            root.style.setProperty('--preview-size', previewSize + 'px');
            root.style.setProperty('--scale', scale / 100);
        },
        placeKey: () => 'open.' + TM.api.base + '/' + (TM.app.about ? TM.app.about.vault : ''),
        remember: TM.delayed(300, () => {
            if (!app.about) return;
            TM.memory.set(app.placeKey(), {tree: app.treeId, expanded: [...app.expanded].slice(-500), panel: app.panel, side: app.side, recent: app.recent,
                sides: app.sides.map(side => ({active: side.active, notes: side.pages.map(page => page.noteId)}))});
        }),

        // --- telling the user --------------------------------------------------------------------------------------

        status(text) { if (this.shell) this.shell.message(text); },
        /** Does something that may go wrong, and says so then. */
        async attempt(action) {
            try {
                return await action();
            } catch (error) {
                if (error instanceof TM.ApiError && error.status === 401) return this.signOut('The token is not known any more.');
                if (error instanceof TM.ApiError && (error.status === 0 || error.status === 503)) this.status(error.message);
                else {
                    if (!(error instanceof TM.ApiError)) console.error(error);
                    await TM.inform('That did not work.', error.message);
                }
                return undefined;
            }
        },
        mayWrite: () => !TM.api.readOnly,

        // --- the beginning and the end -----------------------------------------------------------------------------

        async start() {
            this.about = await TM.api.get('/');
            TM.api.readOnly = this.about.access === 'read';
            const open = TM.memory.get(this.placeKey(), {});
            this.trees = (await TM.api.get('/trees')).trees;
            this.expanded = new Set(open.expanded || []);
            this.recent = open.recent || [];
            this.panel = open.panel || 'notes';
            this.treeId = this.trees.some(tree => tree.id === open.tree) ? open.tree : this.trees.length ? this.trees[0].id : '';
            this.mark = (await TM.api.get('/changes')).change;
            await this.loadNotes();
            const sides = await Promise.all((open.sides || []).slice(0, 2).map(async side => {
                const pages = (await Promise.all((side.notes || []).slice(0, 30).map(id => TM.Page.open(id).catch(() => null))));
                const chosen = pages[side.active];
                const there = pages.filter(page => page && !page.note.trashed);
                return {pages: there, active: there.length ? Math.max(0, there.indexOf(chosen)) : -1};
            }));
            this.sides = sides.filter(side => side.pages.length);
            if (!this.sides.length) this.sides = [{pages: [], active: -1}];
            this.side = Math.min(open.side || 0, this.sides.length - 1);
            if (this.current()) this.selected = this.current().noteId;
            document.title = this.about.vault + ' – Tree MD';
            this.chooseShell();
            this.loadDue();
            this.polling = setInterval(() => this.poll(), 2000);
        },
        async signOut(why) {
            if (this.isLeaving) return;
            for (const page of this.pages()) page.leaveDetails();
            if (!why && !await this.saveAll()) return;
            clearInterval(this.polling);
            const drafts = this.pages().filter(page => page.isDirty()), changes = [...TM.changes.list];
            if (drafts.length || changes.length) {
                this.isLeaving = true;
                await TM.dialog({title: 'Tree MD', header: `${why || ''} What you have written last could not be stored.`, wide: true}, () => [TM.h('p.message', 'Copy what you need; it is gone when you go on.'),
                    drafts.map(page => [TM.h('div.side-heading', page.title.value), TM.h('textarea.editor.whole', {readOnly: true, value: page.editor.value})]), changes.map(each => TM.h('p.message', `'${each.title}': ${each.name}`))], [['Go on', true, 'first']]);
                this.isLeaving = false;
            }
            TM.closeMenus();
            for (const page of this.pages()) page.close();
            TM.changes.clear();
            TM.memory.set('token', undefined);
            try { sessionStorage.removeItem('tree-md-web.token'); } catch { /* it was not there */ }
            TM.api.forget();
            Object.assign(this, {about: null, trees: [], notes: [], sides: [{pages: [], active: -1}], side: 0, shell: null});
            this.byId.clear();
            TM.signIn(why);
        },
        /** The desktop look, or the one for small screens. */
        chooseShell() {
            const wanted = matchMedia('(max-width: 760px)').matches ? TM.mobile : TM.desktop;
            if (this.shell === wanted) return;
            this.shell = wanted;
            document.documentElement.classList.toggle('mobile', wanted === TM.mobile);
            for (const page of this.pages()) page.arrange(wanted === TM.mobile);
            wanted.build(document.getElementById('app'));
        },

        // --- what the server has -----------------------------------------------------------------------------------

        async loadNotes() {
            const tree = this.treeId;
            const notes = tree ? (await TM.api.get(`/trees/${tree}/notes`)).notes : [];
            if (tree !== this.treeId) return;
            this.notes = notes;
            this.byId = new Map(notes.map(note => [note.id, note]));
        },
        children(parent) { return this.notes.filter(note => note.parent === (parent || null)); },
        async loadDue() {
            try {
                const [{tasks}, {reminders}, {today}] = await Promise.all([TM.api.get('/tasks'), TM.api.get('/reminders', {due: 'true'}), TM.api.get('/changes')]);
                this.today = today;
                this.overdue = tasks.filter(task => task.overdue);
                this.dueToday = tasks.filter(task => task.deadline === today);
                this.due = reminders;
                if (this.shell) this.shell.due();
            } catch { /* poll() says it */ }
        },
        /** Everything anew, after something has changed here or elsewhere. */
        async refresh() {
            if (!this.about) return;
            // One after the other, so that an older answer never takes the place of a newer one.
            this.refreshing = (this.refreshing || Promise.resolve()).catch(() => {}).then(async () => {
                if (!this.about) return;
                const {change} = await TM.api.get('/changes');
                const {trees} = await TM.api.get('/trees');
                this.trees = trees;
                if (!trees.some(tree => tree.id === this.treeId)) this.treeId = trees.length ? trees[0].id : '';
                await this.loadNotes();
                await Promise.all(this.pages().map(page => page.refresh()));
                this.mark = change;
                if (!this.shell) return;
                this.shell.refresh();
                await this.loadDue();
            });
            return this.refreshing;
        },
        async poll() {
            if (document.hidden || this.asking || !this.about) return;
            this.asking = true;
            try {
                const {change} = await TM.api.get('/changes');
                if (this.isLost) {
                    this.isLost = false;
                    this.status('Tree MD answers again.');
                }
                if (change !== this.mark) await this.refresh();
                else if (Date.now() - (this.lookedAt || 0) > 30000) {
                    this.lookedAt = Date.now(); // the time goes on, too
                    await this.loadDue();
                }
            } catch (error) {
                if (error instanceof TM.ApiError && error.status === 401) this.signOut('The token is not known any more.');
                else if (!this.isLost) {
                    this.isLost = true;
                    this.status(error.message);
                }
            } finally {
                this.asking = false;
            }
        },
        /** Does a change and shows what it has done. */
        act(action) {
            return this.attempt(async () => {
                const result = await action();
                await this.refresh();
                return result === null || result === undefined ? true : result;
            });
        },

        // --- pages: one for each tab ------------------------------------------------------------------------------

        pages() { return this.sides.flatMap(side => side.pages); },
        current() { const side = this.sides[this.side]; return side && side.pages[side.active] || null; },
        isUnsaved() { return TM.changes.list.length > 0 || this.pages().some(page => page.isDirty() || page.isTyped()); },
        async saveAll() {
            do {
                if (!this.pages().map(page => page.takeDetails()).every(Boolean)) return false;
                if (!(await Promise.all(this.pages().map(page => page.save()))).every(Boolean)) return false;
                if (!await TM.changes.finish()) return false;
            } while (this.isUnsaved()); // one of them was written in while another one was stored
            return true;
        },
        async openNote(id, {newTab, side, focus} = {}) {
            return this.attempt(async () => {
                const present = this.current();
                const isSaved = !present || await present.save();
                // A note is open once only.
                for (const [index, each] of this.sides.entries()) {
                    const at = each.pages.findIndex(page => page.noteId === id);
                    if (at >= 0 && (side === undefined || side === index)) {
                        this.side = index;
                        each.active = at;
                        return this.shown(each.pages[at], focus);
                    }
                    if (at >= 0) {
                        const page = each.pages[at];
                        page.leaveDetails();
                        if (!await page.save()) return undefined;
                        if (page.shows(id)) this.takeOut(page, true);
                    }
                }
                if (side !== undefined) this.side = Math.min(side, this.sides.length - 1);
                const here = this.sides[this.side];
                let page = here.pages[here.active];
                if (newTab || !page) {
                    page = await TM.Page.open(id);
                    if (!this.about) return page.close();
                    if (this.pages().some(each => each.noteId === id)) { // asked for twice
                        page.close();
                        return this.openNote(id, {side, focus});
                    }
                    if (!this.sides.includes(here)) this.sides.push(here); // it was closed with its last tab
                    here.pages.splice(here.active + 1, 0, page);
                    here.active++;
                    this.side = this.sides.indexOf(here);
                } else {
                    page = (page !== present || isSaved) && await page.go(id);
                    if (!page) return undefined; // what is written stays
                }
                return this.shown(page, focus);
            });
        },
        shown(page, focus) {
            this.recent = [page.noteId, ...this.recent.filter(id => id !== page.noteId)].slice(0, 30);
            for (let id = page.note.parent; id && this.byId.has(id); id = this.byId.get(id).parent) this.expanded.add(id);
            this.show(page);
            if (focus === 'title') page.focusTitle();
            return page;
        },
        show(page) {
            this.selected = page.noteId;
            this.remember();
            this.shell.showNote(page);
            if (page.focusOn) page[page.focusOn].focus({preventScroll: true}); // it was in the page before
            page.focusOn = '';
        },
        /** Another page takes the place of one in its tab. */
        replace(page, next) {
            for (const side of this.sides) side.pages = side.pages.map(each => each === page ? next : each);
            page.close();
        },
        /** Takes a page away without asking. */
        takeOut(page, isMoved) {
            this.sides.forEach(side => {
                const at = side.pages.indexOf(page);
                if (at < 0) return;
                side.pages.splice(at, 1);
                if (side.active > at || side.active >= side.pages.length) side.active--; // else the next one takes its place
                page.close();
            });
            if (this.sides.length > 1 && !isMoved) {
                this.sides = this.sides.filter(side => side.pages.length);
                if (!this.sides.length) this.sides = [{pages: [], active: -1}];
                this.side = Math.min(this.side, this.sides.length - 1);
            }
        },
        async closePage(page, isGivenUp) {
            if (!page) return;
            const id = page.noteId;
            page.leaveDetails();
            if (!isGivenUp && !await page.save() || !page.shows(id)) return; // another note was opened in it meanwhile
            this.takeOut(page);
            if (this.current()) this.selected = this.current().noteId;
            this.remember();
            this.shell.refresh();
        },
        async showTree(id) {
            this.treeId = id;
            await this.attempt(() => this.loadNotes());
            this.remember();
            this.shell.refresh();
        },
        async history(by) {
            const page = this.current();
            if (!page || !page.past[page.at + by]) return;
            await this.attempt(async () => {
                const next = await page.save() && await page.travel(by);
                if (next) this.show(next);
            });
        },

        /** Follows a link that means these notes; asks if there are several or none. */
        async follow(target, notes, from, newTab) {
            if (notes.length === 1) return this.openNote(notes[0].id, {newTab});
            if (notes.length > 1) {
                const id = await TM.pick('Notes', `Several notes are called '${target}'. Which one do you mean?`, 'Open', text => notes.filter(note => TM.key(note.path).includes(TM.key(text))).map(note => ({text: note.title, detail: note.path, value: note.id})));
                return id && this.openNote(id, {newTab});
            }
            if (!this.mayWrite() || TM.isUuid(target)) return this.status(`There is no note '${target}'.`);
            if (!await TM.confirm(`There is no note '${target}'.`, 'Shall it be made in the tree of this note?', 'Create the note')) return;
            await this.act(async () => {
                const {wanted} = await TM.api.get(`/trees/${from.tree}/wanted`);
                const listed = wanted.find(each => each.title.toLowerCase() === target.toLowerCase());
                const made = listed ? await TM.api.post(`/wanted/${listed.id}/create`) : await TM.api.post(`/trees/${from.tree}/notes`, {title: target});
                this.made = made.id;
            });
            if (this.made) await this.openNote(this.made, {newTab});
            this.made = '';
        },
        /** A note has got a name: if it was wanted, asks whether it goes off the list. */
        async nameGiven(tree, name) {
            const {wanted} = await TM.api.get(`/trees/${tree}/wanted`);
            const listed = wanted.find(each => each.exists && each.title.toLowerCase() === name.toLowerCase());
            if (!listed) return;
            const isDone = await TM.dialog({title: 'Tree MD', header: `'${listed.title}' was a wanted note.`}, () => TM.h('p.message', 'Now there is a note of this name. Shall it go off the list of wanted notes?'), [['Take it off', true, 'first'], ['Keep it there', false]]);
            if (isDone) await TM.api.remove('/wanted/' + listed.id);
            else await TM.api.post(`/wanted/${listed.id}/keep`); // also when its last link goes
        }
    };

    addEventListener('beforeunload', event => {
        if (app.isUnsaved() || app.pages().some(page => page.isBegun())) {
            app.saveAll();
            event.preventDefault();
        }
    });
    document.addEventListener('visibilitychange', () => { if (document.hidden) app.saveAll(); else app.poll(); });
}

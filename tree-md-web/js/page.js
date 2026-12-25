'use strict';
/* A note that is open in a tab: its title, source, preview and details, and how they are stored. */
{
    const {h} = TM;

    /** Where places of a text are drawn in a field: {top, left, height} for each of the numbers. */
    function placesIn(field, numbers) {
        const style = getComputedStyle(field), text = field.value;
        const mirror = h('div.mirror', {style: {width: field.clientWidth + 'px', font: style.font, lineHeight: style.lineHeight, padding: style.padding, tabSize: style.tabSize, letterSpacing: style.letterSpacing}});
        const marks = [];
        let from = 0;
        for (const number of numbers) {
            mirror.append(text.slice(from, number));
            const mark = h('span', '\u200b');
            mirror.append(mark);
            marks.push(mark);
            from = number;
        }
        mirror.append(text.slice(from) + '\n');
        document.body.append(mirror);
        const places = marks.map(mark => ({top: mark.offsetTop, left: mark.offsetLeft, height: mark.offsetHeight}));
        mirror.remove();
        return places;
    }

    TM.Page = class {
        /** Loads a note and gives a page with it. */
        static async open(id) {
            const page = new TM.Page(await TM.api.get('/notes/' + id));
            return page;
        }

        constructor(note) {
            this.past = [note.id]; // the notes that this tab has shown
            this.at = 0;
            this.mode = TM.app.settings.mode;
            this.outline = [];
            this.isClosed = false;
            this.lost = '';  // why what is written here has no place any more; see cutOff()
            this.takes = 0;  // how often the note was taken over from the server
            this.steps = 0;  // how often another note was asked for in this tab
            this.changes = []; // of tags, aliases and properties, that are not stored yet; see change()
            this.build();
            this.arrange(document.documentElement.classList.contains('mobile'));
            this.take(note, true);
        }
        get noteId() { return this.note.id; }

        // --- the parts --------------------------------------------------------------------------------------------

        build() {
            this.title = h('input.note-title', {type: 'text', placeholder: 'Title', spellcheck: true, autocomplete: 'off', oninput: () => this.edited(), onblur: () => this.save(),
                onkeydown: event => { if (event.key === 'Enter') { event.preventDefault(); if (this.mode === 'preview') this.setMode('split'); this.editor.focus(); } }});
            this.star = TM.tool('☆', 'Favourite (Ctrl+D)', () => TM.command('favorite', this.noteId));
            this.badge = h('span.badge');
            this.modes = ['source', 'split', 'preview'].map(mode => TM.tool(mode[0].toUpperCase() + mode.slice(1), 'Source, split, preview (Ctrl+E)', () => this.setMode(mode), {data: {mode}}));
            this.detailsButton = TM.tool('Details', 'Details of the note (F4)', () => TM.command('details'));
            this.header = h('div.note-header');

            this.editor = h('textarea.editor', {placeholder: 'Write markdown here', spellcheck: true, 'aria-label': 'Source',
                oninput: () => { this.edited(); this.suggest(); }, onblur: () => { this.save(); setTimeout(() => this.closeSuggestions(), 200); }, onscroll: () => this.follow('editor'),
                onkeydown: event => this.key(event), onclick: () => this.closeSuggestions(), onpaste: event => this.paste(event),
                ondragover: event => { if (event.dataTransfer.types.includes('Files')) event.preventDefault(); },
                ondrop: event => { if (event.dataTransfer.files.length) { event.preventDefault(); this.attach([...event.dataTransfer.files], true); } }});
            this.preview = new TM.Preview(this);
            this.previewBox = h('div.preview-scroll', {tabIndex: 0, onscroll: () => this.follow('preview')}, this.preview.element);
            this.divider = TM.divider(() => this.source.getBoundingClientRect().width, (value, by) => {
                const all = this.body.clientWidth;
                TM.app.settings.sourceShare = Math.max(0.15, Math.min(0.85, (value + by) / all));
                this.body.style.setProperty('--source-share', TM.app.settings.sourceShare);
            }, () => { TM.app.saveSettings({}); this.places = null; });
            this.source = h('div.source', this.editor);
            this.body = h('div.note-body', {style: {}}, this.source, this.divider, this.previewBox);
            this.body.style.setProperty('--source-share', TM.app.settings.sourceShare);
            this.bar = h('div.markdown-bar');
            this.find = this.findBar();
            this.locked = h('div.locked');
            this.lostBar = h('div.locked.lost', {role: 'alert', hidden: true});
            this.changesBar = h('div.locked.lost', {role: 'alert', hidden: true});
            this.details = h('div.details');
            this.element = h('div.page');
            this.renderSoon = TM.delayed(150, () => this.render());
            this.saveSoon = TM.delayed(900, () => this.saveOnce());
            this.saveLater = TM.delayed(5000, () => this.saveOnce());
            this.changeLater = TM.delayed(5000, () => this.tryAgain(each => each.isAway));
            new ResizeObserver(() => { this.places = null; }).observe(this.body);
        }

        /** Puts the parts together for the desktop or for a small screen. */
        arrange(isMobile) {
            this.isMobile = isMobile;
            const line = () => h('span.bar-line');
            const button = (text, tip, what, properties) => TM.tool(text, tip, () => TM.command('format', what), properties);
            const wide = [button('B', 'Bold (Ctrl+B)', 'bold', {class: 'bold'}), button('I', 'Italic (Ctrl+I)', 'italic', {class: 'italic'}), button('S', 'Strikethrough (Ctrl+Shift+S)', 'strike', {class: 'strike'}),
                button('<>', 'Code (Ctrl+M)', 'code'), line(), button('H1', 'Heading 1 (Ctrl+1)', 'heading1'), button('H2', 'Heading 2 (Ctrl+2)', 'heading2'), button('H3', 'Heading 3 (Ctrl+3)', 'heading3'), line(),
                button('• List', 'Bullet list (Ctrl+U)', 'bullets'), button('1. List', 'Numbered list (Ctrl+O)', 'numbers'), button('☑ Task', 'Task list', 'tasks'), button('❝ Quote', 'Quotation (Ctrl+Shift+Q)', 'quote'), line(),
                button('Link', 'Link to an address (Ctrl+K)', 'link'), button('[[Note]]', 'Link to a note (Ctrl+L)', 'noteLink'), button('Attach', 'Attach a file (Ctrl+Shift+I)', 'attach'), line(),
                button('{ } Code', 'Code block (Ctrl+Shift+M)', 'codeBlock'), button('Table', 'Table', 'table'), button('— Rule', 'Horizontal line (Ctrl+Shift+R)', 'rule')];
            TM.set(this.bar, wide);
            for (const each of this.bar.children) each.addEventListener('mousedown', event => event.preventDefault()); // the text keeps the focus and its selection
            if (isMobile) {
                if (this.mode === 'split') this.mode = 'preview';
                TM.set(this.header, this.title, this.badge);
                TM.set(this.element, this.header, this.lostBar, this.changesBar, this.locked, this.find, this.body, this.bar);
            } else {
                this.mode = TM.app.settings.mode;
                TM.set(this.header, this.title, this.star, this.badge, line(), this.modes, line(), this.detailsButton);
                TM.set(this.element, this.header, this.lostBar, this.changesBar, this.bar, this.locked, this.find, this.body);
            }
            this.setMode(this.mode, true);
        }

        // --- the note ---------------------------------------------------------------------------------------------

        mayWrite() { return TM.app.mayWrite() && !this.note.protected && !this.note.encrypted && !this.note.trashed; }
        mayWriteDetails() { return TM.app.mayWrite() && !this.note.protected && !this.note.trashed; }
        isDirty() { return !this.isClosed && Boolean(this.note) && (this.isTitleDirty() || this.isTextDirty()); }
        /** Whether anything of the user is not stored yet, here or in a note that this tab has shown before. */
        isUnsaved() { return this.isDirty() || this.changes.length > 0; }
        isTitleDirty() { return this.mayWriteDetails() && this.title.value.trim() !== '' && this.title.value.trim() !== this.note.title; }
        isTextDirty() { return this.mayWrite() && this.editor.value !== this.note.content; }

        /** What the server has now. What the user is writing stays, except for the parts in @p given; true: all of them. */
        take(note, given = []) {
            const before = this.note, isTyped = (part, isDirty) => given !== true && !given.includes(part) && Boolean(before) && isDirty;
            const titleTyped = isTyped('title', before && this.isTitleDirty()), textTyped = isTyped('content', before && this.isTextDirty());
            // Something else was written there at the same place. What is typed was made for the note of before, so that one stays
            // its base, and storing it finds out about the other and asks.
            const base = {};
            if (titleTyped && note.title !== before.title && note.title !== this.title.value.trim()) base.title = before.title;
            if (textTyped && note.content !== before.content && note.content !== this.editor.value) base.content = before.content;
            if (Object.keys(base).length) note = {...note, ...base, revision: before.revision};
            this.note = note;
            ++this.takes;
            // A blank at the end is the beginning of the next word.
            if (!titleTyped && (document.activeElement === this.title ? this.title.value.trim() : this.title.value) !== note.title) this.title.value = note.title;
            const text = note.content || '';
            if (!textTyped && this.editor.value !== text) {
                // The caret stays at its letters if only something behind or before it is different.
                const {selectionStart: from, selectionEnd: to, scrollTop} = this.editor, before = this.editor.value;
                let same = 0;
                while (same < before.length && same < text.length && before[same] === text[same]) ++same;
                const moved = at => Math.max(0, at <= same ? at : Math.max(same, at + text.length - before.length));
                this.editor.value = text;
                this.editor.setSelectionRange(moved(from), moved(to));
                this.editor.scrollTop = scrollTop;
                this.places = null;
            }
            this.editor.readOnly = !this.mayWrite();
            this.title.readOnly = !this.mayWriteDetails();
            this.star.textContent = note.favorite ? '★' : '☆';
            this.star.classList.toggle('selected', note.favorite);
            this.star.disabled = !this.mayWriteDetails();
            TM.set(this.badge, note.protected ? [TM.lock(), 'Protected'] : note.encrypted ? '🔑 Encrypted' : note.trashed ? 'In the trash' : TM.app.mayWrite() ? '' : 'Reads only');
            this.badge.title = note.protected ? 'Nothing of it can be changed. Tree MD itself can take the protection away.' : '';
            this.bar.classList.toggle('disabled', !this.mayWrite());
            TM.set(this.locked, note.encrypted && [h('b', 'This note is encrypted.'), ' Its text can be read in Tree MD itself only.']);
            this.locked.hidden = this.body.classList.contains('unused') || !note.encrypted;
            this.element.classList.toggle('is-encrypted', note.encrypted);
            this.buildDetails();
            this.render();
            this.told();
        }
        told() { if (TM.app.shell) TM.app.shell.pageChanged(this); }

        /** Whether the note @p id is still the one that is shown here. To be asked after every wait. */
        shows(id) { return !this.isClosed && this.noteId === id; }
        /** Shows another note. False if what is written in this one could not be stored; then it stays. Null if the user wants yet another one by now. */
        go(id) {
            return this.leaveFor(id, () => {
                this.past.splice(this.at + 1, Infinity, id);
                this.at = this.past.length - 1;
            });
        }
        /** The same for one that was shown before, or after it. */
        travel(by) {
            const at = this.at + by;
            return this.leaveFor(this.past[at], () => { this.at = at; });
        }
        /** A property counts as written when its field is left. */
        leaveDetails() {
            if (this.details.contains(document.activeElement)) document.activeElement.blur();
            this.takeProperty();
        }
        async leaveFor(id, step) {
            const number = ++this.steps;
            this.leaveDetails();
            const note = await TM.api.get('/notes/' + id);
            const isStored = await this.save();
            if (this.isClosed || number !== this.steps) return null;
            if (!isStored) return false;
            step();
            this.enter(note);
            this.showChanges(); // they are of another note now
            return true;
        }
        enter(note) {
            this.closeFind();
            this.closeSuggestions();
            this.regain();
            this.take(note, true);
            this.editor.setSelectionRange(0, 0);
            this.editor.scrollTop = 0;
            this.previewBox.scrollTop = 0;
        }
        async refresh() {
            const id = this.noteId, takes = this.takes;
            const note = await TM.api.get('/notes/' + id).catch(error => {
                if (error instanceof TM.ApiError && error.status === 404) return null;
                throw error;
            });
            if (this.isClosed || id !== this.noteId || this.saving || takes !== this.takes) return; // it is older than what is here
            const lost = this.lossIn(note);
            if (lost) return this.cutOff(lost);
            const isBack = Boolean(this.lost);
            this.regain();
            if (!note || note.trashed && !this.note.trashed) return TM.app.takeOut(this);
            if (isBack) this.saveSoon();
            // What is typed was made for the text of before: saving finds out whether both can stand.
            if (this.isTextDirty() && note.content !== this.note.content || this.isTitleDirty() && note.title !== this.note.title) return;
            if (note.revision !== this.note.revision || note.favorite !== this.note.favorite || note.protected !== this.note.protected || note.path !== this.note.path || JSON.stringify([note.attachments, note.linked_from]) !== JSON.stringify([this.note.attachments, this.note.linked_from])) this.take(note);
            else this.buildDetails();
        }

        // --- what has no place any more ---------------------------------------------------------------------------

        /** Why what is written here cannot be stored in the note as it is now (null: there is none); '' if it can, or if nothing is written. */
        lossIn(note) {
            if (!this.isDirty() && !this.changes.some(each => each.id === this.noteId)) return '';
            return !note ? 'removed' : note.trashed ? 'trashed' : note.protected ? 'protected' : note.encrypted && this.isTextDirty() ? 'encrypted' : '';
        }
        /** The note was thrown away or closed elsewhere while something is written here. It stays, and the user says what becomes of it. */
        cutOff(why) {
            this.saveSoon.cancel();
            this.saveLater.cancel();
            if (this.lost === why) return;
            this.lost = why;
            const isGone = why === 'trashed' || why === 'removed';
            TM.set(this.lostBar, h('b', {trashed: 'This note was moved to the trash elsewhere.', removed: 'This note was removed elsewhere.', protected: 'This note was protected elsewhere.', encrypted: 'This note was encrypted elsewhere.'}[why]),
                h('span', ' What you have written since then is not stored.'),
                h('div.line.wrap', isGone && TM.button(why === 'trashed' ? 'Restore the note' : 'Make a new note of it', () => this.bringBack()),
                    TM.button('Copy the text', async () => { await TM.copy(this.editor.value); TM.app.status('The text is in the clipboard.'); }),
                    TM.button(isGone ? 'Close without saving' : 'Drop what I wrote', () => this.giveUp())));
            this.lostBar.hidden = false;
            this.told();
        }
        regain() {
            this.lost = '';
            this.lostBar.hidden = true;
        }
        async bringBack() {
            if (this.isComingBack) return;
            this.isComingBack = true;
            await TM.app.act(async () => {
                if (this.lost === 'trashed') {
                    await TM.api.post(`/notes/${this.noteId}/restore`);
                    this.regain();
                    await this.save(); // asks if the text has changed, too
                    this.tryAgain(each => each.id === this.noteId);
                } else {
                    const {tree, tags, aliases, properties, favorite} = this.note;
                    const made = await TM.api.post(`/trees/${tree}/notes`, {title: this.title.value.trim() || this.note.title, content: this.editor.value, tags, aliases, properties, favorite});
                    if (this.isClosed) return;
                    this.regain();
                    const before = this.noteId;
                    this.past[this.at] = made.id;
                    this.note = made; // what was typed since the text was sent belongs to it, too
                    this.take(made);
                    if (this.isDirty()) this.saveSoon();
                    for (const each of this.changes) if (each.id === before) each.id = made.id;
                    this.tryAgain(each => each.id === made.id);
                    if (TM.app.current() === this) TM.app.shown(this);
                }
            });
            this.isComingBack = false;
        }
        async giveUp() {
            this.drop(each => each.id === this.noteId);
            // The tab may still hold something of a note that it has shown before.
            if (this.lost === 'trashed' || this.lost === 'removed') return this.changes.length ? this.tellUnsaved() : TM.app.closePage(this, true);
            await TM.app.attempt(async () => {
                const note = await TM.api.get('/notes/' + this.noteId);
                this.regain();
                this.take(note, true);
            });
        }

        // --- storing ----------------------------------------------------------------------------------------------

        edited() {
            this.places = null;
            this.renderSoon();
            this.saveSoon();
            this.told();
        }
        /** Stores until nothing is left, also of what is typed while the server takes its time. Only then may the note be left. False if that was not possible. */
        async save() {
            do if (!await this.saveOnce()) return false;
            while (this.isDirty());
            return true;
        }
        /** Stores everything, also tags, aliases and properties: before the tab goes away. False if that was not possible. */
        async finish() {
            do {
                if (!await this.save()) return false;
                if (!this.changes.length) continue;
                await this.tryAgain();
                if (this.changes.length) return this.tellUnsaved();
            } while (this.isUnsaved());
            return true;
        }
        tellUnsaved() {
            TM.app.status(`Not saved yet: ${this.changes.map(each => each.name).join(', ')}.`);
            return false;
        }
        /** Stores what is there now. Something may have been typed by the time this is true; it is stored a little later. */
        async saveOnce() {
            this.saveSoon.cancel();
            this.saveLater.cancel();
            while (this.saving) if (!await this.saving && this.failed) return false; // the user was told or asked just now
            if (!this.isDirty()) return true;
            if (this.lost) {
                TM.app.status(`Not saved: '${this.note.title}' ${{trashed: 'is in the trash', removed: 'is not there any more', protected: 'is protected', encrypted: 'is encrypted'}[this.lost]}.`);
                return false;
            }
            const wasAway = this.failed === 'away';
            this.failed = '';
            this.saving = this.store();
            try {
                const isStored = await this.saving;
                if (isStored && wasAway) TM.app.status('Saved now.');
                return isStored;
            } finally {
                this.saving = null;
                this.told();
                if (this.isDirty() && !this.isClosed) {
                    if (!this.failed) this.saveSoon(); // something was written meanwhile
                    else if (this.failed === 'away') this.saveLater();
                }
            }
        }
        async store() {
            const wanted = {};
            if (this.isTitleDirty()) wanted.title = this.title.value.trim();
            if (this.isTextDirty()) wanted.content = this.editor.value;
            try {
                let note;
                try {
                    note = await TM.api.patch('/notes/' + this.noteId, wanted, this.note.revision);
                } catch (error) {
                    if (!(error instanceof TM.ApiError) || error.status !== 412) throw error;
                    note = await this.settle(wanted);
                    if (!note) return !this.failed && (!this.isDirty() || this.store());
                }
                const isRenamed = wanted.title !== undefined && note.title !== this.note.title;
                // What was sent is the base for what is typed since then. Of the other parts nothing is known here: they may have
                // changed elsewhere, and take() has to see that.
                if (wanted.title !== undefined) {
                    if (this.title.value.trim() === wanted.title && wanted.title !== note.title) this.title.value = note.title;
                    this.note = {...this.note, title: note.title};
                }
                if (wanted.content !== undefined) this.note = {...this.note, content: wanted.content};
                this.take(note);
                if (isRenamed) {
                    await TM.app.attempt(() => TM.app.nameGiven(note.tree, note.title));
                    TM.app.refresh();
                }
                return true;
            } catch (error) {
                const lost = error instanceof TM.ApiError && {in_trash: 'trashed', protected: 'protected', encrypted: 'encrypted', not_found: 'removed'}[error.code];
                const isAway = error instanceof TM.ApiError && (error.status === 0 || error.status === 503);
                this.failed = lost ? 'lost' : isAway ? 'away' : 'refused';
                if (error instanceof TM.ApiError && error.status === 401) TM.app.signOut('The token is not known any more.');
                else if (lost) this.cutOff(lost);
                else TM.app.status(`Not saved${isAway ? ' yet, it will be tried again' : ''}: ${error.message}`);
                return false;
            }
        }
        /** The note has changed elsewhere since it was read. Gives the note as it is stored then, or null if the user wants it otherwise. */
        async settle(wanted) {
            const there = await TM.api.get('/notes/' + this.noteId);
            const lost = this.lossIn(there);
            if (lost) {
                this.failed = 'lost';
                this.cutOff(lost);
                return null;
            }
            // Another part of the note, such as a tag, does not matter to what is written here.
            const both = ['title', 'content'].filter(part => wanted[part] !== undefined && there[part] !== this.note[part] && there[part] !== wanted[part]);
            if (both.length) {
                const mine = await TM.dialog({title: 'Tree MD', header: `'${this.note.title}' was changed elsewhere while you were writing.`}, () =>
                    h('p.message', `Which ${both.includes('content') ? 'text' : 'title'} shall stay? If it is yours, the other one is kept in the history of the note.`), [['Mine', true, 'first'], ['The other one', false]]);
                if (mine === null) { this.failed = 'open'; return null; }
                if (!mine) { this.take(there, both); return null; }
            }
            try {
                return await TM.api.patch('/notes/' + this.noteId, wanted, there.revision);
            } catch (error) {
                if (!(error instanceof TM.ApiError) || error.status !== 412) throw error;
                return this.settle(wanted); // and once more
            }
        }

        // --- tags, aliases and properties -------------------------------------------------------------------------

        /**
         * Changes tags, aliases or properties of a note, one after the other, whatever is shown when the server answers. A change
         * is kept until it is stored or the user drops it.
         * @param change {id, title: of the note; name: what the user reads; key: a newer one with the same key takes its place;
         *     make: gets the note as it is and gives what is to be stored, or null if there is nothing (any more); done: gets the note as it is stored}
         */
        change(change) {
            if (change.key) this.drop(each => each.id === change.id && each.key === change.key);
            this.changes.push({...change, why: ''});
            return this.tryAgain(() => false);
        }
        drop(which) {
            this.changes = this.changes.filter(each => each.isRunning || !which(each));
            this.showChanges();
        }
        /** Stores what waits, and of what could not be stored that which is meant. Done when all of it was tried. */
        tryAgain(which = () => true) {
            for (const each of this.changes) if (!each.isRunning && which(each)) each.why = '';
            this.changing = this.changing || this.storeChanges();
            return this.changing;
        }
        async storeChanges() {
            await null; // so that what has called this knows it first
            this.changeLater.cancel();
            const next = () => this.changes.find(each => !each.why);
            while (next()) {
                let isStored = false;
                for (let change; (change = next());) {
                    change.isRunning = true;
                    this.showChanges();
                    try {
                        const note = await this.storeChange(change);
                        this.changes = this.changes.filter(each => each !== change);
                        isStored = true;
                        if (note && change.done) await TM.app.attempt(() => change.done(note));
                    } catch (error) {
                        if (!(error instanceof TM.ApiError) && error.name !== 'Error') console.error(error);
                        change.why = error.message || 'That did not work.';
                        change.isAway = error instanceof TM.ApiError && (error.status === 0 || error.status === 503);
                        if (error instanceof TM.ApiError && error.status === 401 && !this.isClosed) TM.app.signOut('The token is not known any more.');
                    }
                    change.isRunning = false;
                    this.showChanges();
                }
                if (isStored) await TM.app.attempt(() => TM.app.refresh());
            }
            this.changing = null;
            if (this.changes.some(each => each.isAway) && !this.isClosed) this.changeLater();
            this.told();
        }
        async storeChange({id, make}) {
            let from = this.shows(id) ? this.note : await TM.api.get('/notes/' + id);
            for (let attempt = 0; ; ++attempt) {
                const {takes} = this, wanted = await make(from);
                if (!wanted) return null;
                try {
                    const note = await TM.api.patch('/notes/' + id, wanted, from.revision);
                    if (this.shows(id) && takes === this.takes) this.take(note); // else it is read anew
                    return note;
                } catch (error) {
                    if (!(error instanceof TM.ApiError) || error.status !== 412 || attempt === 3) throw error;
                    from = await TM.api.get('/notes/' + id); // the change is made anew from what is there now
                }
            }
        }
        /** What could not be stored stands above the text, also when another note is shown by now. */
        showChanges() {
            const failed = this.changes.filter(each => each.why);
            TM.set(this.changesBar, failed.map(each => h('div.line.wrap', h('span.grow', h('b', each.id === this.noteId ? 'Not saved yet: ' : `Not saved yet in '${each.title}': `), `${each.name}. ${each.why}`),
                TM.button('Try again', () => this.tryAgain(other => other === each)), TM.button('Drop', () => this.drop(other => other === each)))));
            this.changesBar.hidden = !failed.length;
            this.told();
        }

        /** The changes of one property. @p row {key, value} is what its fields were made for; it follows what is stored. */
        propertyChanges(note) {
            const change = (row, what, name, make, done) => this.change({id: note.id, title: note.title, key: what && `${what} ${row.key}`, name, make, done});
            const has = (now, key) => Object.hasOwn(now.properties, key);
            const ask = async (header, text, mine, other) => {
                const answer = await TM.dialog({title: 'Tree MD', header}, () => h('p.message', text), [[mine, true, 'first'], [other, false]]);
                if (answer === null) throw new Error('It waits for your answer.');
                return answer;
            };
            /** Somebody else may have changed it since the fields were made. True if the user wants the own change all the same. */
            const mayGoOn = async (row, now, text, value) => {
                const there = now.properties[row.key];
                if (has(now, row.key) ? there === row.value || there === value : row.isGone) return true;
                const isMine = has(now, row.key) ? await ask(`The property '${row.key}' of '${note.title}' was changed elsewhere.`, `It is '${there}' now. ${text}`, 'Mine', 'The other one')
                    : await ask(`The property '${row.key}' of '${note.title}' was renamed or removed elsewhere.`, `${text} Shall it be there again?`, 'Add it again', 'Drop my change');
                if (isMine && has(now, row.key)) row.value = there; // it is known now, so it is asked again only if it changes once more
                else if (isMine) row.isGone = true;
                return isMine;
            };
            return {
                setValue: (row, value) => (value !== row.value || this.changes.some(each => each.id === note.id && each.key === `value ${row.key}`)) && change(row, 'value', `the property '${row.key}' = '${value}'`,
                    async now => await mayGoOn(row, now, `You have written '${value}'.`, value) ? {properties: {...now.properties, [row.key]: value}} : null,
                    () => Object.assign(row, {value, isGone: false})),
                rename: (row, name) => change(row, 'name', `the name '${name}' of the property '${row.key}'`, async now => {
                    if (has(now, name)) throw new Error(`There is a property '${name}' already.`); // its value must not go
                    if (!has(now, row.key) && !await mayGoOn(row, now, `You have named it '${name}'.`)) return null;
                    const all = Object.entries(now.properties);
                    return {properties: Object.fromEntries(has(now, row.key) ? all.map(([key, value]) => [key === row.key ? name : key, value]) : [...all, [name, row.value]])};
                }, () => Object.assign(row, {key: name, isGone: false})),
                remove: row => change(row, 'value', `the property '${row.key}' is to be removed`, async now => {
                    if (!has(now, row.key) || !await mayGoOn(row, now, 'You have removed it.')) return null;
                    return {properties: Object.fromEntries(Object.entries(now.properties).filter(([key]) => key !== row.key))};
                }),
                // As in the window, a property that is there already gets the new value; but only the one that the user has seen.
                add: (key, value) => {
                    let known = (this.shows(note.id) ? this.note : note).properties[key];
                    change({key}, '', `the property '${key}' = '${value}'`, async now => {
                        const there = now.properties[key];
                        if (has(now, key) && there === value) return null;
                        if (has(now, key) && there !== known && !await ask(`There is a property '${key}' of '${note.title}' already.`, `It is '${there}'. Shall it become '${value}'?`, 'Replace it', 'Leave it as it is')) return null;
                        known = there;
                        return {properties: {...now.properties, [key]: value}};
                    });
                }
            };
        }

        // --- how it is shown --------------------------------------------------------------------------------------

        setMode(mode, quiet) {
            this.mode = mode;
            this.body.dataset.mode = mode;
            this.element.dataset.mode = mode;
            for (const button of this.modes) button.classList.toggle('selected', button.dataset.mode === mode);
            this.places = null;
            if (!quiet && !this.isMobile) TM.app.saveSettings({mode});
            if (this.note) this.render();
        }
        cycle() {
            const all = this.isMobile ? ['source', 'preview'] : ['source', 'split', 'preview'];
            this.setMode(all[(all.indexOf(this.mode) + 1) % all.length]);
        }
        async render() {
            this.renderSoon.cancel();
            const {blocks} = await this.preview.show(this.editor.value).then(() => ({blocks: this.preview.element}), error => { TM.app.status(error.message); return {}; });
            if (!blocks) return;
            const outline = [...blocks.querySelectorAll('h1, h2, h3, h4, h5, h6')].map(each => ({level: Number(each.tagName[1]), text: each.textContent, offset: Number(each.dataset.offset || 0), element: each}));
            const isSame = JSON.stringify(outline.map(({level, text}) => [level, text])) === JSON.stringify(this.outline.map(({level, text}) => [level, text]));
            this.outline = outline;
            this.places = null;
            if (!isSame) this.buildContents();
        }
        /** Goes to a heading in what is shown. */
        goTo(heading) {
            if (this.mode !== 'source') heading.element.scrollIntoView({block: 'start'});
            if (this.mode !== 'preview') {
                const [{top}] = placesIn(this.editor, [heading.offset]);
                this.editor.scrollTop = top - 8;
                if (!this.isMobile) this.editor.focus();
                this.editor.setSelectionRange(heading.offset, heading.offset);
            }
        }
        /** The other side scrolls to the same place. */
        follow(from) {
            if (this.mode !== 'split' || (this.leader && this.leader !== from)) return;
            this.leader = from;
            clearTimeout(this.leaderEnds);
            this.leaderEnds = setTimeout(() => { this.leader = null; }, 150);
            cancelAnimationFrame(this.frame);
            this.frame = requestAnimationFrame(() => {
                if (!this.places) {
                    const blocks = [...this.preview.element.children].filter(each => each.dataset.offset !== undefined);
                    const tops = placesIn(this.editor, blocks.map(each => Number(each.dataset.offset)));
                    const pad = this.previewBox.getBoundingClientRect().top - this.previewBox.scrollTop;
                    this.places = [{source: 0, shown: 0}, ...blocks.map((each, i) => ({source: tops[i].top, shown: each.getBoundingClientRect().top - pad}))];
                    this.places.push({source: this.editor.scrollHeight, shown: this.previewBox.scrollHeight});
                }
                const [one, other, a, b] = from === 'editor' ? [this.editor, this.previewBox, 'source', 'shown'] : [this.previewBox, this.editor, 'shown', 'source'];
                const end = one.scrollHeight - one.clientHeight;
                if (one.scrollTop >= end - 1) { other.scrollTop = other.scrollHeight; return; }
                let i = 1;
                while (i < this.places.length - 1 && this.places[i][a] <= one.scrollTop) ++i;
                const low = this.places[i - 1], high = this.places[i], part = Math.max(0, Math.min(1, (one.scrollTop - low[a]) / Math.max(1, high[a] - low[a])));
                other.scrollTop = low[b] + part * (high[b] - low[b]);
            });
        }
        counts() {
            const text = this.editor.value;
            return this.note.encrypted ? '' : `${TM.plural((text.match(/[^ \t\n\r\f\v]+/g) || []).length, 'word')}, ${TM.plural([...text].length, 'character')}`;
        }
        focusTitle() { this.title.focus(); this.title.select(); }

        // --- what the preview asks --------------------------------------------------------------------------------

        attachment(name) { return this.note.attachments.find(file => file.name === name) || this.note.attachments.find(file => file.name.toLowerCase() === name.toLowerCase()); }
        async openAttachment(name) {
            const file = this.attachment(name);
            if (!file) return TM.app.status(`The note has no attachment '${name}'.`);
            await TM.app.attempt(async () => {
                if (TM.isPicture(file.name)) return TM.showPicture(await TM.api.picture(file.id, file.name));
                const address = URL.createObjectURL(await TM.api.file(file.id));
                h('a', {href: address, download: file.name}).click();
                setTimeout(() => URL.revokeObjectURL(address), 60000);
            });
        }
        openNote(target, notes, newTab) { TM.app.follow(target, notes, this.note, newTab); }
        /** Ticks a check box: @p mark is where the letter between the brackets is. */
        toggle(mark) {
            const letter = this.editor.value[mark];
            if (!this.mayWrite() || !/[ xX]/.test(letter) || this.preview.shown !== this.editor.value) return;
            this.editor.setRangeText(letter === ' ' ? 'x' : ' ', mark, mark + 1, 'preserve');
            this.edited();
            this.render();
        }

        // --- writing ----------------------------------------------------------------------------------------------

        key(event) {
            if (this.suggestions && this.suggestionKey(event)) return;
            if (this.mayWrite() && !event.isComposing && TM.editKey(this.editor, event)) event.preventDefault();
        }
        format(what) {
            if (!this.mayWrite()) return;
            if (this.mode === 'preview') this.setMode(this.isMobile ? 'source' : 'split');
            TM.format(this.editor, what);
        }
        insert(text) {
            if (!this.mayWrite()) return;
            if (this.mode === 'preview') this.setMode(this.isMobile ? 'source' : 'split');
            TM.insert(this.editor, text);
        }
        async attach(files, isWritten) {
            if (!this.mayWrite() || !files.length) return;
            const {id, title} = this.note, left = [];
            await this.save();
            await TM.app.act(async () => {
                for (const file of files) {
                    if (file.size > 64 * 1024 * 1024) throw new Error(`'${file.name}' has more than 64 MB.`);
                    const response = await TM.api.raw('POST', `/notes/${id}/attachments?name=${encodeURIComponent(file.name)}`, {body: await file.arrayBuffer()});
                    const made = await response.json();
                    if (!this.shows(id)) { left.push(made.name); continue; } // another text is here now
                    if (!this.note.attachments.some(each => each.id === made.id)) this.note.attachments.push(made);
                    if (isWritten) this.insert(`![[${made.name}]]`);
                }
            });
            if (left.length) TM.app.status(`${left.join(', ')}: attached to '${title}'${isWritten ? ', but not written into its text, as you had left it' : ''}.`);
        }
        chooseFiles(isWritten) {
            const input = h('input', {type: 'file', multiple: true, onchange: () => this.attach([...input.files], isWritten)});
            input.click();
        }
        async paste(event) {
            const data = event.clipboardData, files = [...data.files];
            if (!this.mayWrite() || this.pastesPlain) return;
            const html = data.getData('text/html');
            if (files.length && !html) {
                event.preventDefault();
                const now = new Date(), stamp = `${TM.dayOf(now)}-${TM.pad(now.getHours())}${TM.pad(now.getMinutes())}${TM.pad(now.getSeconds())}`;
                return this.attach(files.map(file => file.name === 'image.png' ? new File([file], `picture-${stamp}.png`, {type: file.type}) : file), true);
            }
            if (!html || TM.isInCode(this.editor.value, this.editor.selectionStart)) return;
            event.preventDefault();
            const plain = data.getData('text/plain'), id = this.noteId;
            const {text} = await TM.api.post('/markdown', {html}).catch(() => ({text: null}));
            if (!this.shows(id) || !this.mayWrite()) return TM.app.status('Nothing was pasted, as the note was left before.');
            TM.insert(this.editor, text === null || text === undefined ? plain : text.replace(/\n+$/, ''));
        }

        // --- suggestions after "[[" -------------------------------------------------------------------------------

        async suggest() {
            const {value, selectionStart: at, selectionEnd} = this.editor, line = value.slice(value.lastIndexOf('\n', at - 1) + 1, at), typed = /(!?)\[\[([^[\]|]*)$/.exec(line);
            const number = this.suggesting = (this.suggesting || 0) + 1;
            if (!typed || at !== selectionEnd || TM.isInCode(value, at) || !this.mayWrite()) return this.closeSuggestions();
            const begin = at - typed[2].length;
            let rows;
            if (typed[1]) rows = this.note.attachments.filter(file => TM.key(file.name).includes(TM.key(typed[2]))).slice(0, 8).map(file => ({text: file.name, detail: TM.size(file.size), link: `[[${file.name}]]`}));
            else {
                const [{notes}, {wanted}] = await Promise.all([TM.api.get('/notes', {find: typed[2], limit: 9}), typed[2].trim() ? TM.api.get(`/trees/${this.note.tree}/wanted`) : {wanted: []}]).catch(() => [{notes: []}, {wanted: []}]);
                rows = notes.filter(note => note.id !== this.noteId).slice(0, 8).map(note => ({text: note.alias ? `${note.title}  (${note.alias})` : note.title, detail: note.path, link: note.link}));
                for (const each of wanted) if (!each.exists && rows.length < 10 && TM.key(each.title).includes(TM.key(typed[2]))) rows.push({text: each.title, detail: 'a wanted note', link: `[[${each.title}]]`});
            }
            if (number !== this.suggesting || this.editor.selectionStart !== at) return;
            if (!rows.length) return this.closeSuggestions();
            if (!this.suggestions) document.body.append(this.suggestions = h('div.completion'));
            Object.assign(this.suggestions, {rows, begin, chosen: 0});
            TM.set(this.suggestions, rows.map((row, index) => h('div.completion-row', {onpointerdown: event => { event.preventDefault(); this.choose(index); }}, h('span', row.text), h('span.dim.small', row.detail))));
            this.suggestions.children[0].classList.add('completion-chosen');
            const [place] = placesIn(this.editor, [begin]), box = this.editor.getBoundingClientRect(), own = this.suggestions.getBoundingClientRect();
            const y = box.top + place.top - this.editor.scrollTop + place.height;
            this.suggestions.style.left = Math.max(4, Math.min(box.left + place.left, innerWidth - own.width - 6)) + 'px';
            this.suggestions.style.top = (y + own.height > innerHeight ? Math.max(4, y - own.height - place.height - 4) : y + 2) + 'px';
        }
        suggestionKey(event) {
            const {rows, chosen, children} = this.suggestions, step = {ArrowDown: 1, ArrowUp: -1}[event.key];
            if (step) {
                children[chosen].classList.remove('completion-chosen');
                this.suggestions.chosen = (chosen + step + rows.length) % rows.length;
                children[this.suggestions.chosen].classList.add('completion-chosen');
            } else if ((event.key === 'Enter' || event.key === 'Tab') && !event.shiftKey && !event.ctrlKey) this.choose(chosen);
            else if (event.key === 'Escape') this.closeSuggestions();
            else return false;
            event.preventDefault();
            event.stopPropagation();
            return true;
        }
        choose(index) {
            const {rows, begin} = this.suggestions, {value, selectionStart: at} = this.editor;
            const isClosed = value.slice(at, at + 2) === ']]';
            this.closeSuggestions();
            TM.replaceText(this.editor, begin - 2, at + (isClosed ? 2 : 0), rows[index].link);
            this.closeSuggestions();
        }
        closeSuggestions() {
            if (this.suggestions) this.suggestions.remove();
            this.suggestions = null;
            this.suggesting = (this.suggesting || 0) + 1;
        }

        // --- finding ----------------------------------------------------------------------------------------------

        findBar() {
            const go = forward => {
                const text = TM.key(field.value), all = TM.key(this.editor.value);
                if (!text) return;
                // Letters with accents may be of another length without them; then only the case does not matter.
                const [here, wanted] = all.length === this.editor.value.length ? [all, text] : [this.editor.value.toLowerCase(), field.value.toLowerCase()];
                const matches = [];
                for (let at = here.indexOf(wanted); at >= 0; at = here.indexOf(wanted, at + wanted.length)) matches.push(at);
                if (!matches.length) { state.textContent = 'Nothing found'; return; }
                const {selectionStart: from, selectionEnd: to} = this.editor;
                let index = forward ? matches.findIndex(at => at >= to) : matches.findLastIndex(at => at < from);
                if (index < 0) index = forward ? 0 : matches.length - 1;
                if (this.mode === 'preview') this.setMode(this.isMobile ? 'source' : 'split');
                this.editor.setSelectionRange(matches[index], matches[index] + wanted.length);
                const [{top}] = placesIn(this.editor, [matches[index]]);
                this.editor.scrollTop = top - this.editor.clientHeight / 3;
                this.editor.classList.add('shows-find');
                state.textContent = `${index + 1} of ${matches.length}`;
            };
            const field = this.findField = TM.field('', 'Find in this note', {onkeydown: event => {
                if (event.key === 'Enter') go(!event.shiftKey);
                else if (event.key === 'Escape') { this.closeFind(); this.editor.focus(); }
                else return;
                event.preventDefault();
                event.stopPropagation();
            }});
            const state = h('span.dim');
            return h('div.find-bar', {hidden: true}, h('span', 'Find:'), field, TM.tool('Previous', 'The match before (Shift+Enter)', () => go(false)), TM.tool('Next', 'The next match (Enter)', () => go(true)), state, TM.spring(),
                TM.tool('✕', 'Close (Esc)', () => this.closeFind()));
        }
        showFind() {
            this.find.hidden = false;
            const chosen = this.editor.value.slice(this.editor.selectionStart, this.editor.selectionEnd);
            if (chosen && !chosen.includes('\n')) this.findField.value = chosen;
            this.findField.focus();
            this.findField.select();
        }
        closeFind() {
            this.find.hidden = true;
            this.editor.classList.remove('shows-find');
        }

        // --- the details ------------------------------------------------------------------------------------------

        buildContents() {
            if (!this.contents) return;
            TM.set(this.contents, this.outline.length > 0 && [h('div.side-heading', 'Contents'), this.outline.map(heading =>
                h('button.link-button.contents-row', {type: 'button', style: {paddingLeft: (heading.level - 1) * 12 + 'px'}, onclick: () => { if (this.isMobile) TM.mobile.closeSheet(); this.goTo(heading); }}, heading.text))]);
        }
        buildDetails() {
            const {note} = this, may = this.mayWriteDetails();
            // What is being typed there stays, as long as it is the same note.
            const isSame = this.detailsOf === note.id, present = document.activeElement;
            if (isSame && this.details.contains(present) && present.matches('input[type=text]') && (present.value || present.dataset.key)) return;
            const drafts = isSame ? [...this.details.querySelectorAll('input[data-draft]')].filter(each => each.value).map(each => [each.dataset.draft, each.value]) : [];
            this.detailsOf = note.id;
            // They are of this note, also when a field tells of them after another one is shown.
            const change = (name, make, done) => this.change({id: note.id, title: note.title, name, make, done});
            const heading = (text, ...more) => h('div.side-line', h('span.side-heading', text), more);
            const chip = (text, tip, action, remove) => h('span.tag-chip', h('button.chip-text', {type: 'button', title: tip, onclick: action}, text), may && h('button.chip-remove', {type: 'button', title: 'Remove', onclick: remove}, '✕'));
            const adder = (name, placeholder, add) => may && TM.field('', placeholder, {data: {draft: name}, onkeydown: event => {
                const text = event.target.value.trim();
                if (event.key !== 'Enter' || !text) return;
                event.preventDefault();
                event.target.value = '';
                add(text);
            }});
            this.contents = h('div');
            this.tasks = h('div');
            const names = Object.entries(note.properties);
            const properties = this.propertyChanges(note);
            const property = ([key, value]) => {
                const row = {key, value};
                const rename = event => {
                    const name = event.target.value.trim(), isTaken = name !== row.key && Object.hasOwn((this.shows(note.id) ? this.note : note).properties, name);
                    if (name && name !== row.key && !isTaken) return properties.rename(row, name);
                    event.target.value = row.key;
                    if (isTaken) TM.app.status(`There is a property '${name}' already.`);
                };
                return h('div.property', TM.field(key, 'Key', {readOnly: !may, onchange: rename, data: {key}}),
                    TM.field(value, 'Value', {readOnly: !may, onchange: event => properties.setValue(row, event.target.value), data: {key}}), may && h('button.chip-remove', {type: 'button', title: 'Remove', onclick: () => properties.remove(row)}, '✕'));
            };
            const newKey = TM.field('', 'Key', {data: {draft: 'key'}}), newValue = TM.field('', 'Value', {data: {draft: 'value'}});
            const takeNew = () => {
                const [key, value] = [newKey.value.trim(), newValue.value];
                newKey.value = newValue.value = '';
                properties.add(key, value);
            };
            // Without Enter it counts when both are there, as in the window.
            this.takeProperty = () => { if (may && newKey.value.trim() && newValue.value) takeNew(); };
            const addProperty = event => {
                if (event.key !== 'Enter' || !newKey.value.trim()) return;
                event.preventDefault();
                takeNew();
            };
            newKey.addEventListener('keydown', addProperty);
            newValue.addEventListener('keydown', addProperty);
            TM.set(this.details,
                this.contents,
                heading('Tasks', TM.app.mayWrite() && !note.trashed && [TM.tool('+ Task', 'New task for this note', () => TM.command('newNoteTask', note.id)), TM.tool('+ Reminder', 'Bring this note back to mind after some days (Ctrl+Shift+Y)', () => TM.command('newReminder', note.id))]),
                this.tasks,
                heading('Tags'),
                note.tags.length > 0 && h('div.chips', note.tags.map(tag => chip(tag, 'Show the notes with this tag', () => TM.command('showTag', tag), () => change(`the tag '${tag}' is to be removed`, now => ({tags: now.tags.filter(each => each !== tag)}))))),
                adder('tag', 'Add a tag', tag => change(`the tag '${tag}'`, now => ({tags: [...now.tags, tag]}))),
                heading('Aliases'),
                note.aliases.length > 0 && h('div.chips', note.aliases.map(alias => chip(alias, `[[${alias}]] leads to this note, too`, () => {}, () => change(`the alias '${alias}' is to be removed`, now => ({aliases: now.aliases.filter(each => each !== alias)}))))),
                adder('alias', 'Add another name', alias => change(`the alias '${alias}'`, now => ({aliases: [...now.aliases, alias]}), stored => stored.aliases.includes(alias) && TM.app.nameGiven(stored.tree, alias))),
                heading('Properties'),
                names.map(property),
                may && h('div.property', newKey, newValue),
                heading('Attachments', this.mayWrite() && TM.tool('Attach…', 'Copy files into the vault as attachments of this note', () => this.chooseFiles(false))),
                note.attachments.length ? note.attachments.map(file => h('div.side-row', h('button.link-button', {type: 'button', title: `${file.name}\n${TM.size(file.size)}`, disabled: note.encrypted, onclick: () => this.openAttachment(file.name)}, file.name),
                    this.mayWrite() && TM.tool('Insert', 'Write this attachment into the text', () => this.insert(`![[${file.name}]]`)))) : h('div.dim.small', this.mayWrite() ? 'Drop files here or on the text.' : 'None'),
                heading('Linked from'),
                note.linked_from.length ? note.linked_from.map(each => h('button.link-button.block', {type: 'button', onclick: event => TM.app.openNote(each.id, {newTab: event.ctrlKey})}, each.title)) : h('div.dim.small', 'No other note links here.'),
                heading('Note', !note.encrypted && TM.tool('History', 'Earlier states of this note (Ctrl+Shift+H)', () => TM.command('history', note.id)), TM.tool('Copy link', 'Copy a link to this note, to paste it into another note', () => TM.command('copyLink', note.id))),
                h('div.dim.small', 'Created ' + TM.time(note.created)), h('div.dim.small', 'Changed ' + TM.time(note.updated)), h('div.dim.small.uuid', {title: 'The identifier of this note; it never changes'}, note.id));
            this.details.ondragover = event => { if (event.dataTransfer.types.includes('Files')) event.preventDefault(); };
            this.details.ondrop = event => { if (event.dataTransfer.files.length) { event.preventDefault(); this.attach([...event.dataTransfer.files], false); } };
            for (const [name, value] of drafts) {
                const field = this.details.querySelector(`input[data-draft="${name}"]`);
                if (field) field.value = value;
            }
            this.buildContents();
            this.loadTasks();
        }
        async loadTasks() {
            const holder = this.tasks, id = this.noteId;
            try {
                const [{tasks}, {reminders}] = await Promise.all([TM.api.get('/tasks', {note: id, done: 'true'}), TM.api.get(`/notes/${id}/reminders`)]);
                if (holder !== this.tasks) return;
                TM.set(holder, tasks.map(task => TM.taskRow(task, false)), reminders.map(reminder => TM.reminderRow(reminder, false)));
            } catch { /* it is only less to see */ }
        }

        close() {
            this.isClosed = true;
            this.changes = [];
            this.changeLater.cancel();
            this.renderSoon.cancel();
            this.saveSoon.cancel();
            this.saveLater.cancel();
            this.closeSuggestions();
            this.element.remove();
            this.details.remove();
        }
    };
}

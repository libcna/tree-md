'use strict';
/* Changes of tags, aliases and properties on their way to the server. They belong to their notes and not to a tab: a tab may be
   closed, or show another note, before the server has answered. Each one is kept until it is stored or the user drops it. */
{
    const {h} = TM;
    const isOfProperty = change => change.what === 'value' || change.what === 'name';

    const changes = TM.changes = {
        list: [],
        running: null,
        element: h('div.locked.lost', {role: 'alert', hidden: true}), // what could not be stored; the shells show it above the note
        later: TM.delayed(5000, () => changes.retry(each => each.isAway)),

        of(id) { return this.list.filter(each => each.id === id); },

        /**
         * Makes a change, after those that wait already.
         * @param change {id, title: of the note; name: what the user reads;
         *     what: 'tag', 'alias', or the 'value' or the 'name' of a property; row: {key}, which one, as the vault tells them apart; isRemoval: of it;
         *     make: gets the note as it is and gives what is to be stored, or null if there is nothing (any more);
         *     stored: before the page shows the note as it is stored; done: gets that note, after it; undone: the change does not count any more}
         */
        add(change) {
            const same = this.list.findLast(each => this.replaces(change, each));
            if (same && same.name === change.name && !same.isDropped) return this.retry(each => each === same);
            this.list = this.list.filter(each => each.isRunning || !this.replaces(change, each));
            this.list.push({...change, why: ''});
            return this.retry(() => false);
        },
        /**
         * Whether an older change means nothing any more after a newer one. It must not be tried again then, as it would take the
         * place of what the user wrote last. The keys are compared as they are now: a property may have got another name since.
         */
        replaces(newer, older) {
            return newer.id === older.id && newer.row.key === older.row.key
                && (newer.what === older.what || isOfProperty(newer) && isOfProperty(older) && Boolean(newer.isRemoval || older.isRemoval));
        },
        /** Whether it is still to be stored: neither dropped nor replaced. To be asked before everything that is sent. */
        isWanted(change) {
            const at = this.list.indexOf(change);
            return at >= 0 && !change.isDropped && !this.list.some((each, place) => place > at && this.replaces(each, change));
        },
        /** One that the server has already is only not tried again. */
        drop(which) {
            for (const each of this.list) if (each.isRunning && which(each)) each.isDropped = true;
            const gone = this.list.filter(each => !each.isRunning && which(each));
            this.list = this.list.filter(each => !gone.includes(each));
            for (const each of gone) this.undo(each);
            this.show();
            if (gone.length) TM.app.attempt(() => TM.app.refresh()); // what is there may be newer than what the page knows
        },
        /** The fields show again what is stored. */
        undo(change) {
            if (change.undone) change.undone();
            for (const page of TM.app.pages()) if (page.shows(change.id)) page.buildDetails();
        },
        clear() {
            this.list = [];
            this.later.cancel();
            this.show();
        },
        /** A note was made anew: what waits for the one of before is for this one now. */
        moveTo(from, to) { for (const each of this.list) if (each.id === from) each.id = to; },

        /** Stores what waits, and of what could not be stored that which is meant. Done when all of it was tried. */
        retry(which = () => true) {
            for (const each of this.list) if (!each.isRunning && which(each)) each.why = '';
            this.running = this.running || this.run();
            return this.running;
        },
        /** True if nothing is left. */
        async finish() {
            if (this.list.length) await this.retry();
            if (this.list.length) TM.app.status(`Not saved yet: ${this.list.map(each => each.name).join(', ')}.`);
            return !this.list.length;
        },
        async run() {
            await null; // so that what has called this knows it first
            this.later.cancel();
            const next = () => this.list.find(each => !each.why);
            while (next()) {
                let isTold = false; // whether the pages have to read their notes anew
                for (let change; (change = next());) {
                    change.isRunning = true;
                    this.show();
                    try {
                        const note = await this.store(change);
                        this.list = this.list.filter(each => each !== change);
                        isTold = true;
                        if (note && change.done) await TM.app.attempt(() => change.done(note));
                        if (!note) this.undo(change);
                    } catch (error) {
                        if (!(error instanceof TM.ApiError) && error.name !== 'Error') console.error(error);
                        change.why = error.message || 'That did not work.';
                        change.isAway = error instanceof TM.ApiError && (error.status === 0 || error.status === 503);
                        if (error instanceof TM.ApiError && error.status === 401 && this.list.includes(change)) TM.app.signOut('The token is not known any more.');
                    }
                    change.isRunning = false;
                    if (!this.isWanted(change)) this.list = this.list.filter(each => each !== change); // it failed, and nobody misses it
                    this.show();
                }
                if (isTold) await TM.app.attempt(() => TM.app.refresh());
            }
            this.running = null;
            if (this.list.some(each => each.isAway)) this.later();
            this.show();
        },
        /** Gives the note as it is stored then, or null if there was nothing to store. */
        async store(change) {
            const {id} = change, open = TM.app.pages().find(page => page.shows(id));
            let from = open ? open.note : await TM.api.get('/notes/' + id);
            for (let attempt = 0; ; ++attempt) {
                if (!this.isWanted(change)) return null;
                const takes = open && open.takes, wanted = await change.make(from);
                if (!wanted || !this.isWanted(change)) return null; // or the user has left the vault meanwhile
                try {
                    const note = await TM.api.patch('/notes/' + id, wanted, from.revision, () => this.isWanted(change));
                    if (change.stored) change.stored();
                    if (open && open.shows(id) && takes === open.takes) open.take(note); // else it is read anew
                    return note;
                } catch (error) {
                    if (!(error instanceof TM.ApiError) || error.status !== 412 || attempt === 3) throw error;
                    from = await TM.api.get('/notes/' + id); // the change is made anew from what is there now
                }
            }
        },
        show() {
            const failed = this.list.filter(each => each.why);
            TM.set(this.element, failed.map(each => h('div.line.wrap', h('span.grow', h('b', `Not saved yet in '${each.title}': `), `${each.name}. ${each.why}`),
                TM.button('Try again', () => this.retry(other => other === each)), TM.button('Drop', () => this.drop(other => other === each)))));
            this.element.hidden = !failed.length;
            const page = TM.app.current();
            if (page) page.told();
        }
    };

    /**
     * The changes of the properties of a note. A row is {key, value}, what its fields were made for, which is what the user has
     * seen; and {keyField, valueField}. It follows what is stored. @c clean of a field is what stands in it if nothing is typed.
     */
    TM.propertyChanges = function (note) {
        const change = (row, what, name, make, more) => changes.add({id: note.id, title: note.title, what, row, name, make, ...more});
        const has = (now, key) => Object.hasOwn(now.properties, key);
        const ask = async (header, text, mine, other) => {
            const answer = await TM.dialog({title: 'Tree MD', header}, () => h('p.message', text), [[mine, true, 'first'], [other, false]]);
            if (answer === null) throw new Error('It waits for your answer.');
            return answer;
        };
        /** What the field shows if the change does not count, unless something else was typed there since. */
        const undone = (field, written) => () => { if (!field.isTouched && field.value.trim() === written.trim()) field.value = field.clean; };
        const knows = (row, change) => {
            Object.assign(row, change);
            if (row.keyField) for (const [what, field] of [['key', row.keyField], ['value', row.valueField]]) {
                Object.assign(field.dataset, {key: row.key, field: `${what} of ${row.key}`});
                if (!field.isTouched && field.value === field.clean && field.clean !== row[what]) field.value = row[what]; // the user may have written the one of before again
                field.clean = row[what];
            }
        };
        /** What is stored is known to everything that is about this property: changes that wait, and fields that were made meanwhile. */
        const follow = (row, change) => {
            const {key} = row, shown = TM.app.pages().filter(page => page.shows(note.id)).flatMap(page => page.rows);
            for (const each of new Set([row, ...shown, ...changes.of(note.id).filter(isOfProperty).map(other => other.row)])) {
                if (each.key === key && !(each.isNew && 'key' in change)) knows(each, change); // a new one has the name that the user gave it
            }
        };
        /** Somebody else may have changed it since the fields were made. True if the user wants the own change all the same. */
        const mayGoOn = async (row, now, text, value) => {
            const isThere = has(now, row.key), there = now.properties[row.key];
            if (isThere ? there === row.value || there === value : row.isGone) return true;
            const isMine = isThere ? await ask(`The property '${row.key}' of '${note.title}' was changed elsewhere.`, `It is '${there}' now. ${text}`, 'Mine', 'The other one')
                : await ask(`The property '${row.key}' of '${note.title}' was renamed or removed elsewhere.`, `${text} Shall it be there again?`, 'Add it again', 'Drop my change');
            if (isThere) knows(row, {value: there}); // so it is asked again only if it changes once more
            else row.isGone = true;
            return isMine;
        };
        const waits = (row, what) => changes.of(note.id).some(each => each.what === what && each.row.key === row.key);
        return {
            waits,
            setValue(row, value) {
                if (value === row.value && !waits(row, 'value')) return;
                change(row, 'value', `the property '${row.key}' = '${value}'`, async now => await mayGoOn(row, now, `You have written '${value}'.`, value) ? {properties: {...now.properties, [row.key]: value}} : null,
                    {stored: () => follow(row, {value, isGone: false}), undone: undone(row.valueField, value)});
            },
            rename(row, name) {
                if (name === row.key && !waits(row, 'name')) return;
                change(row, 'name', `the name '${name}' of the property '${row.key}'`, async now => {
                    if (name === row.key) return null; // it has it, or has it again
                    if (has(now, name)) throw new Error(`There is a property '${name}' already.`); // its value must not go
                    if (!has(now, row.key) && !await mayGoOn(row, now, `You have named it '${name}'.`)) return null;
                    const all = Object.entries(now.properties);
                    return {properties: Object.fromEntries(has(now, row.key) ? all.map(([key, value]) => [key === row.key ? name : key, value]) : [...all, [name, row.value]])};
                }, {stored: () => follow(row, {key: name, isGone: false}), undone: undone(row.keyField, name)});
            },
            remove(row) {
                change(row, 'value', `the property '${row.key}' is to be removed`, async now => {
                    if (!has(now, row.key) || !await mayGoOn(row, now, 'You have removed it.')) return null;
                    return {properties: Object.fromEntries(Object.entries(now.properties).filter(([key]) => key !== row.key))};
                }, {isRemoval: true});
            },
            /** As in the window, a property that is there already gets the new value; but only the one that the user has seen: @p known. */
            add(key, value, known) {
                const row = {key, value: known, isNew: true};
                change(row, 'value', `the property '${key}' = '${value}'`, async now => {
                    const there = now.properties[key];
                    if (has(now, key) && there === value) return null;
                    if (has(now, key) && there !== row.value && !await ask(`There is a property '${key}' of '${note.title}' already.`, `It is '${there}'. Shall it become '${value}'?`, 'Replace it', 'Leave it as it is')) return null;
                    row.value = there;
                    return {properties: {...now.properties, [key]: value}};
                }, {stored: () => follow(row, {value, isGone: false})});
            }
        };
    };
}

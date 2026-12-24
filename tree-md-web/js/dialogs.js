'use strict';
/* The dialogs that do not belong to one panel: choosing notes, icon and colour, history, trash, calendar, settings, keys. */
{
    const {h} = TM;

    /** Lets the user choose one of all notes by its title. Gives the note, or null. */
    TM.chooseNote = (header, title) => TM.pick(title || 'Notes', header, 'Open', async text => {
        const {notes} = await TM.api.get('/notes', {find: text, limit: 60}).catch(() => ({notes: []}));
        return notes.map(note => ({text: note.alias ? `${note.title}  (${note.alias})` : note.title, detail: note.path, value: note}));
    });

    TM.chooseLook = function (note) {
        const icon = TM.field(note.properties.icon || '', 'An emoji, or nothing', {oninput: () => show(), class: 'grow'}), color = TM.field(note.properties.color || '', 'A name, #rrggbb, or nothing', {oninput: () => show(), class: 'grow'});
        const sample = h('div.line.sample');
        const show = () => {
            const wrong = icon.value.trim() && !TM.isNoteIcon(icon.value) ? 'The icon is one emoji, or one or two letters.' : color.value.trim() && !TM.noteColor(color.value) ? 'This colour is not known.' : '';
            TM.set(sample, TM.noteMark(icon.value, color.value), h('span', note.title), wrong && h('span.dim', wrong));
        };
        show();
        const icons = '📁 📌 ⭐ ❗ ❓ ✅ 🚧 🔥 💡 📅 📖 📝 📚 🎓 💼 🏠 👪 👤 ❤️ 🎂 💰 🛒 🧾 🏦 🚗 ✈️ 🗺️ ⛰️ 🍽️ ☕ 🎵 🎬 🎮 ⚽ 💊 🩺 🐾 🌱 💻 🐛 🔧 ⚙️ 🔒 🌍 ✉️ 📞'.split(' ');
        return TM.dialog({title: 'Icon and colour', header: `How shall the tree show '${note.title}'?`}, () => [h('div.form', h('label', 'Icon'), h('div.line', icon, TM.tool('None', 'No icon', () => { icon.value = ''; show(); })), h('span'), h('div.icons', icons.map(each => TM.tool(each, '', () => { icon.value = each; show(); }))),
            h('label', 'Colour'), h('div.line', color, TM.tool('None', 'No colour', () => { color.value = ''; show(); })), h('span'), h('div.line.wrap', Object.entries(TM.COLORS).map(([name, value]) => TM.tool(h('span.dot.large', {style: {background: value}}), name, () => { color.value = name; show(); })))), sample],
        [['OK', () => ({icon: icon.value.trim(), color: color.value.trim()}), 'first'], ['Cancel', null]]);
    };

    TM.showHistory = async function (note) {
        const found = await TM.app.attempt(() => TM.api.get(`/notes/${note.id}/versions`));
        if (!found) return null;
        let chosen = null;
        const changes = h('div.diff'), whole = h('textarea.editor.whole', {readOnly: true, hidden: true}), list = h('div.pick-list.versions');
        const line = (text, kind) => h('div.diff-line', {class: 'diff-' + kind}, text);
        const showChanges = version => {
            const around = 3, most = 1500, rows = [];
            if (version.title !== note.title) rows.push(line('− Title: ' + version.title, 'removed'), line('+ Title: ' + note.title, 'added'));
            const shown = new Set();
            version.since.forEach(([kind], i) => { if (kind !== 'same') for (let j = Math.max(0, i - around); j <= i + around; ++j) shown.add(j); });
            let gap = false;
            for (const [i, [kind, text]] of version.since.entries()) {
                if (rows.length >= most) { rows.push(line('… and more', 'gap')); break; }
                if (!shown.has(i)) { if (!gap) rows.push(line('…', 'gap')); gap = true; continue; }
                gap = false;
                rows.push(line({same: '  ', removed: '− ', added: '+ '}[kind] + text, kind));
            }
            const isSame = version.title === note.title && version.since.every(([kind]) => kind === 'same');
            TM.set(changes, isSame ? line('This is the present state.', 'gap') : rows);
        };
        const choose = async version => {
            chosen = version;
            [...list.children].forEach((row, i) => row.classList.toggle('selected', found.versions[i] === version));
            const loaded = await TM.app.attempt(() => TM.api.get(`/notes/${note.id}/versions/${version.id}`));
            if (!loaded || chosen !== version) return;
            showChanges(loaded);
            whole.value = loaded.content;
        };
        TM.set(list, found.versions.map(version => h('div.pick-row', {onclick: () => choose(version)}, h('div', TM.time(version.written)), version.title !== note.title && h('div.dim.small', `'${version.title}'`))));
        if (!found.versions.length) list.append(h('div.dim.empty', 'No earlier states yet.'));
        else choose(found.versions[0]);
        const tabs = [['Changes since then', changes], ['The text then', whole]].map(([text, part]) => h('button.tab', {type: 'button', onclick: event => {
            changes.hidden = part !== changes;
            whole.hidden = part !== whole;
            tabs.forEach(tab => tab.classList.toggle('active', tab === event.currentTarget));
        }}, text));
        tabs[0].classList.add('active');
        const may = TM.app.mayWrite() && !note.protected && found.versions.length;
        return TM.dialog({title: 'History', header: `Earlier states of '${note.title}'`, wide: true, className: 'history'}, () => [h('div.history-parts', list, h('div.history-view', h('div.tabs', tabs), changes, whole)), note.protected && h('div.dim', 'The note is protected, so no version can be restored.')],
            [may && ['Restore this version', () => chosen ? chosen.id : undefined, 'first'], ['Close', null]].filter(Boolean));
    };

    TM.showTrash = async function () {
        let chosen = null;
        const list = h('div.pick-list');
        const update = async () => {
            const found = await TM.app.attempt(() => TM.api.get('/trash'));
            if (!found) return;
            chosen = found.notes[0] || null;
            const mark = () => [...list.children].forEach((row, i) => row.classList.toggle('selected', found.notes[i] === chosen));
            TM.set(list, found.notes.map(note => h('div.pick-row', {onclick: () => { chosen = note; mark(); }}, h('div.hit-title', note.title), h('div.dim.small', `From ${(TM.app.trees.find(tree => tree.id === note.tree) || {name: '?'}).name}`))));
            if (!found.notes.length) list.append(h('div.dim.empty', 'The trash is empty.'));
            mark();
        };
        await update();
        const restore = async () => {
            if (chosen && TM.app.mayWrite() && await TM.app.act(() => TM.api.post(`/notes/${chosen.id}/restore`))) await update();
            return undefined;
        };
        return TM.dialog({title: 'Trash', header: 'Deleted notes stay here until they are removed for good.', className: 'pick'}, () => [list, h('div.dim.small', 'Only Tree MD itself can remove them for good.')], [['Restore', restore], ['Close', null, 'first']]);
    };

    // --- the calendar ---------------------------------------------------------------------------------------------

    const WEEKDAYS = ['Monday', 'Tuesday', 'Wednesday', 'Thursday', 'Friday', 'Saturday', 'Sunday'];
    const MONTHS = ['January', 'February', 'March', 'April', 'May', 'June', 'July', 'August', 'September', 'October', 'November', 'December'];
    const weekdayOf = day => (TM.dateOf(day).getDay() + 6) % 7;

    /** Gives {note} or {day} when one is to be opened. */
    TM.showCalendar = function () {
        const {app} = TM;
        let chosen = app.today;
        return TM.dialog({title: 'Calendar', wide: true, className: 'calendar-dialog'}, done => {
            const month = h('span.calendar-month'), grid = h('div.calendar'), list = h('div.calendar-list');
            const sign = entry => entry.kind === 'note' ? '✎ ' : entry.kind === 'reminder' ? entry.time + ' ' : entry.done ? '✓ ' : entry.again ? '↻ ' : '• ';
            const styleOf = entry => entry.overdue ? 'overdue' : entry.done || entry.again ? 'dim' : entry.kind === 'reminder' ? 'calendar-reminder' : '';
            const choose = day => { if (day >= '1970-01-01' && day <= '2999-12-31') { chosen = day; show(); } };
            const show = async () => {
                const start = chosen.slice(0, 8) + '01', first = TM.addDays(start, -weekdayOf(start)), wanted = chosen;
                const found = await app.attempt(() => TM.api.get('/calendar', {from: first, to: TM.addDays(first, 41)}));
                if (!found || wanted !== chosen) return;
                month.textContent = `${MONTHS[Number(chosen.slice(5, 7)) - 1]} ${chosen.slice(0, 4)}`;
                TM.set(grid, WEEKDAYS.map(name => h('div.dim', name.slice(0, 3))), Array.from({length: 42}, (_, i) => {
                    const day = TM.addDays(first, i), entries = found.days[day] || [], lines = entries.slice(0, entries.length > 3 ? 2 : 3);
                    return h('div.calendar-day', {class: day === chosen ? 'calendar-chosen' : '', onclick: () => choose(day), ondblclick: () => done({day})},
                        h('span', {class: day === found.today ? 'calendar-today' : day.startsWith(chosen.slice(0, 7)) ? 'calendar-number' : 'dim'}, String(Number(day.slice(8)))),
                        lines.map(entry => h('div.small.one-line', {class: styleOf(entry)}, sign(entry) + (entry.kind === 'note' ? 'Note' : entry.text))), entries.length > 3 && h('div.dim.small', `… ${entries.length - 2} more`));
                }));
                const entries = found.days[chosen] || [], hasNote = entries.some(entry => entry.kind === 'note');
                TM.set(list, h('div.line', h('span.side-heading', `${WEEKDAYS[weekdayOf(chosen)]}, ${chosen}`), TM.spring(), (hasNote || app.mayWrite()) && TM.tool(hasNote ? 'Open the note' : 'Make the note', 'The note of this day (Enter, or a double click)', () => done({day: chosen})),
                    app.mayWrite() && TM.tool('+ Task', 'A task with this day as its deadline', async () => { await TM.editTask({title: '', deadline: chosen}); show(); })),
                entries.filter(entry => entry.kind !== 'note').map(entry => h('div.line', h('button.link-button', {type: 'button', onclick: async () => {
                    if (entry.kind !== 'task') return done({note: entry.note});
                    const task = await app.attempt(() => TM.api.get('/tasks/' + entry.task));
                    if (task) { await TM.editTask(task); show(); }
                }}, sign(entry) + entry.text), h('span.dim.small', entry.kind === 'reminder' ? 'reminder' : entry.done ? 'done' : entry.overdue ? 'overdue' : entry.again ? 'comes again' : 'deadline'))));
            };
            const sheet = h('div.calendar-sheet', {tabIndex: 0, autofocus: true, onkeydown: event => {
                const to = {ArrowLeft: () => TM.addDays(chosen, -1), ArrowRight: () => TM.addDays(chosen, 1), ArrowUp: () => TM.addDays(chosen, -7), ArrowDown: () => TM.addDays(chosen, 7), PageUp: () => TM.addMonths(chosen, -1), PageDown: () => TM.addMonths(chosen, 1), Home: () => app.today}[event.key];
                if (event.key === 'Enter' && event.target === sheet) done({day: chosen});
                else if (to) choose(to());
                else return;
                event.preventDefault();
            }}, h('div.line', TM.tool('◀', 'The month before (Page Up)', () => choose(TM.addMonths(chosen, -1))), TM.tool('▶', 'The next month (Page Down)', () => choose(TM.addMonths(chosen, 1))), TM.tool('Today', 'Home', () => choose(app.today)), month), grid, list);
            show();
            return sheet;
        });
    };

    // --- settings and keys ----------------------------------------------------------------------------------------

    TM.showSettings = async function () {
        const {app} = TM, before = {...app.settings};
        const number = (name, min, max, step = 1) => h('input.field.number', {type: 'number', min, max, step, value: app.settings[name], onchange: event => app.saveSettings({[name]: Math.max(min, Math.min(max, Number(event.target.value) || before[name]))})});
        const done = await TM.dialog({title: 'Settings', header: 'These are kept in this browser. The settings of Tree MD itself stay as they are.'}, () => h('div.form',
            h('label', 'Look'), TM.choice([['light', 'Light'], ['dark', 'Dark']], app.settings.dark ? 'dark' : 'light', value => app.saveSettings({dark: value === 'dark'})),
            h('label', 'Letters of the source'), number('sourceSize', 8, 40), h('label', 'Letters of the preview'), number('previewSize', 8, 40), h('label', 'Size of the interface (%)'), number('scale', 70, 300, 5),
            h('span'), TM.check('Show pictures of the web', app.settings.webPictures, webPictures => app.saveSettings({webPictures}))), [['OK', true, 'first'], ['Cancel', null]]);
        if (!done) app.saveSettings(before);
        app.pages().forEach(page => page.render());
    };

    TM.showKeys = () => TM.dialog({title: 'Keys', header: 'Keys of Tree MD', wide: true, className: 'keys'}, () => [h('div.dim', 'A browser keeps some keys for itself, so four of them are other ones than in the application itself: those with Alt+N, Alt+T and Alt+W.'), h('div.keys-table', [
        ['Alt+N, Alt+Shift+N', 'New note behind the selected one, below it'], ['Ctrl+Shift+D, Ctrl+Shift+U', 'Note of today, new note from a template'], ['Ctrl+P', 'Open a note by its title'], ['Ctrl+Shift+O', 'Go to a heading of the note'],
        ['Ctrl+Shift+F, Ctrl+F', 'Search all notes, find in the note'], ['Ctrl+Shift+W', 'The notes and their links as a picture (not in every browser)'], ['Ctrl+Shift+A', 'Quick note for the Inbox (not in every browser)'], ['Ctrl+Shift+C', 'Calendar (not in every browser)'],
        ['Tab, Shift+Tab', 'In a table: the next cell, the one before; else move the lines right or left'], ['Ctrl+Enter', 'In a table: a row below'], ['Alt+W', 'Close the tab'], ['Alt+1 to 9', 'A tab by its number'], ['Ctrl+click, middle click', 'Open in a new tab'],
        ['Alt+Left, Alt+Right', 'Back and forward; in the tree: change the level of the note'], ['Alt+Up, Alt+Down', 'Move the note among its siblings (in the tree)'], ['Ctrl+J', 'Recently opened notes; the one before is chosen already'], ['Ctrl+Shift+B', 'Show the note at the other side of the window, beside another one'],
        ['F2, F7, Delete', 'Rename, move elsewhere, move to the trash (in the tree)'], ['Ctrl+D, Ctrl+Shift+L', 'Favourite, copy a link to the note'], ['Ctrl+F9, F9', 'New task, show the tasks and reminders'], ['Ctrl+Shift+Y', 'Bring the note back to mind after some days'], ['Ctrl+Shift+H', 'History: earlier states of the note, and back to one of them'],
        ['Ctrl+E, F4, F6', 'Source, split, preview; details; tree or text'], ['Ctrl+,, F8', 'Settings; light or dark'], ['Ctrl+S', 'Save now (notes are saved by themselves too)'], ['Ctrl+Z, Ctrl+Y', 'Undo, redo'], ['Ctrl+V', 'Paste: a picture as an attachment, a part of a web page or a table as markdown'], ['Ctrl+Shift+V', 'Paste the plain text'],
        ['[[, ![[', 'Suggest notes to link to, attachments to show'], ['Ctrl+B, Ctrl+I, Ctrl+Shift+S, Ctrl+M', 'Bold, italic, strikethrough, code'], ['Ctrl+H, Ctrl+1 to 6, Ctrl+0', 'Next level of heading, heading of a level, none'], ['Ctrl+U, Ctrl+O, Alt+T, Ctrl+Shift+Q', 'Bullets, numbers, tasks, quotation'],
        ['Ctrl+K, Ctrl+L, Ctrl+Shift+I', 'Link to an address, to a note; attachment'], ['Ctrl+Shift+M, Ctrl+Shift+R', 'Code block, horizontal line']].map(([key, meaning]) => [h('b', key), h('span', meaning)]))]);
}

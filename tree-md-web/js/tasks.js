'use strict';
/* Tasks and reminders: their rows, their panel, the dialogs and the bar of what is due. */
{
    const {h} = TM;
    const days = count => TM.plural(count, 'day');

    TM.deadlineText = function (deadline) {
        const left = TM.daysBetween(TM.app.today, deadline);
        return left < 0 ? `${days(-left)} overdue (${deadline})` : left === 0 ? 'today' : left === 1 ? 'tomorrow' : `in ${days(left)} (${deadline})`;
    };

    TM.taskRow = function (task, withNote) {
        const {app} = TM, may = app.mayWrite();
        const box = h('input', {type: 'checkbox', checked: task.done, disabled: !may, title: task.repeat_days ? `Done; it comes again after ${days(task.repeat_days)}` : 'Done', onclick: event => {
            event.preventDefault();
            app.act(async () => {
                const now = await TM.api.post(`/tasks/${task.id}/${task.done ? 'reopen' : 'complete'}`);
                if (!task.done) app.status(now.done ? `'${task.title}' is done.` : `'${task.title}' comes again on ${now.deadline}.`);
            });
        }});
        const facts = h('div.task-facts',
            task.asap && !task.done && h('span.asap', 'ASAP'),
            task.done ? h('span.dim.small', 'done ' + TM.time(task.done_at)) : task.deadline && h('span.small', {class: task.overdue ? 'overdue' : task.deadline === app.today ? 'due-today' : 'dim'}, TM.deadlineText(task.deadline)),
            task.repeat_days > 0 && h('span.dim.small', '⟳ ' + days(task.repeat_days)),
            task.group && h('span.dim.small', '# ' + task.group),
            withNote && (task.note ? h('button.link-button.small', {type: 'button', title: 'Open the note', onclick: () => app.openNote(task.note)}, task.note_title) : h('span.dim.small', task.tree_name)));
        return h('div.task-row', {oncontextmenu: event => {
            event.preventDefault();
            TM.menu([{text: 'Edit…', action: () => TM.editTask(task)}, task.note && {text: 'Open the note', action: () => app.openNote(task.note)}, {text: 'Delete', disabled: !may, action: () => TM.command('deleteTask', task)}].filter(Boolean), {x: event.clientX, y: event.clientY});
        }}, box, h('div.task-text', h('button.task-title', {type: 'button', title: task.description, class: task.done ? 'task-done' : '', onclick: () => TM.editTask(task)}, task.title), facts.children.length > 0 && facts));
    };

    TM.reminderRow = function (reminder, withNote) {
        const when = (withNote ? '' : 'Reminder ') + TM.time(reminder.due) + (reminder.text ? ': ' + reminder.text : '');
        return h('div.reminder-row', {class: withNote ? 'task-row' : ''},
            h('div.task-text', withNote && h('button.task-title', {type: 'button', title: 'Open the note', onclick: () => TM.app.openNote(reminder.note)}, reminder.note_title), h('div.small.one-line', {title: when, class: reminder.is_due ? 'due-today' : withNote ? 'dim' : ''}, when)),
            TM.app.mayWrite() && h('button.chip-remove', {type: 'button', title: 'Delete the reminder', onclick: () => TM.app.act(() => TM.api.remove('/reminders/' + reminder.id))}, '✕'));
    };

    // --- the dialogs ----------------------------------------------------------------------------------------------

    /** 30, 60, … or any other number of days; 0 stands for never. */
    function daysChoice(offered, value) {
        const isOwn = !offered.includes(value);
        const own = h('input.field.number', {type: 'number', min: 1, max: 3650, value: value > 0 ? value : 14, hidden: !isOwn});
        const usual = TM.choice([...offered.map(each => [each, each === 0 ? 'Never' : days(each)]), ['own', 'Other…']], isOwn ? 'own' : value, chosen => { own.hidden = chosen !== 'own'; });
        return {node: h('div.line', usual, own), value: () => usual.value === 'own' ? Math.max(1, Math.min(3650, Math.round(Number(own.value)) || 1)) : Number(usual.value)};
    }

    /** Makes a task or changes one. @p after is done with it before the lists are read again. */
    TM.editTask = async function (task, after) {
        const {app} = TM, isNew = !task.id;
        if (!app.trees.length) return app.status('Make a tree first.');
        const {groups} = await app.attempt(() => TM.api.get('/tasks')) || {groups: []};
        let note = task.note ? {id: task.note, title: task.note_title} : null;
        const title = TM.field(task.title, '', {autofocus: true, class: 'grow'});
        const deadline = h('input.field', {type: 'date', value: task.deadline || ''});
        const setDay = day => () => { deadline.value = day; };
        const repeat = daysChoice([0, 30, 60, 90, 180, 360], task.repeat_days || 0);
        const group = TM.field(task.group, '', {list: 'groups'});
        group.setAttribute('list', 'groups');
        const asap = h('input', {type: 'checkbox', checked: task.asap});
        const tree = TM.choice(app.trees.map(each => [each.id, each.name]), task.tree || app.treeId);
        const noteName = h('span.one-line');
        const showNote = () => { noteName.textContent = note ? note.title : 'none'; tree.disabled = Boolean(note); };
        const description = h('textarea.field', {rows: 5, value: task.description || ''});
        showNote();
        const row = (name, ...content) => [h('label', name), h('div.line', content)];
        const made = await TM.dialog({title: 'Task', header: isNew ? 'New task' : 'Task'}, () => h('div.form',
            row('Title', title),
            row('Deadline', deadline, TM.tool('Today', '', setDay(app.today)), TM.tool('+7', 'In a week', setDay(TM.addDays(app.today, 7))), TM.tool('+30', 'In 30 days', setDay(TM.addDays(app.today, 30))), TM.tool('None', 'Without a deadline', setDay(''))),
            row('Repeats every', repeat.node),
            row('', h('label.check', asap, 'ASAP: as soon as possible')),
            row('Group', group, h('datalist', {id: 'groups'}, groups.map(each => h('option', {value: each})))),
            row('Tree', tree),
            row('Note', noteName, TM.tool('Choose…', 'Bind the task to a note', async () => { const chosen = await TM.chooseNote('Which note does the task belong to?'); if (chosen) { note = chosen; tree.value = chosen.tree; showNote(); } }), TM.tool('None', 'Only the tree', () => { note = null; showNote(); })),
            row('Description', description)),
        [[isNew ? 'Create' : 'Save', () => title.value.trim() ? {title: title.value.trim(), deadline: deadline.value || null, repeat_days: repeat.value(), asap: asap.checked, group: group.value.trim(), description: description.value, ...(note ? {note: note.id} : {tree: tree.value})} : undefined, app.mayWrite() ? 'first' : ''], ['Cancel', null]]);
        if (!made) return;
        await app.act(async () => {
            await (isNew ? TM.api.post('/tasks', made) : TM.api.patch('/tasks/' + task.id, made));
            if (after) await after();
        });
    };

    TM.newReminder = async function (note) {
        const when = daysChoice([1, 3, 7, 14, 30, 60, 90, 180, 360], 14), text = TM.field('', 'Why? (not needed)', {class: 'grow'});
        const made = await TM.dialog({title: 'Reminder', header: `Remind me of '${note.title}'`}, () => h('div.form', h('label', 'After'), when.node, h('label', 'Text'), h('div.line', text)),
            [['Remind me', () => ({days: when.value(), text: text.value.trim()}), 'first'], ['Cancel', null]]);
        if (!made) return;
        const done = await TM.app.act(() => TM.api.post(`/notes/${note.id}/reminders`, made));
        if (done) TM.app.status(`The note comes back to mind on ${TM.time(done.due)}.`);
    };

    // --- what is due ----------------------------------------------------------------------------------------------

    TM.reminderBar = class {
        constructor() {
            this.element = h('div.reminder-bar', {hidden: true});
            this.shown = '';
        }
        show(due) {
            const mark = JSON.stringify(due.map(each => [each.id, each.note_title, each.text]));
            if (mark === this.shown) return; // a menu of a row may be open
            this.shown = mark;
            this.element.hidden = !due.length;
            TM.set(this.element, due.slice(0, 3).map(each => this.row(each)), due.length > 3 && h('div.dim.small', `and ${due.length - 3} more, which come when these are settled`));
        }
        row(reminder) {
            const {app} = TM, minute = 60000, day = 1440 * minute;
            const until = time => () => app.act(async () => {
                const due = new Date(Date.now() + time).toISOString();
                await TM.api.patch('/reminders/' + reminder.id, {due});
                app.status(`The reminder comes back at ${TM.time(due)}.`);
            });
            const later = [['In 10 minutes', 10 * minute], ['In an hour', 60 * minute], ['In 3 hours', 180 * minute], null, ['Tomorrow', day], ['In 3 days', 3 * day], ['In a week', 7 * day], ['In 30 days', 30 * day]].map(each => each && {text: each[0], action: until(each[1])});
            later.push({text: 'In … days', action: async () => {
                const count = daysChoice([], 14);
                const chosen = await TM.dialog({title: 'Tree MD', header: 'After how many days shall it come back?'}, () => count.node, [['OK', count.value, 'first'], ['Cancel', null]]);
                if (chosen) until(chosen * day)();
            }}, null, {text: 'Make a task of it', action: () => TM.editTask({title: reminder.text || reminder.note_title, note: reminder.note, note_title: reminder.note_title, tree: reminder.tree}, () => TM.api.remove('/reminders/' + reminder.id))});
            return h('div.reminder-line', h('span', 'Reminder:'), h('button.link-button', {type: 'button', title: 'Open the note', onclick: () => app.openNote(reminder.note)}, reminder.note_title), h('span.one-line.grow', reminder.text),
                app.mayWrite() && [TM.menuButton('Later', '', () => later), TM.button('Done', () => app.act(() => TM.api.remove('/reminders/' + reminder.id)), {title: 'The reminder has done its work and is deleted'})]);
        }
    };

    // --- the panel ------------------------------------------------------------------------------------------------

    TM.TasksPanel = class {
        constructor() {
            this.onlyTree = this.withDone = false;
            this.group = '';
            const toggle = (text, tip, name) => { const button = TM.tool(text, tip, () => { this[name] = !this[name]; button.classList.toggle('selected', this[name]); this.refresh(); }); return button; };
            this.groups = TM.menuButton('All groups', '', () => ['', ...this.known].map(each => ({text: each || 'All groups', checked: each === this.group, action: () => { this.group = each; this.refresh(); }})), {class: 'flat'});
            this.known = [];
            this.treeToggle = toggle('This tree', 'Only the tasks of the tree that is shown', 'onlyTree');
            this.list = h('div.tasks-list.scroll');
            this.add = TM.tool('+ Task', 'New task (Ctrl+F9)', () => TM.command('newTask'));
            this.element = h('div.side-bar', h('div.side-tools.wrap', this.add, this.treeToggle, toggle('Done', 'Also the tasks that are done', 'withDone'), this.groups), this.list);
        }
        showAll() {
            this.onlyTree = false;
            this.treeToggle.classList.remove('selected');
            this.group = '';
            this.refresh();
        }
        async refresh() {
            const {app} = TM, tree = this.onlyTree ? app.treeId : '';
            this.add.hidden = !app.mayWrite();
            const found = await app.attempt(() => Promise.all([TM.api.get('/tasks', {done: this.withDone ? 'true' : '', tree}), TM.api.get('/reminders', {tree})]));
            if (!found) return;
            const [{tasks, groups}, {reminders}] = found, soon = TM.addDays(app.today, 7);
            this.known = groups;
            if (!groups.includes(this.group)) this.group = '';
            this.groups.firstChild.textContent = this.group || 'All groups';
            this.groups.hidden = !groups.length;
            const names = ['Overdue', 'As soon as possible', 'Today', 'Within a week', 'Later', 'Without a deadline', 'Done'], parts = names.map(() => []);
            for (const task of tasks) {
                if (this.group && task.group !== this.group) continue;
                parts[task.done ? 6 : task.overdue ? 0 : task.asap ? 1 : !task.deadline ? 5 : task.deadline === app.today ? 2 : task.deadline <= soon ? 3 : 4].push(TM.taskRow(task, true));
            }
            const reminded = this.group ? [] : reminders.map(each => TM.reminderRow(each, true)); // a reminder has no group
            const rows = parts.map((rows, i) => [i === 6 && reminded.length > 0 && [h('div.side-heading', `Reminders (${reminded.length})`), reminded], rows.length > 0 && [h('div.side-heading', {class: i === 0 ? 'overdue' : ''}, `${names[i]} (${rows.length})`), rows]]);
            TM.set(this.list, rows);
            if (!this.list.children.length) TM.set(this.list, h('div.dim', "No tasks and no reminders. '+ Task' makes a task, Ctrl+Shift+Y a reminder of the note you read."));
        }
    };
}

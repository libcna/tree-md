'use strict';
/* The window as the desktop application has it. */
{
    const {h} = TM, app = TM.app;
    const NAMES = {notes: 'Notes', search: 'Search', favorites: '★', tags: 'Tags', tasks: 'Tasks', wanted: 'Wanted'};
    let menubar, crumbs, badges, back, forward, left, tabs, sides, message, saved, counts;

    const desktop = TM.desktop = {
        panels: null,

        build(root) {
            this.panels = {notes: new TM.NotesPanel(), search: new TM.SearchPanel(), favorites: new TM.FavoritesPanel(), tags: new TM.TagsPanel(), tasks: new TM.TasksPanel(), wanted: new TM.WantedPanel()};
            menubar = h('div.menubar', {role: 'menubar'}, ['File', 'Note', 'Format', 'Tasks', 'Search', 'View', 'Help'].map((name, index) => {
                const button = h('button', {type: 'button', onpointerdown: event => { event.preventDefault(); const isOpen = button.classList.contains('menu-button-open'); TM.closeMenus(); if (!isOpen) this.openMenu(button, index); },
                    onclick: event => { if (event.detail === 0) this.openMenu(button, index); }, onpointerenter: () => { if (menubar.querySelector('.menu-button-open') && !button.classList.contains('menu-button-open')) this.openMenu(button, index); }}, name);
                return button;
            }));
            back = TM.tool('◀', 'Back to the note shown before (Alt+Left outside of the tree)', () => app.history(-1));
            forward = TM.tool('▶', 'Forward again (Alt+Right outside of the tree)', () => app.history(1));
            crumbs = h('div.breadcrumbs');
            badges = h('div.line');
            this.reminders = new TM.reminderBar();
            tabs = h('div.tabs', Object.entries(NAMES).map(([name, text]) => h('button.tab', {type: 'button', data: {name}, onclick: () => this.showPanel(name)}, text)));
            left = h('div.left', {style: {width: app.settings.sideWidth + 'px'}}, tabs, Object.values(this.panels).map(panel => panel.element));
            sides = h('div.holder');
            message = h('span.message-text.grow.one-line');
            saved = h('span');
            counts = h('span');
            TM.set(root, menubar, h('div.path-line', back, forward, crumbs, badges), this.reminders.element, TM.changes.element,
                h('div.window', left, TM.divider(() => left.offsetWidth, (value, by) => { app.settings.sideWidth = Math.max(170, Math.min(innerWidth * 0.6, value + by)); left.style.width = app.settings.sideWidth + 'px'; }, () => app.saveSettings({})), sides),
                h('div.status-bar', message, saved, counts));
            this.showPanel(app.panel in NAMES ? app.panel : 'notes');
            this.refresh();
        },
        openMenu(button, index) {
            TM.closeMenus();
            button.classList.add('menu-button-open');
            TM.menu(TM.menus()[index][1], button, {closed: () => button.classList.remove('menu-button-open')});
        },

        message(text) {
            message.textContent = text;
            clearTimeout(this.messageEnds);
            this.messageEnds = setTimeout(() => { message.textContent = ''; }, 8000);
        },
        showPanel(name, focus) {
            app.panel = name;
            for (const tab of tabs.children) tab.classList.toggle('active', tab.dataset.name === name);
            for (const [each, panel] of Object.entries(this.panels)) panel.element.hidden = each !== name;
            this.panels[name].refresh();
            app.remember();
            if (focus) this.panels[name].focus();
        },
        due() {
            const count = app.overdue.length, today = app.dueToday.length;
            TM.set(badges, today > 0 && h('button.today-badge', {type: 'button', onclick: () => TM.command('tasks')}, today + ' due today'), count > 0 && h('button.overdue-badge', {type: 'button', onclick: () => TM.command('tasks')}, `${TM.plural(count, 'task')} overdue`));
            tabs.querySelector('[data-name=tasks]').textContent = count ? `Tasks (${count})` : 'Tasks';
            this.reminders.show(app.due);
            if (app.panel === 'tasks') this.panels.tasks.refresh();
        },
        refresh() {
            this.buildSides();
            this.path();
            this.panels[app.panel].refresh();
        },
        showNote(page) {
            this.buildSides();
            this.path();
            if (app.panel === 'notes') { this.panels.notes.refresh(); this.panels.notes.reveal(); }
            this.pageChanged(page);
        },
        toggleDetails() {
            if (app.sides.length > 1) app.detailsBeside = !app.detailsBeside;
            else app.saveSettings({details: !app.settings.details});
            this.buildSides();
        },
        closeSheet() {},

        holder(page) {
            if (!page.holder) {
                const scroll = h('div.details-scroll');
                const divider = TM.divider(() => scroll.offsetWidth, (value, by) => { app.settings.detailsWidth = Math.max(150, Math.min(innerWidth * 0.5, value - by)); scroll.style.width = app.settings.detailsWidth + 'px'; }, () => app.saveSettings({}));
                page.holder = h('div.holder');
                page.holder.parts = {scroll, divider, row: h('div.note-row', divider, scroll)};
            }
            const {scroll, divider, row} = page.holder.parts;
            if (page.element.parentNode !== page.holder) page.holder.prepend(page.element); // moving it would lose the focus
            if (page.body.parentNode !== row) { page.body.replaceWith(row); row.prepend(page.body); } // the details are below the tool bar
            if (page.details.parentNode !== scroll) scroll.append(page.details);
            const isShown = app.sides.length > 1 ? Boolean(app.detailsBeside) : app.settings.details; // two notes need the room
            scroll.hidden = divider.hidden = !isShown;
            scroll.style.width = app.settings.detailsWidth + 'px';
            page.detailsButton.classList.toggle('selected', isShown);
            return page.holder;
        },
        buildSides() {
            while (sides.children.length > app.sides.length) sides.lastChild.remove();
            app.sides.forEach((side, index) => {
                let element = sides.children[index];
                if (!element) {
                    element = h('div.notes-side', {onpointerdown: () => this.activate(index), onfocusin: () => this.activate(index)}, h('div.tabs'), h('div.nothing'));
                    sides.append(element);
                }
                element.classList.toggle('active-side', app.sides.length > 1 && index === app.side);
                const [strip, nothing] = element.children;
                TM.set(strip, side.pages.map((page, at) => h('div.tab', {role: 'tab', title: page.note.path, class: at === side.active ? 'active' : '', onmousedown: event => { if (event.button === 1) event.preventDefault(); }, onclick: () => app.openNote(page.noteId), onauxclick: event => { if (event.button === 1) app.closePage(page); }},
                    h('span', page.note.title), h('button.tab-close', {type: 'button', title: 'Close the tab', onclick: event => { event.stopPropagation(); app.closePage(page); }}, '×'))));
                const holders = side.pages.map(page => this.holder(page));
                for (const child of [...element.children].slice(2)) if (!holders.includes(child)) child.remove();
                holders.forEach((holder, at) => {
                    if (holder.parentNode !== element) element.append(holder);
                    holder.hidden = at !== side.active;
                });
                nothing.hidden = side.pages.length > 0;
                nothing.textContent = app.trees.length ? 'Choose a note at the left, or make one.' : 'There is no tree yet. The box at the left makes one.';
            });
        },
        activate(index) {
            if (app.side === index || !app.sides[index]) return;
            app.side = index;
            if (app.current()) app.selected = app.current().noteId;
            [...sides.children].forEach((element, at) => element.classList.toggle('active-side', at === index));
            this.path();
            if (app.panel === 'notes') this.panels.notes.refresh();
            app.remember();
        },
        path() {
            const page = app.current();
            back.disabled = !page || page.at === 0;
            forward.disabled = !page || page.at >= page.past.length - 1;
            if (!page) { TM.set(crumbs); saved.textContent = counts.textContent = ''; return; }
            const tree = app.trees.find(each => each.id === page.note.tree);
            TM.set(crumbs, h('button.crumb.crumb-tree', {type: 'button', title: 'Show this tree', onclick: () => { this.showPanel('notes'); app.showTree(page.note.tree); }}, tree ? tree.name : ''),
                page.note.above.map(note => [h('span.crumb-separator', '›'), h('button.crumb', {type: 'button', title: 'Go to this note (Ctrl+click: in a new tab)', onclick: event => app.openNote(note.id, {newTab: event.ctrlKey}), onauxclick: event => { if (event.button === 1) app.openNote(note.id, {newTab: true}); }}, note.title)]),
                h('span.crumb-separator', '›'), h('span.crumb-current.one-line', page.note.title));
            this.pageChanged(page);
        },
        pageChanged(page) {
            if (page !== app.current() || !saved) return;
            saved.textContent = page.failed || TM.changes.list.some(each => each.why) ? 'Not saved' : page.isDirty() || TM.changes.list.length ? 'Writing…' : 'Saved';
            counts.textContent = page.counts();
        }
    };
}

'use strict';
/* Coming in: where Tree MD is and what lets us in. */
{
    const {h} = TM, app = TM.app;
    const session = {get() { try { return sessionStorage.getItem('tree-md-web.token') || ''; } catch { return ''; } }, set(token) { try { sessionStorage.setItem('tree-md-web.token', token); } catch { /* then it is asked for again */ } }};

    async function connect(host, port, token) {
        TM.api.base = TM.api.addressOf(host, port);
        TM.api.token = token.trim();
        await app.start();
    }

    TM.signIn = function (why) {
        const root = document.getElementById('app'), last = TM.memory.get('server', {host: '127.0.0.1', port: '8737'});
        document.documentElement.classList.toggle('mobile', matchMedia('(max-width: 760px)').matches);
        document.title = 'Tree MD';
        const host = TM.field(last.host, '127.0.0.1', {name: 'host', autocapitalize: 'none', inputMode: 'url'}), port = TM.field(last.port, '8737', {name: 'port', inputMode: 'numeric'}), token = TM.field('', 'treemd_…', {type: 'password', name: 'token', autocomplete: 'current-password'});
        const remember = h('input', {type: 'checkbox'}), error = h('div.error', {role: 'alert'}, why || ''), button = h('button.button.first', {type: 'submit'}, 'Connect');
        const form = h('form.sign-in', {onsubmit: async event => {
            event.preventDefault();
            button.disabled = true;
            error.textContent = '';
            try {
                if (!token.value.trim()) throw new Error('The token is missing. Tree MD makes one in its settings, under REST.');
                await connect(host.value, port.value, token.value);
                TM.memory.set('server', {host: host.value.trim(), port: port.value.trim()});
                if (remember.checked) TM.memory.set('token', token.value.trim());
                else session.set(token.value.trim());
            } catch (failure) {
                error.textContent = failure.message;
                button.disabled = false;
            }
        }}, h('div.brand', h('img', {src: 'icon.svg', alt: ''}), 'Tree MD'), h('div', 'Your notes in the browser. Tree MD itself has to run and let other programs in: ', h('b', 'Settings, REST'), '.'),
        h('div.form', h('label', 'Host'), host, h('label', 'Port'), port, h('label', 'Token'), token, h('span'), h('label.check', remember, 'Remember the token on this device')), error, button);
        TM.set(root, form);
        (last.host && last.port ? token : host).focus();
    };

    document.addEventListener('dragover', event => event.preventDefault()); // a file that misses its place must not take this page away
    document.addEventListener('drop', event => event.preventDefault());
    matchMedia('(max-width: 760px)').addEventListener('change', () => { if (app.about) app.chooseShell(); });
    app.look();

    const server = TM.memory.get('server', null), token = TM.memory.get('token', '') || session.get();
    if (server && token) connect(server.host, server.port, token).catch(error => {
        if (error.status === 401) { TM.memory.set('token', undefined); session.set(''); }
        TM.signIn(error.message);
    });
    else TM.signIn();
}

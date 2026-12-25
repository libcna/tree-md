'use strict';
/* The REST interface of Tree MD; see docs/rest-api.md. */

TM.ApiError = class extends Error {
    constructor(status, code, message, revision) {
        super(message);
        this.status = status; // 0: nobody has answered
        this.code = code;
        this.revision = revision;
    }
};

TM.api = {
    base: '',
    token: '',
    readOnly: false,

    /** The address of the server for what the user has written: "127.0.0.1", "localhost" or "https://notes.example.org". */
    addressOf(host, port) {
        const written = host.trim().replace(/\/+$/, '');
        const [, scheme, name] = /^(?:(https?):\/\/)?(.+)$/i.exec(written) || [];
        if (!name || /[/?#@\s]/.test(name)) throw new Error('The host is a name or an address, such as 127.0.0.1.');
        if (port && !(Number(port) >= 1 && Number(port) <= 65535)) throw new Error('The port is a number from 1 to 65535.');
        const bare = name.includes(':') && !name.startsWith('[') && name.split(':').length > 2 ? `[${name}]` : name; // IPv6
        return `${(scheme || 'http').toLowerCase()}://${bare}${port ? ':' + Number(port) : ''}`;
    },

    /** @param options goesOn: asked before each further attempt, whether what is sent is still wanted. */
    async raw(method, path, {body, json, match, signal, goesOn} = {}) {
        const headers = {Authorization: 'Bearer ' + this.token};
        if (json !== undefined) {
            body = JSON.stringify(json);
            headers['Content-Type'] = 'application/json';
        }
        if (match) headers['If-Match'] = match === '*' ? '*' : `"${match}"`;
        let response;
        // Tree MD answers "busy" while one of its dialogs is open.
        for (let attempt = 0; ; ++attempt) {
            try {
                response = await fetch(this.base + '/api/v1' + path, {method, headers, body, signal, cache: 'no-store', credentials: 'omit'});
            } catch (error) {
                if (error.name === 'AbortError') throw error;
                throw new TM.ApiError(0, 'no_answer', 'Tree MD does not answer. Is it running, and is REST switched on in its settings?');
            }
            if (response.status !== 503 || attempt === 2) break;
            await new Promise(done => setTimeout(done, 400 * (attempt + 1)));
            if (goesOn && !goesOn()) break;
        }
        if (response.ok) return response;
        let error = {};
        try { error = (await response.json()).error || {}; } catch { /* no answer of Tree MD */ }
        throw new TM.ApiError(response.status, error.code || 'failed', error.message || `The server answered ${response.status}.`, this.revisionOf(response));
    },
    revisionOf: response => (response.headers.get('ETag') || '').replace(/^"|"$/g, ''),

    /** Asks and gives what was answered; a note gets its revision along. */
    async ask(method, path, options) {
        const response = await this.raw(method, path, options);
        if (response.status === 204) return null;
        const data = await response.json();
        const revision = this.revisionOf(response);
        if (revision) data.revision = revision;
        return data;
    },
    get(path, query) {
        const text = new URLSearchParams(Object.entries(query || {}).filter(([, value]) => value !== undefined && value !== '')).toString();
        return this.ask('GET', path + (text ? '?' + text : ''));
    },
    post(path, json, match) { return this.ask('POST', path, {json: json === undefined ? {} : json, match}); },
    patch(path, json, match, goesOn) { return this.ask('PATCH', path, {json, match, goesOn}); },
    remove(path) { return this.ask('DELETE', path); },

    /** The file of an attachment as an address that this page can show. Kept, so that it is loaded once only. */
    files: new Map(),
    file(id) {
        if (!this.files.has(id)) {
            const loading = this.raw('GET', '/attachments/' + id).then(response => response.blob());
            loading.catch(() => this.files.delete(id));
            this.files.set(id, loading);
        }
        return this.files.get(id);
    },
    pictures: new Map(),
    async picture(id, name) {
        if (!this.pictures.has(id)) {
            const blob = await this.file(id);
            const type = {png: 'image/png', jpg: 'image/jpeg', jpeg: 'image/jpeg', gif: 'image/gif', bmp: 'image/bmp', webp: 'image/webp', svg: 'image/svg+xml'}[name.split('.').pop().toLowerCase()];
            if (!type) return null;
            this.pictures.set(id, URL.createObjectURL(new Blob([blob], {type})));
        }
        return this.pictures.get(id);
    },
    forget() {
        for (const address of this.pictures.values()) URL.revokeObjectURL(address);
        this.pictures.clear();
        this.files.clear();
        this.token = '';
        this.base = '';
    }
};

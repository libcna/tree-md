#include "browser/Browser.hpp"
#include "browser/Clipboard.hpp"

#include <algorithm>
#include <memory>

#include <emscripten.h>

#include "core/Util.hpp"
#include "core/Zip.hpp"

// clang-format off
EM_ASYNC_JS(void, treemd_upload, (const char* folder), {
    const to = UTF8ToString(folder);
    const input = document.createElement('input');
    input.type = 'file';
    input.multiple = true;
    input.style.display = 'none';
    document.body.appendChild(input);
    const files = await new Promise(resolve => {
        input.addEventListener('change', () => resolve([...input.files]));
        input.addEventListener('cancel', () => resolve([]));
        input.click();
    });
    input.remove();
    for (const file of files) {
        const path = to + '/' + file.name.split('/').join('_');
        try {
            FS.writeFile(path, new Uint8Array(await file.arrayBuffer()), { canOwn: true });
        } catch (error) {
            console.error('tree-md: ' + file.name + ': ' + error);
            try { FS.unlink(path); } catch (none) {} // a part of a file is not what was chosen
        }
    }
    Module.canvas.focus();
});

EM_JS(void, treemd_download, (const char* path, const char* name), {
    const link = document.createElement('a');
    link.href = URL.createObjectURL(new Blob([FS.readFile(UTF8ToString(path))]));
    link.download = UTF8ToString(name);
    document.body.appendChild(link);
    link.click();
    link.remove();
    setTimeout(() => URL.revokeObjectURL(link.href), 60000);
});

EM_JS(void, treemd_open, (const char* address), { window.open(UTF8ToString(address), '_blank', 'noopener'); });
EM_JS(void, treemd_copy, (const char* text), {
    if (navigator.clipboard)
        navigator.clipboard.writeText(UTF8ToString(text)).catch(error => console.warn('tree-md: the clipboard: ' + error));
});

EM_JS(void, treemd_fetch, (void* call, const char* method, const char* address, const char* headers, const char* body, int size), {
    const options = { method: UTF8ToString(method), headers: {}, credentials: 'omit', referrerPolicy: 'no-referrer' };
    for (const line of UTF8ToString(headers).split('\n'))
        if (line) options.headers[line.slice(0, line.indexOf(':'))] = line.slice(line.indexOf(':') + 1).trim();
    if (options.method !== 'GET') options.body = HEAPU8.slice(body, body + size);
    const stop = new AbortController();
    options.signal = stop.signal;
    const give = (bytes, use) => {
        const at = _malloc(bytes.length + 1);
        HEAPU8.set(bytes, at);
        HEAPU8[at + bytes.length] = 0;
        try { return use(at); } finally { _free(at); }
    };
    const end = (status, error, retry) => give(new TextEncoder().encode(error), at => _treemd_fetch_done(call, status, at, retry));
    (async () => {
        let status = 0;
        let retry = 0;
        try {
            const answer = await fetch(UTF8ToString(address), options);
            status = answer.status;
            retry = Number(answer.headers.get('retry-after')) || 0;
            const reader = answer.body.getReader();
            for (;;) {
                const { done, value } = await reader.read();
                if (done) break;
                if (!give(value, at => _treemd_fetch_piece(call, status, at, value.length))) {
                    stop.abort();
                    end(status, 'Cancelled.', 0);
                    return;
                }
            }
        } catch (error) {
            end(status, String(error && error.message || error), 0);
            return;
        }
        end(status, "", retry);
    })();
});
// clang-format on

namespace
{
    struct Call
    {
        std::function<bool(long, std::string_view)> piece;
        std::function<void(long, const std::string&, double)> done;
    };
}

// The page calls these between two frames, while the program waits. So they must not wait themselves.
extern "C"
{
    EMSCRIPTEN_KEEPALIVE int treemd_fetch_piece(void* call, int status, const char* bytes, int size) { return static_cast<Call*>(call)->piece(status, {bytes, static_cast<std::size_t>(size)}) ? 1 : 0; }
    EMSCRIPTEN_KEEPALIVE void treemd_fetch_done(void* call, int status, const char* error, double retryAfter)
    {
        const std::unique_ptr<Call> ended(static_cast<Call*>(call));
        ended->done(status, error, retryAfter);
    }
}

namespace treemd::browser
{
    namespace
    {
        std::filesystem::path freshFolder(const char* kind)
        {
            const auto folder = std::filesystem::path("/tmp") / kind / newUuid();
            std::filesystem::create_directories(folder);
            return folder;
        }
        /// Removes a folder in the end, whatever happens.
        struct Removed
        {
            std::filesystem::path folder;
            ~Removed()
            {
                std::error_code error;
                std::filesystem::remove_all(folder, error);
            }
        };
    }

    std::filesystem::path upload()
    {
        auto folder = freshFolder("upload");
        treemd_upload(folder.c_str());
        return folder;
    }

    std::vector<std::filesystem::path> copiesOf(const std::vector<std::filesystem::path>& files)
    {
        std::vector<std::filesystem::path> folders;
        for (const auto& file : files)
            if (const auto kind = file.parent_path().parent_path(); kind == "/tmp/upload" || kind == "/tmp/filedrop") // the second is that of SDL
                folders.push_back(file.parent_path());
        if (std::ranges::any_of(files, [](const auto& file) { return file.parent_path().parent_path() == "/tmp/upload"; }))
            forgetPasted();
        return folders;
    }

    std::filesystem::path folderToDownload() { return freshFolder("download"); }

    void download(const std::filesystem::path& path)
    {
        if (!std::filesystem::is_directory(path))
            return treemd_download(path.c_str(), path.filename().c_str());
        const Removed made{folderToDownload()};
        const auto archive = made.folder / (path.filename().string() + ".zip");
        zip::Writer writer(archive);
        for (const auto& file : std::filesystem::recursive_directory_iterator(path))
            if (file.is_regular_file())
                writer.add((path.filename() / file.path().lexically_relative(path)).generic_string(), file.path());
        writer.finish();
        treemd_download(archive.c_str(), archive.filename().c_str());
    }

    void ended()
    {
        EM_ASM({ Module.ended(); });
    }

    std::pair<double, double> pageSize()
    {
        return {EM_ASM_DOUBLE({ return window.innerWidth; }), EM_ASM_DOUBLE({ return window.innerHeight; })};
    }

    void open(const std::string& address) { treemd_open(address.c_str()); }
    void copy(const std::string& text) { treemd_copy(text.c_str()); }

    void fetch(const Request& request, std::function<bool(long, std::string_view)> piece, std::function<void(long, const std::string&, double)> done)
    {
        std::string headers;
        for (const auto& header : request.headers)
            headers += header + '\n';
        treemd_fetch(new Call{std::move(piece), std::move(done)}, request.method.c_str(), request.address.c_str(), headers.c_str(), request.body.data(), static_cast<int>(request.body.size()));
    }

    void after(int milliseconds, std::function<void()> action)
    {
        emscripten_async_call(
            [](void* data) {
                const std::unique_ptr<std::function<void()>> held(static_cast<std::function<void()>*>(data));
                (*held)();
            },
            new std::function<void()>(std::move(action)), milliseconds);
    }
}

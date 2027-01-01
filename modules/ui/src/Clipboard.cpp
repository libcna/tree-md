#include "treemd/ui/Clipboard.hpp"

#include <algorithm>

#include <QBuffer>
#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include <QUrl>

#include "treemd/core/HtmlToMarkdown.hpp"
#include "treemd/core/Platform.hpp"

namespace treemd::ui
{
    using namespace treemd::core::utils;

    namespace
    {
        constexpr qsizetype MOST = 64 * 1024 * 1024;

        std::string dataOf(const QMimeData& clipboard, const char* type)
        {
            if (!clipboard.hasFormat(type))
                return {};
            const QByteArray data = clipboard.data(type);
            return data.size() <= MOST ? data.toStdString() : std::string();
        }
    }

    Host::Pasted readClipboard()
    {
        Host::Pasted pasted;
        const QMimeData* const clipboard = QGuiApplication::clipboard()->mimeData();
        if (clipboard == nullptr)
            return pasted;
        pasted.files = filesOf(*clipboard);
        static constexpr std::pair<const char*, const char*> types[] = {{"image/png", ".png"}, {"image/jpeg", ".jpg"}, {"image/webp", ".webp"}, {"image/svg+xml", ".svg"}, {"image/gif", ".gif"}, {"image/bmp", ".bmp"}};
        for (const auto& [type, extension] : types)
            if (pasted.picture = dataOf(*clipboard, type); !pasted.picture.empty())
            {
                pasted.pictureExtension = extension;
                break;
            }
#if defined(_WIN32)
        // Windows has pictures in a form of its own, which only Qt knows to read.
        if (pasted.picture.empty() && clipboard->hasImage())
        {
            QByteArray bytes;
            QBuffer file(&bytes);
            if (clipboard->imageData().value<QImage>().save(&file, "PNG") && bytes.size() <= MOST)
            {
                pasted.picture = bytes.toStdString();
                pasted.pictureExtension = ".png";
            }
        }
#endif
        // On Windows a page comes with a head that tells which part of it was selected.
        pasted.html = core::html::pageOfWindows(core::platform::clipboardPage());
        if (pasted.html.empty())
            pasted.html = dataOf(*clipboard, "text/html");
        return pasted;
    }

    std::string clipboardText()
    {
        const QMimeData* const clipboard = QGuiApplication::clipboard()->mimeData();
        return clipboard != nullptr ? textOf(*clipboard) : std::string();
    }

    std::string textOf(const QMimeData& data)
    {
        QStringList types = data.formats();
        types.removeIf([](const QString& type) { return !type.startsWith("text/plain"); });
        if (types.isEmpty())
            return {};
        const QString text = data.text();
        // Other programs give bytes. Where Qt has made the text of them, they are taken themselves: it leaves out a mark at the
        // beginning and what is no UTF-8. On X11 those of the type without a "charset" may have gone through Qt already.
        std::ranges::stable_partition(types, [](const QString& type) { return type.contains("charset"); });
        for (const QString& type : types)
        {
            QByteArray bytes = data.data(type);
            while (bytes.endsWith('\0'))
                bytes.chop(1);
            if (QString::fromUtf8(bytes) == text)
                return bytes.toStdString();
        }
        return str(text);
    }

    std::vector<std::filesystem::path> filesOf(const QMimeData& data)
    {
        std::vector<std::filesystem::path> files;
        for (const auto& line : split(dataOf(data, "text/uri-list"), '\n'))
            if (const std::string address = trim(line); startsWith(address, "file://"))
                files.push_back(core::platform::pathOfFileAddress(percentDecoded(address)));
        // Some programs write "file:/a.txt".
        if (files.empty())
            for (const QUrl& address : data.urls())
                if (address.isLocalFile())
                    files.emplace_back(str(address.toLocalFile()));
        return files;
    }

    void copyToClipboard(const std::string& text) { QGuiApplication::clipboard()->setText(qs(text)); }
}

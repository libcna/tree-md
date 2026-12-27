#include "ui/Clipboard.hpp"

#include <algorithm>

#include <QBuffer>
#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>

#include "core/HtmlToMarkdown.hpp"
#include "core/Platform.hpp"

namespace treemd::ui
{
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
        for (const auto& line : split(dataOf(*clipboard, "text/uri-list"), '\n'))
            if (const std::string address = trim(line); startsWith(address, "file://"))
                pasted.files.push_back(platform::pathOfFileAddress(percentDecoded(address)));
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
        pasted.html = html::pageOfWindows(platform::clipboardPage());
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
        const bool hasText = std::ranges::any_of(data.formats(), [](const QString& type) { return type.startsWith("text/plain"); });
        return hasText ? str(data.text()) : std::string();
    }

    void copyToClipboard(const std::string& text) { QGuiApplication::clipboard()->setText(qs(text)); }
}

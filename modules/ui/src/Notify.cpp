#include "treemd/ui/Notify.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

#include <QDir>
#include <QStandardPaths>
#include <QTemporaryFile>
#include <QtEndian>

#include "treemd/core/Platform.hpp"

#if defined(_WIN32)
#include <windows.h>
#include <mmsystem.h>
#endif

namespace treemd::ui
{
    namespace
    {
        /// The notes as a WAV file. They are made here, so that there is no file that could be missing.
        QByteArray chime()
        {
            constexpr int RATE = 44100, COUNT = RATE * 9 / 10;
            QByteArray file;
            const auto number = [&file]<typename T>(T value) {
                const T little = qToLittleEndian(value);
                file.append(reinterpret_cast<const char*>(&little), sizeof little);
            };
            file.append("RIFF");
            number(std::uint32_t{36 + 2 * COUNT});
            file.append("WAVEfmt ");
            number(std::uint32_t{16});
            number(std::uint16_t{1}); // PCM
            number(std::uint16_t{1}); // channel
            number(std::uint32_t{RATE});
            number(std::uint32_t{2 * RATE});
            number(std::uint16_t{2});
            number(std::uint16_t{16}); // bits
            file.append("data");
            number(std::uint32_t{2 * COUNT});
            for (int i = 0; i < COUNT; ++i)
            {
                const auto note = [time = static_cast<double>(i) / RATE](double start, double pitch) {
                    const double t = time - start;
                    return t < 0 ? 0.0 : std::min(1.0, t * 200) * std::exp(-t * 6) * std::sin(2 * std::numbers::pi * pitch * t);
                };
                number(static_cast<std::int16_t>(std::lround(32767 * 0.22 * (note(0, 659.26) + note(0.18, 880)))));
            }
            return file;
        }
    }

    void playChime()
    {
        static const QByteArray sound = chime(); // it has to stay as long as it is played
#if defined(_WIN32)
        PlaySoundW(reinterpret_cast<LPCWSTR>(sound.constData()), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
#else
        // For the players of the system, which read a file. It is removed when it was heard, also if the program has ended by then.
        QTemporaryFile file(QDir::tempPath() + "/tree-md-chime-XXXXXX.wav");
        if (!file.open() || file.write(sound) != sound.size() || !file.flush())
            return;
        const std::string name = file.fileName().toStdString();
        file.setAutoRemove(!core::platform::startDetached({"/bin/sh", "-c", R"(pw-play "$1" || paplay "$1" || aplay -q "$1"; rm -f "$1")", "sh", name}));
#endif
    }

    bool canPlayChime()
    {
#if defined(_WIN32)
        return true;
#else
        return std::ranges::any_of(std::initializer_list<const char*>{"pw-play", "paplay", "aplay"}, [](const char* player) { return !QStandardPaths::findExecutable(player).isEmpty(); });
#endif
    }

    void notifySystem(const std::string& title, const std::string& text) { core::platform::notify(title, text); }
}

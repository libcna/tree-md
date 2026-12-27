#pragma once

#include <string>

namespace treemd::ui
{
    /// Two soft notes, for overdue tasks and reminders. Comes back at once; nothing happens on a computer without sound.
    void playChime();
    /// Whether there is something to play them with. On Linux that is one of the programs in CHIME_PLAYERS, which the package
    /// for Debian recommends.
    [[nodiscard]] bool canPlayChime();
    inline constexpr const char* CHIME_PLAYERS = "pw-play, paplay or aplay";
    /// A message of the system beside the windows of all programs.
    void notifySystem(const std::string& title, const std::string& text);
}

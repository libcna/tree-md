#pragma once

#include <string>

namespace treemd::ui
{
    /// Two soft notes, for overdue tasks and reminders. Comes back at once; nothing happens on a computer without sound.
    void playChime();
    /// A message of the system beside the windows of all programs.
    void notifySystem(const std::string& title, const std::string& text);
}

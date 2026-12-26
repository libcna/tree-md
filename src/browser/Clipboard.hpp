#pragma once

namespace treemd::browser
{
    /// What is copied in Tree MD goes to the clipboard of the system from now on.
    void shareClipboard();
    /// The clipboard has no files any more that the user has pasted. Who has taken them removes their copies.
    void forgetPasted();
}

#pragma once

#include "treemd/ui/Ui.hpp"

class QHBoxLayout;

namespace treemd::ui
{
    using namespace treemd::core;
    /// The bar above the notes: buttons that go back and forward, and the path from the tree down to the note that
    /// is shown. Every part of the path is a button that goes there.
    class Breadcrumbs : public QFrame
    {
    public:
        Breadcrumbs(Host& host, std::function<void()> back, std::function<void()> forward, std::function<void(Id treeId)> showTree);
        /// Shows the path of a note, or nothing.
        void show(std::optional<Id> noteId);
        /// Shows a tree and what of it is in the tab.
        void showPart(Id treeId, const std::string& part);
        void setHistory(bool canGoBack, bool canGoForward);

    private:
        void show(const std::vector<QWidget*>& parts);
        [[nodiscard]] QWidget* treeCrumb(const Tree& tree);
        Host& host_;
        std::function<void(Id)> showTree_;
        QPushButton *back_ = nullptr, *forward_ = nullptr;
        QHBoxLayout* path_ = nullptr;
    };
}

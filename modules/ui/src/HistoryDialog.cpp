#include <QHBoxLayout>

#include "treemd/core/Diff.hpp"
#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/Widgets.hpp"

namespace treemd::ui::dialogs
{
    using namespace treemd::core;
    using namespace treemd::core::utils;
    
    namespace
    {
        using Kind = DiffLine::Kind;

        /// The changes from one text to another, line by line.
        class Changes : public QFrame
        {
        public:
            Changes()
            {
                setClass(this, "diff");
                lines_ = new QVBoxLayout(this);
                lines_->setContentsMargins(0, px(6), 0, px(6));
                lines_->setSpacing(0);
                lines_->addStretch(1);
            }

            void clear()
            {
                ui::clear(lines_);
                lines_->addStretch(1);
            }
            void add(const std::string& text, const std::string& name)
            {
                auto* made = wrappedLabel(text, "diff-line monospace " + name);
                made->setAlignment(Qt::AlignLeft | Qt::AlignTop);
                lines_->insertWidget(lines_->count() - 1, made);
            }
            void addGap(const std::string& text) { add(text, "diff-gap"); }
            void addRemoved(const std::string& text) { add("− " + text, "diff-removed"); }
            void addAdded(const std::string& text) { add("+ " + text, "diff-added"); }

            /// What was removed and added; of the lines that are the same only those around the changes.
            void addDiff(const std::string& before, const std::string& after)
            {
                constexpr std::size_t around = 3;
                constexpr int most = 1500;
                const auto lines = diffLines(before, after);
                std::vector<bool> isShown(lines.size(), false);
                for (std::size_t i = 0; i < lines.size(); ++i)
                    if (lines[i].kind != Kind::Same)
                        for (std::size_t j = i > around ? i - around : 0; j < std::min(lines.size(), i + around + 1); ++j)
                            isShown[j] = true;
                for (std::size_t i = 0; i < lines.size(); ++i)
                {
                    if (lines_->count() > most)
                        return addGap("… and more");
                    if (isShown[i])
                        lines[i].kind == Kind::Same ? add("  " + lines[i].text, "diff-same") : lines[i].kind == Kind::Removed ? addRemoved(lines[i].text) : addAdded(lines[i].text);
                    else if (i == 0 || isShown[i - 1])
                        addGap("…");
                }
            }

        private:
            QVBoxLayout* lines_; ///< with a stretch at the end
        };

        QWidget* scrolled(Changes* changes)
        {
            auto* scroll = new ScrollColumn(changes);
            scroll->setFrameShape(QFrame::StyledPanel);
            return scroll;
        }

        /// What has changed in the note since the version.
        void showChanges(Changes& into, const Version& version, const Version& now)
        {
            into.clear();
            const auto showLine = [&](const std::string& name, const std::string& before, const std::string& after) {
                if (before == after)
                    return false;
                if (!before.empty())
                    into.addRemoved(name + ": " + before);
                if (!after.empty())
                    into.addAdded(name + ": " + after);
                return true;
            };
            bool isOther = showLine("Title", version.title, now.title);
            if (version.hasDetails)
            {
                isOther = showLine("Tags", join(version.tags, ", "), join(now.tags, ", ")) || isOther;
                const auto lineOf = [](const Property& property) { return property.key + ": " + property.value; };
                for (const auto& property : version.properties)
                    if (!std::ranges::contains(now.properties, property))
                        into.addRemoved(lineOf(property));
                for (const auto& property : now.properties)
                    if (!std::ranges::contains(version.properties, property))
                        into.addAdded(lineOf(property));
                isOther = isOther || version.properties != now.properties;
            }
            if (!isOther && version.content == now.content)
                into.addGap("This is the present state.");
            if (version.content != now.content)
                into.addDiff(version.content, now.content);
        }
    }

    QWidget* diffView(const std::string& before, const std::string& after)
    {
        auto* changes = new Changes;
        changes->addDiff(before, after);
        return scrolled(changes);
    }

    std::optional<Id> showHistory(Host& host, const NoteInfo& info)
    {
        const auto note = host.vault().store().note(info.id);
        if (!note)
            return std::nullopt;
        Box dialog(owner(host), "History", "Earlier states of '" + note->title + "'");
        dialog.addClose();
        auto* restore = dialog.addButton("Restore this version", Box::Place::Accept);

        const std::vector<Version> versions = host.vault().store().versions(note->id);
        const Version present{0, note->id, note->title, note->content, note->updatedAt, true, host.vault().store().tags(note->id), host.vault().store().properties(note->id)};
        auto* list = new Sized<RowList>(QSize(px(230), px(420)), "No earlier states yet.");
        list->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
        for (const auto& version : versions)
            list->add(Row{{{{formatTime(version.writtenAt)}}, {{(version.title != note->title ? "'" + version.title + "', " : std::string()) + std::to_string(countWords(version.content)) + " words", Run::Look::Small}}}});

        auto* changes = new Changes;
        auto* whole = new TextArea({}, true);
        whole->setReadOnly(true);
        auto* view = new Sized<TabWidget>(QSize(px(560), px(420)));
        view->addTab(scrolled(changes), "Changes since then");
        view->addTab(whole, "The text then");

        const auto selected = [list, &versions]() -> const Version* {
            const auto chosen = list->selectedItems();
            return chosen.isEmpty() ? nullptr : &versions[static_cast<std::size_t>(list->row(chosen.front()))];
        };
        const auto update = [=, &present] {
            const Version* version = selected();
            if (version != nullptr)
                showChanges(*changes, *version, present);
            setText(*whole, version != nullptr ? version->content : std::string());
        };
        QObject::connect(list, &QListWidget::itemSelectionChanged, list, update);
        if (!versions.empty())
            list->setCurrentRow(0);
        restore->setEnabled(!versions.empty() && !note->isProtected);

        auto* both = row(8, {list, view});
        static_cast<QBoxLayout*>(both->layout())->setStretchFactor(view, 1);
        dialog.setContent(column(6, {both, note->isProtected ? styledLabel("The note is protected, so no version can be restored.", "dim") : nullptr}));
        dialog.setFirst(list);
        if (dialog.wait() != restore || selected() == nullptr)
            return std::nullopt;
        return selected()->id;
    }
}

#include <algorithm>
#include <iterator>
#include <ranges>
#include <set>
#include <utility>

#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QLineEdit>

#include "treemd/core/Upkeep.hpp"
#include "treemd/core/VaultCheck.hpp"
#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/Widgets.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        constexpr std::size_t MOST_ROWS = 300; ///< more would only be scrolled past, and take long to make

        /// A column of lines that a pane of this size scrolls.
        struct Lines
        {
            explicit Lines(int spacing) : column(ui::column(spacing, {})), layout(static_cast<QBoxLayout*>(column->layout())) { layout->setContentsMargins(px(8), px(8), px(8), px(8)); }
            void add(QWidget* line) const { layout->addWidget(line); }
            [[nodiscard]] QWidget* scrolled(int width, int height) const
            {
                layout->addStretch(1);
                auto* scroll = new Sized<ScrollColumn>(QSize(width, height), column);
                scroll->setFrameShape(QFrame::StyledPanel);
                return scroll;
            }
            QFrame* column;
            QBoxLayout* layout;
        };

        QWidget* page(std::size_t count, const std::string& text, const Lines& lines)
        {
            if (count > MOST_ROWS)
                lines.add(styledLabel("… and " + std::to_string(count - MOST_ROWS) + " more", "dim"));
            auto* explanation = wrappedLabel(text, "dim");
            explanation->setContentsMargins(px(8), px(8), px(8), px(8));
            return column(0, {explanation, lines.scrolled(px(620), px(340))});
        }
    }

    std::optional<Id> showLinkCheck(Host& host)
    {
        Box dialog(owner(host), "Links and attachments", "What leads nowhere, and what nothing leads to");
        dialog.addClose();
        std::optional<Id> chosen;
        const auto go = [&](Id id) {
            return [&, id] {
                chosen = id;
                dialog.finish(nullptr);
            };
        };

        auto* pages = new TabWidget;
        // Made anew when an attachment was removed.
        const std::function<void()> fill = [&, pages] {
            const int shown = std::max(0, pages->currentIndex());
            const LinkReport report = checkLinks(host.vault());
            const auto first = [](std::size_t count) { return std::min(count, MOST_ROWS); };

            const Lines broken(2);
            for (std::size_t i = 0; i < first(report.broken.size()); ++i)
            {
                const auto& each = report.broken[i];
                broken.add(row(4, {linkButton(each.source.title, go(each.source.id)), cutLabel("→  " + (core::utils::isUuid(each.target) ? "a note that was deleted" : each.target), "dim"), spring()}));
            }
            const Lines alone(2);
            for (std::size_t i = 0; i < first(report.alone.size()); ++i)
            {
                auto* link = linkButton(report.alone[i].title, go(report.alone[i].id));
                setTip(link, host.vault().store().pathText(report.alone[i].id));
                alone.add(row(0, {link, spring()}));
            }
            const Lines files(2);
            for (std::size_t i = 0; i < first(report.attachments.size()); ++i)
            {
                const auto& each = report.attachments[i];
                QPushButton* remove = nullptr;
                if (!each.note.isProtected)
                {
                    remove = button("Remove", [&, id = each.attachment.id, name = each.attachment.fileName] {
                        if (!confirm(host, "Remove '" + name + "'?", "The attachment and its file in the vault are deleted.", "Remove"))
                            return;
                        try
                        {
                            host.vault().removeAttachment(id);
                        }
                        catch (const std::exception& error)
                        {
                            showError(host, "That did not work.", error.what());
                        }
                        later(&dialog, fill); // the button that calls this goes
                    });
                    setClass(remove, "tool-button");
                }
                files.add(row(4, {linkButton(each.note.title, go(each.note.id)), cutLabel(each.attachment.fileName), cutLabel(each.missing ? "its file is missing" : core::utils::formatSize(each.attachment.size) + ", not in the text", "dim"),
                                  spring(), remove}));
            }

            while (pages->count() > 0)
            {
                QWidget* const old = pages->widget(0);
                pages->removeTab(0);
                old->deleteLater();
            }
            const auto add = [pages](const std::string& name, std::size_t count, QWidget* page) { pages->addTab(page, plain(name + " (" + std::to_string(count) + ")")); };
            add("Links to nowhere", report.broken.size(), page(report.broken.size(), "No note has the title that these links name. The link in the note offers to create it.", broken));
            add("Notes without links", report.alone.size(), page(report.alone.size(), "No other note links to these, and they link to none.", alone));
            add("Attachments", report.attachments.size(), page(report.attachments.size(), "Files that the text of their note does not mention, and files that are missing.", files));
            pages->setCurrentIndex(shown);
        };
        fill();
        dialog.setContent(pages);
        (void)dialog.wait();
        return chosen;
    }

    std::optional<Id> showVaultCheck(Host& host)
    {
        const VaultReport report = checkVault(host.vault());
        const auto count = [](std::size_t number, const std::string& one) { return std::to_string(number) + " " + one + (number == 1 ? "" : "s"); };
        Box dialog(owner(host), "Check of the vault", report.isSound() ? "The vault is sound." : "Something is wrong in the vault.");
        dialog.addClose();
        std::optional<Id> chosen;

        const Lines lines(4);
        const auto text = [&lines](const std::string& content, const char* style) { lines.add(wrappedLabel(content, style)); };
        const auto rest = [&](std::size_t all) {
            if (all > MOST_ROWS)
                text("… and " + std::to_string(all - MOST_ROWS) + " more", "dim");
        };
        text("Database", "side-heading");
        if (report.database.empty())
            text("No damage was found. It has " + count(static_cast<std::size_t>(report.notes), "note") + ", those in the trash included.", "dim");
        else
        {
            for (std::size_t i = 0; i < std::min(report.database.size(), MOST_ROWS); ++i)
                text(report.database[i], "");
            text("Copy the whole folder of the vault before you do anything else. A backup of the database is beside it if one was made; File, Open another vault can look into a copy.", "dim");
        }
        if (report.searchDamaged)
        {
            auto* repair = button("Make it anew");
            QObject::connect(repair, &QPushButton::clicked, repair, [&host, repair] {
                try
                {
                    host.vault().store().rebuildSearch();
                    repair->setText("Done");
                    repair->setEnabled(false);
                }
                catch (const std::exception& error)
                {
                    showError(host, "That did not work.", error.what());
                }
            });
            lines.add(row(8, {cutLabel("The index of the search does not fit the notes. The notes themselves are not concerned."), repair, spring()}));
        }
        text("Attachments", "side-heading");
        if (report.files.empty())
            text(report.attachments == 0 ? std::string("There are none.") : count(static_cast<std::size_t>(report.attachments), "file") + " with " + core::utils::formatSize(report.bytes) + ": all are there, with their right sizes.", "dim");
        for (std::size_t i = 0; i < std::min(report.files.size(), MOST_ROWS); ++i)
        {
            const auto& each = report.files[i];
            QWidget* note = nullptr;
            if (each.note.deleted)
                note = cutLabel(each.note.title + " (in the trash)");
            else
                note = linkButton(each.note.title, [&, id = each.note.id] {
                    chosen = id;
                    dialog.finish(nullptr);
                });
            lines.add(row(6, {note, cutLabel(each.attachment.fileName), cutLabel(each.missing ? "its file is missing" : "has " + core::utils::formatSize(each.size) + " instead of " + core::utils::formatSize(each.attachment.size), "dim"), spring()}));
        }
        rest(report.files.size());
        if (!report.strangers.empty())
        {
            text("Files that belong to no note", "side-heading");
            text("They do no harm. Nothing of the vault shows them.", "dim");
            for (std::size_t i = 0; i < std::min(report.strangers.size(), MOST_ROWS); ++i)
                lines.add(row(0, {linkButton(report.strangers[i].lexically_relative(host.vault().attachmentsDirectory()).string(), [&host, folder = report.strangers[i].parent_path()] { host.openExternally(folder.string()); }), spring()}));
            rest(report.strangers.size());
        }
        dialog.setContent(lines.scrolled(px(640), px(360)));
        (void)dialog.wait();
        return chosen;
    }

    namespace
    {
        std::string counted(int number, const std::string& one) { return std::to_string(number) + " " + one + (number == 1 ? "" : "s"); }

        /// Asks what is to be replaced by what, and in which of the notes that have it.
        class ReplaceBox : public Box
        {
        public:
            ReplaceBox(Host& host, Id treeId) : Box(owner(host), "Replace in many notes", "Replace a text in the texts of notes"), store_(host.vault().store()), treeId_(treeId), hasHistory_(host.settings().historyCount > 0)
            {
                addCancel();
                replace_ = addButton("Replace", Place::Accept);
                wanted_->setPlaceholderText("Text to find");
                replacement_->setPlaceholderText("Text to put in its place; empty removes it");
                scope_->addItem("All trees");
                if (const auto tree = store_.tree(treeId))
                    scope_->addItem(qs("The tree '" + tree->name + "'"));

                auto* fields = new QWidget;
                auto* grid = new QGridLayout(fields);
                grid->setContentsMargins(0, 0, 0, 0);
                grid->setHorizontalSpacing(10);
                grid->setVerticalSpacing(6);
                grid->setColumnStretch(1, 1);
                grid->addWidget(label("Find"), 0, 0);
                grid->addWidget(wanted_, 0, 1);
                grid->addWidget(label("Replace with"), 1, 0);
                grid->addWidget(replacement_, 1, 1);
                grid->addWidget(label("In"), 2, 0);
                grid->addWidget(scope_, 2, 1, Qt::AlignLeft);
                setContent(column(8, {fields, row(14, {matchCase_, words_, spring()}), summary_, lines_.scrolled(px(620), px(320))}));
                setFirst(wanted_);

                // A moment after the last change of a field: a vault may be large.
                timer_.setSingleShot(true);
                timer_.setInterval(200);
                connect(&timer_, &QTimer::timeout, this, [this] { update(); });
                const auto soon = [this] {
                    isOld_ = true;
                    replace_->setEnabled(false);
                    timer_.start();
                };
                for (const auto* field : {wanted_, replacement_})
                    connect(field, &QLineEdit::textChanged, this, soon);
                for (const auto* check : {matchCase_, words_})
                    connect(check, &QCheckBox::toggled, this, soon);
                connect(scope_, &QComboBox::currentIndexChanged, this, soon);
                update();
            }

            /// True if the user agrees.
            bool ask()
            {
                const bool agreed = wait() == replace_;
                timer_.stop();
                return agreed;
            }
            [[nodiscard]] const ReplaceOptions& options() const { return options_; }
            /// The notes that are to be changed.
            [[nodiscard]] std::vector<Id> chosen() const
            {
                std::vector<Id> notes;
                for (std::size_t i = 0; i < plan_.hits.size(); ++i)
                    if (!leftOut_.contains(plan_.hits[i].note.id) && (i < MOST_ROWS || (others_ != nullptr && others_->isChecked())))
                        notes.push_back(plan_.hits[i].note.id);
                return notes;
            }

        private:
            void update()
            {
                isOld_ = false;
                const ReplaceOptions before = std::exchange(options_, {str(wanted_->text()), str(replacement_->text()), matchCase_->isChecked(), words_->isChecked(), scope_->currentIndex() == 1 ? treeId_ : 0});
                // Another replacement finds the same notes: only what comes of them is another text.
                if (before.wanted == options_.wanted && before.matchCase == options_.matchCase && before.wholeWords == options_.wholeWords && before.treeId == options_.treeId)
                    for (std::size_t i = 0; i < results_.size(); ++i)
                        results_[i]->setText(qs(replaceAll(plan_.hits[i].before, options_)));
                else
                    search();
                tell();
            }

            void search()
            {
                plan_ = options_.wanted.empty() ? ReplacePlan{} : planReplace(store_, options_);
                results_.clear();
                others_ = nullptr;
                clear(lines_.layout);
                for (std::size_t i = 0; i < std::min(plan_.hits.size(), MOST_ROWS); ++i)
                    addHit(plan_.hits[i]);
                if (plan_.hits.size() > MOST_ROWS)
                    addHidden();
                lines_.layout->addStretch(1);
            }

            void addHit(const ReplaceHit& hit)
            {
                auto* check = new QCheckBox(plain(hit.note.title + "  (" + std::to_string(hit.count) + ")"));
                check->setChecked(!leftOut_.contains(hit.note.id));
                connect(check, &QCheckBox::toggled, this, [this, id = hit.note.id](bool isChosen) {
                    if (isChosen)
                        leftOut_.erase(id);
                    else
                        leftOut_.insert(id);
                    tell();
                });
                auto *before = cutLabel(hit.before, "diff-removed diff-line"), *after = cutLabel(hit.after, "diff-added diff-line");
                results_.push_back(after);
                auto* all = new QWidget; // few widgets: there may be hundreds of notes
                auto* lines = new QVBoxLayout(all);
                lines->setContentsMargins(0, 0, 0, 0);
                lines->setSpacing(1);
                lines->addWidget(check, 0, Qt::AlignLeft);
                auto* texts = new QVBoxLayout;
                texts->setContentsMargins(24, 0, 0, 0);
                texts->addWidget(before, 0, Qt::AlignLeft);
                texts->addWidget(after, 0, Qt::AlignLeft);
                lines->addLayout(texts);
                lines_.add(all);
            }

            /// What is said of the notes that are not listed. Nobody has seen them, so they are changed only if the user says so.
            void addHidden()
            {
                // One that was left out while it was listed stays so when a wider search moves it down here.
                const auto hidden = std::ranges::subrange(plan_.hits.begin() + static_cast<std::ptrdiff_t>(MOST_ROWS), plan_.hits.end());
                const auto out = std::ranges::count_if(hidden, [this](const ReplaceHit& hit) { return leftOut_.contains(hit.note.id); });
                const auto more = std::ssize(hidden) - out;
                if (more > 0)
                {
                    others_ = new QCheckBox(qs(more == 1 ? "Change the other note, too, which is not listed here" : "Change the " + std::to_string(more) + " other notes, too, which are not listed here"));
                    connect(others_, &QCheckBox::toggled, this, [this] { tell(); });
                    lines_.add(row(0, {others_, spring()}));
                }
                if (out > 0)
                    lines_.add(styledLabel(out == 1 ? "One more note, which you have left out, is not listed here." : std::to_string(out) + " more notes, which you have left out, are not listed here.", "dim"));
            }

            /// Says what will happen, and whether it can.
            void tell()
            {
                const auto ids = chosen();
                const std::set<Id> notes(ids.begin(), ids.end());
                int places = 0, all = 0;
                for (const auto& hit : plan_.hits)
                {
                    all += hit.count;
                    places += notes.contains(hit.note.id) ? hit.count : 0;
                }
                std::string text = options_.wanted.empty() ? "" : plan_.hits.empty() ? "Nothing found." : counted(all, "place") + " in " + counted(static_cast<int>(plan_.hits.size()), "note") + ".";
                if (!plan_.hits.empty())
                    text += " " + (notes.empty() ? std::string("None is chosen.") : counted(places, "place") + " in " + counted(static_cast<int>(notes.size()), "note") + " will change.");
                if (plan_.isProtected > 0)
                    text += " " + std::to_string(plan_.isProtected) + (plan_.isProtected == 1 ? " protected note has" : " protected notes have") + " the text too and will not change.";
                if (plan_.encrypted > 0)
                    text += " Encrypted notes are left out.";
                if (!hasHistory_ && !plan_.hits.empty())
                    text += " The settings keep no earlier states, so this cannot be taken back.";
                summary_->setText(qs(text));
                replace_->setEnabled(!isOld_ && !notes.empty());
            }

            Store& store_;
            Id treeId_;
            bool hasHistory_;
            QPushButton* replace_;
            QLineEdit *wanted_ = new LineField, *replacement_ = new LineField;
            QCheckBox *matchCase_ = new QCheckBox("Match case"), *words_ = new QCheckBox("Whole words only");
            QComboBox* scope_ = new QComboBox;
            QLabel* summary_ = wrappedLabel("", "dim");
            Lines lines_{6};
            QTimer timer_;
            ReplacePlan plan_;
            ReplaceOptions options_;
            bool isOld_ = false;          ///< the fields have changed since: what is replaced is what was shown
            std::set<Id> leftOut_;        ///< stay so, whatever is typed: nobody wants to look through the list again for a letter
            std::vector<QLabel*> results_; ///< the lines of the notes that are listed, as they would be
            QCheckBox* others_ = nullptr; ///< for those that are not listed, if there are any
        };
    }

    bool replaceInNotes(Host& host, Id treeId)
    {
        ReplaceBox dialog(host, treeId);
        if (!dialog.ask())
            return false;
        const std::vector<Id> notes = dialog.chosen();
        try
        {
            const int changed = applyReplace(host.vault().store(), dialog.options(), notes);
            host.showStatus(std::to_string(changed) + (changed == 1 ? " place" : " places") + " changed in " + std::to_string(notes.size()) + (notes.size() == 1 ? " note." : " notes.") +
                            (host.settings().historyCount > 0 ? " The texts before are in the history of the notes." : ""));
            return changed > 0;
        }
        catch (const std::exception& error)
        {
            showError(host, "Nothing was replaced.", error.what());
            return false;
        }
    }
}

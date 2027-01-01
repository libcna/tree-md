#include "treemd/ui/VaultChooser.hpp"

#include <algorithm>

#include "treemd/core/Platform.hpp"
#include "treemd/ui/Dialogs.hpp"

namespace treemd::ui
{
    using treemd::core::VaultState;
    using treemd::core::Vault;
    namespace
    {
        namespace fs = std::filesystem;

        std::string describe(const VaultState& state)
        {
            using Kind = VaultState::Kind;
            switch (state.kind)
            {
            case Kind::Missing: return "Not there now";
            case Kind::Older: return "Of an older version; opening upgrades it";
            case Kind::Unreleased: return "Of a version of Tree MD that was never released";
            case Kind::Newer: return "Of a newer version of Tree MD";
            case Kind::Foreign: return "Not a vault of Tree MD";
            case Kind::Ready: break;
            }
            return "Changed " + core::utils::formatTime(state.changedAt);
        }

        Row rowOf(const fs::path& directory, const VaultState& state)
        {
            return {.lines = {{{directory.filename().string(), Run::Look::Bold}}, {{directory.string(), Run::Look::Path}}}, .end = describe(state), .snippet = {}};
        }
    }

    VaultChooser::VaultChooser(const std::vector<fs::path>& known, Actions actions) : actions_(std::move(actions))
    {
        list_ = new RowList("There is no vault yet. Make a new one, or open the folder of one that you have.");
        list_->setMinimumSize(px(560), px(200));
        list_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        message_ = wrappedLabel("", "error-text");
        open_ = button("Open", [this] { openSelected(true); });
        new_ = button("New vault…", [this] { makeNew(); });
        forget_ = button("Remove from the list", [this] {
            const int at = list_->currentRow();
            if (const Entry* entry = selected())
            {
                actions_.forget(entry->directory);
                entries_.erase(entries_.begin() + at);
                delete list_->takeItem(at);
                showSelected();
            }
        });
        auto* buttons = row(8, {new_, button("Open another folder…", [this] { openOther(); }), button("Restore a backup…", [this] { restore(); }),
                                actions_.connect ? button("From GitHub…", [this] { fetch(); }) : nullptr, forget_, spring(), open_});
        auto* all = new QVBoxLayout(this);
        all->setContentsMargins(0, 0, 0, 0);
        all->setSpacing(px(10));
        all->addWidget(list_, 1);
        all->addWidget(message_);
        all->addWidget(buttons);

        for (const auto& directory : known)
        {
            entries_.push_back({directory, Vault::look(directory)});
            list_->add(rowOf(directory, entries_.back().state));
        }
        QObject::connect(list_, &QListWidget::itemSelectionChanged, this, [this] { showSelected(); });
        QObject::connect(list_, &QListWidget::itemDoubleClicked, this, [this] { openSelected(false); });
        filterKeys(list_, [this](QKeyEvent& event) {
            if (event.key() != Qt::Key_Return && event.key() != Qt::Key_Enter)
                return false;
            openSelected(false);
            return true;
        });
        if (!known.empty())
            list_->setCurrentRow(0);
        showSelected();
    }

    QSize VaultChooser::sizeHint() const { return {px(720), px(300) + QWidget::sizeHint().height() - list_->sizeHint().height()}; }

    void VaultChooser::focus() { (entries_.empty() ? static_cast<QWidget*>(new_) : list_)->setFocus(); }

    VaultChooser::Entry* VaultChooser::selected()
    {
        const int index = list_->selectedItems().isEmpty() ? -1 : list_->currentRow();
        return index >= 0 && index < static_cast<int>(entries_.size()) ? &entries_[static_cast<std::size_t>(index)] : nullptr;
    }

    void VaultChooser::showSelected()
    {
        const Entry* entry = selected();
        say("");
        forget_->setEnabled(entry != nullptr);
        open_->setEnabled(entry != nullptr && entry->state.canBeOpened());
        open_->setText(entry != nullptr && entry->state.kind == VaultState::Kind::Older ? "Upgrade and open" : "Open");
    }

    void VaultChooser::say(const std::string& text)
    {
        message_->setText(qs(text));
        message_->setVisible(!text.empty());
    }

    void VaultChooser::openSelected(bool upgrade)
    {
        Entry* const entry = selected();
        if (entry == nullptr)
            return;
        // The disk may have gone or come since the list was made.
        entry->state = Vault::look(entry->directory);
        list_->change(list_->currentRow(), rowOf(entry->directory, entry->state));
        showSelected();
        if (entry->state.kind == VaultState::Kind::Older && !upgrade)
        {
            // Not by a double click or the enter key, which are quickly done.
            say("Older versions of Tree MD cannot open this vault any more after it is upgraded. Press the button to do it.");
            open_->setFocus();
        }
        else if (entry->state.canBeOpened())
            actions_.open(entry->directory);
        else
            say(entry->directory.string() + ": " + describe(entry->state) + ".");
    }

    void VaultChooser::openOther()
    {
        const Entry* entry = selected();
        const auto directory = dialogs::chooseFolder(this, "Which folder is the vault?", entry != nullptr ? entry->directory.parent_path() : core::AppConfig::defaultVaultDirectory().parent_path());
        if (!directory)
            return;
        // It is only put into the list, where it says what opening would do.
        const VaultState state = Vault::look(*directory);
        if (state.kind == VaultState::Kind::Missing)
            return say("There is no vault in " + directory->string() + ".");
        auto at = std::ranges::find(entries_, *directory, &Entry::directory);
        if (at == entries_.end())
        {
            at = entries_.insert(entries_.begin(), {*directory, state});
            list_->add(rowOf(*directory, state));
            list_->insertItem(0, list_->takeItem(list_->count() - 1));
        }
        list_->setCurrentRow(static_cast<int>(at - entries_.begin()));
        list_->scrollToItem(list_->currentItem());
        showSelected();
        if (state.kind == VaultState::Kind::Ready)
            actions_.open(*directory);
    }

    void VaultChooser::makeNew()
    {
        const fs::path usual = core::AppConfig::defaultVaultDirectory();
        std::error_code error;
        if (const auto directory = dialogs::askNewVault(this, "New vault", "A folder of this name is made there. It holds the notes in one database, and their attachments.", "Make the vault",
                                                        fs::exists(usual, error) ? std::string() : usual.filename().string()))
            actions_.open(*directory);
    }

    void VaultChooser::restore()
    {
        if (const auto directory = dialogs::restoreVault(this))
            actions_.open(*directory);
    }

    void VaultChooser::fetch()
    {
        if (const auto fetched = dialogs::fetchVault(this))
        {
            actions_.connect(fetched->directory, fetched->account);
            actions_.open(fetched->directory);
        }
    }
}

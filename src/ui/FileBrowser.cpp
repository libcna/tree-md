// Choosing folders and files. The dialog of the system is not used, so that it looks and works the same everywhere.
#include <algorithm>

#include <QBoxLayout>
#include <QCheckBox>
#include <QKeyEvent>
#include <QLineEdit>

#include "core/Platform.hpp"
#include "ui/Dialogs.hpp"
#include "ui/Widgets.hpp"
#if defined(__EMSCRIPTEN__)
#include "browser/Browser.hpp"
#endif

namespace treemd::ui::dialogs
{
    namespace
    {
        namespace fs = std::filesystem;
        struct Entry
        {
            fs::path path;
            bool folder = false;
            std::int64_t size = 0;
        };

        /// The folders of those from @p each on, and the files if @p files, by their names.
        std::vector<Entry> entriesOf(fs::directory_iterator each, bool files, bool hidden)
        {
            std::vector<Entry> entries;
            for (std::error_code error; !error && each != fs::directory_iterator(); each.increment(error))
            {
                std::error_code ignored;
                const std::string name = each->path().filename().string();
                const bool isFolder = each->is_directory(ignored);
                if ((name.starts_with('.') && !hidden) || (!isFolder && (!files || !each->is_regular_file(ignored))))
                    continue;
                entries.push_back({each->path(), isFolder, isFolder ? 0 : static_cast<std::int64_t>(each->file_size(ignored))});
            }
            std::ranges::sort(entries, {}, [](const Entry& entry) { return std::pair(!entry.folder, searchKey(entry.path.filename().string())); });
            return entries;
        }

        /// Shows the content of folders until the user has chosen one, or files in one.
        class Browser : public Box
        {
        public:
            Browser(QWidget* owner, const std::string& title, const std::string& action, bool files) : Box(owner, title, title), files_(files)
            {
                addCancel();
                accept_ = addButton(action, Place::Accept);
                place_ = new QLineEdit;
                list_ = new Sized<RowList>(QSize(px(620), px(340)), files ? "Nothing here" : "No folders here");
                if (files)
                    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
                hidden_ = new QCheckBox("Show hidden");
                message_ = wrappedLabel("", "error-text");

                auto* top = row(4, {toolButton("▲", "The folder above (Backspace in the list)", [this] { showFolder(shown_.parent_path()); })});
                for (const auto& drive : platform::drives())
                    top->layout()->addWidget(toolButton(drive.root_name().string(), "The drive " + drive.root_name().string(), [this, drive] { showFolder(drive); }));
                top->layout()->addWidget(toolButton("Home", "Your home folder", [this] { showFolder(platform::home()); }));
                top->layout()->addWidget(place_);
                if (!files)
                    top->layout()->addWidget(toolButton("New folder…", "Make a folder in this one", [this] { makeFolder(); }));
                setContent(column(6, {top, list_, hidden_, message_}));
                setFirst(list_);

                connect(list_, &QListWidget::itemSelectionChanged, this, [this] { enable(); });
                connect(list_, &QListWidget::itemDoubleClicked, this, [this] { enter(); });
                connect(hidden_, &QCheckBox::clicked, this, [this] { showFolder(shown_); });
                filterKeys(list_, [this](QKeyEvent& event) {
                    if (event.key() == Qt::Key_Return || event.key() == Qt::Key_Enter)
                        enter();
                    else if (event.key() == Qt::Key_Backspace)
                        showFolder(shown_.parent_path());
                    else if (event.key() == Qt::Key_Down && list_->selectedItems().isEmpty() && list_->count() > 0)
                        list_->setCurrentRow(0);
                    else
                        return false;
                    return true;
                });
                filterKeys(place_, [this](QKeyEvent& event) {
                    if (event.key() != Qt::Key_Return && event.key() != Qt::Key_Enter)
                        return false;
                    goToTyped();
                    return true;
                });
            }

            /// Shows a folder; false, with a message, if that is not possible.
            bool showFolder(const fs::path& wanted)
            {
                std::error_code error;
                const fs::path folder = fs::weakly_canonical(wanted, error);
                const fs::directory_iterator first(folder, error);
                if (error)
                {
                    message_->setText(qs("'" + wanted.string() + "' cannot be opened: " + error.message()));
                    return false;
                }
                shown_ = folder;
                list_->clear(); // before the entries: it asks for those that are selected
                entries_ = entriesOf(first, files_, hidden_->isChecked());
                message_->clear();
                place_->setText(qs(folder.string()));
                for (const auto& entry : entries_)
                    list_->add({{{{(entry.folder ? "▸ " : "    ") + entry.path.filename().string()}}}, entry.folder ? std::string() : formatSize(entry.size)});
                enable();
                return true;
            }

            std::vector<fs::path> choose()
            {
                if (wait() != accept_)
                    return {};
                return !files_ ? std::vector{shown_} : typed_.empty() ? selected() : std::vector{typed_};
            }

        private:
            /// The files that are selected.
            [[nodiscard]] std::vector<fs::path> selected() const
            {
                std::vector<fs::path> chosen;
                for (int i = 0; i < list_->count(); ++i)
                    if (const auto& entry = entries_[static_cast<std::size_t>(i)]; !entry.folder && list_->item(i)->isSelected())
                        chosen.push_back(entry.path);
                return chosen;
            }
            void enable() { accept_->setEnabled(!files_ || !selected().empty()); }

            /// Goes into the folder that is selected, or takes the files.
            void enter()
            {
                const auto* item = list_->currentItem();
                if (item == nullptr || !item->isSelected())
                    return;
                const Entry entry = entries_[static_cast<std::size_t>(list_->currentRow())];
                if (entry.folder)
                    showFolder(entry.path);
                else
                    finish(accept_);
            }

            /// A path can be typed: a folder is opened, a file is chosen.
            void goToTyped()
            {
                fs::path wanted = trim(str(place_->text()));
                if (wanted.string().starts_with("~"))
                    wanted = platform::home() / fs::path(wanted.string().substr(1)).relative_path();
                if (wanted.is_relative())
                    wanted = shown_ / wanted;
                std::error_code error;
                if (files_ && fs::is_regular_file(wanted, error))
                {
                    typed_ = wanted;
                    finish(accept_);
                }
                else
                    showFolder(wanted);
            }

            void makeFolder()
            {
                const auto name = askText(this, "New folder", "Name:");
                if (!name)
                    return;
                std::error_code error;
                const fs::path folder = shown_ / sanitizeFileName(*name);
                if (fs::create_directory(folder, error))
                    showFolder(folder);
                else
                    message_->setText(qs("'" + folder.string() + "' could not be made" + (error ? ": " + error.message() : std::string(", as it is there already."))));
            }

            bool files_;
            fs::path shown_, typed_;
            std::vector<Entry> entries_; ///< of the rows of the list
            QPushButton* accept_;
            QLineEdit* place_;
            RowList* list_;
            QCheckBox* hidden_;
            QLabel* message_;
        };

        std::vector<fs::path> browse(QWidget* window, const std::string& title, const std::string& action, const fs::path& start, bool files)
        {
            Browser browser(owner(window), title, action, files);
            if (!browser.showFolder(start))
                browser.showFolder(platform::home());
            return browser.choose();
        }
    }

    std::optional<std::filesystem::path> chooseFolder(Host& host, const std::string& title, const std::filesystem::path& start) { return chooseFolder(host.widget(), title, start); }

    std::optional<std::filesystem::path> chooseFolder(QWidget* window, const std::string& title, const std::filesystem::path& start)
    {
        const auto chosen = browse(window, title, "Select this folder", start.empty() ? platform::home() : start, false);
        return chosen.empty() ? std::nullopt : std::optional(chosen.front());
    }

    Given::~Given()
    {
        std::error_code error;
        for (const auto& folder : folders_)
            std::filesystem::remove_all(folder, error);
    }

    Given chooseFiles(Host& host, const std::string& title, const std::filesystem::path& start) { return chooseFiles(host.widget(), title, start); }

#if defined(__EMSCRIPTEN__)
    Given chooseFiles(QWidget*, const std::string&, const std::filesystem::path&)
    {
        const auto folder = browser::upload();
        std::vector<std::filesystem::path> files;
        for (const auto& file : std::filesystem::directory_iterator(folder))
            files.push_back(file.path());
        std::ranges::sort(files);
        return Given(std::move(files), {folder});
    }
    Given chooseTarget(Host&, const std::string&, const std::filesystem::path&)
    {
        const auto folder = browser::folderToDownload();
        return Given({folder}, {folder});
    }
    Given given(std::vector<std::filesystem::path> files)
    {
        auto folders = browser::copiesOf(files);
        return Given(std::move(files), std::move(folders));
    }
    void handOver(const std::filesystem::path& path) { browser::download(path); }
#else
    Given chooseFiles(QWidget* window, const std::string& title, const std::filesystem::path& start) { return Given(browse(window, title, "Choose", start.empty() ? platform::home() : start, true)); }
    Given chooseTarget(Host& host, const std::string& title, const std::filesystem::path& start)
    {
        const auto folder = chooseFolder(host, title, start);
        return folder ? Given({*folder}) : Given();
    }
    Given given(std::vector<std::filesystem::path> files) { return Given(std::move(files)); }
    void handOver(const std::filesystem::path&) {}
#endif
}

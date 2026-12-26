// Choosing folders and files. The dialog of CNAUI is not used: what it asks in windows of its own ("New Folder", or that a file
// does not exist) belongs to the wrong window, and then neither window takes keys or the mouse any more.
#include <algorithm>

#include <CNAUI/scene/control/SelectionMode.hpp>

#include "core/Platform.hpp"
#include "ui/Dialogs.hpp"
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
        using EntryPtr = std::shared_ptr<Entry>;

        class EntryCell : public ListCell<EntryPtr>
        {
        public:
            EntryCell()
            {
                size_->getStyleClass().addAll("dim", "small");
                line_->getChildren().addAll(std::vector<NodePtr>{name_, spring(), size_});
                setPrefWidth(0);
            }

        protected:
            void updateItem(const EntryPtr& entry, bool empty) override
            {
                ListCell::updateItem(entry, empty);
                setGraphic(empty || !entry ? nullptr : NodePtr(line_));
                if (empty || !entry)
                    return;
                name_->setText((entry->folder ? "▸ " : "    ") + entry->path.filename().string());
                size_->setText(entry->folder ? std::string() : formatSize(entry->size));
            }

        private:
            std::shared_ptr<Label> name_ = std::make_shared<Label>(), size_ = std::make_shared<Label>();
            std::shared_ptr<HBox> line_ = std::make_shared<HBox>(6.0);
        };

        std::vector<fs::path> browse(stage::Window& window, const std::string& title, const std::string& action, const fs::path& start, bool files)
        {
            Dialog<std::vector<fs::path>> dialog;
            dialog.initOwner(owner(window));
            dialog.setTitle(title);
            dialog.setHeaderText(title);
            dialog.setResizable(true);
            const ButtonType accept(action, ButtonBar::ButtonData::OK_DONE);
            dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{accept, ButtonType::CANCEL});

            auto place = std::make_shared<TextField>();
            HBox::setHgrow(place, Priority::ALWAYS);
            auto list = std::make_shared<ListView<EntryPtr>>();
            list->setCellFactory([](auto&) { return std::make_shared<EntryCell>(); });
            list->setPlaceholder(styledLabel(files ? "Nothing here" : "No folders here", "dim"));
            list->setPrefSize(px(620), px(340));
            if (files)
                list->getSelectionModel()->setSelectionMode(SelectionMode::MULTIPLE);
            auto hidden = std::make_shared<CheckBox>("Show hidden");
            auto message = styledLabel("", "error-text");
            message->setWrapText(true);

            fs::path shown;
            const auto open = [&shown, files, place = place.get(), list = list.get(), hidden = hidden.get(), message = message.get()](const fs::path& wanted) {
                std::error_code error;
                const fs::path folder = fs::weakly_canonical(wanted, error);
                std::vector<EntryPtr> entries;
                fs::directory_iterator each(folder, error);
                if (error)
                {
                    message->setText("'" + wanted.string() + "' cannot be opened: " + error.message());
                    return false;
                }
                for (; !error && each != fs::directory_iterator(); each.increment(error))
                {
                    std::error_code ignored;
                    const std::string name = each->path().filename().string();
                    const bool isFolder = each->is_directory(ignored);
                    if ((name.starts_with('.') && !hidden->isSelected()) || (!isFolder && (!files || !each->is_regular_file(ignored))))
                        continue;
                    entries.push_back(std::make_shared<Entry>(Entry{each->path(), isFolder, isFolder ? 0 : static_cast<std::int64_t>(each->file_size(ignored))}));
                }
                std::ranges::sort(entries, {}, [](const EntryPtr& entry) { return std::pair(!entry->folder, searchKey(entry->path.filename().string())); });
                shown = folder;
                message->setText("");
                place->setText(folder.string());
                list->getItems().setAll(entries);
                if (!entries.empty())
                    list->scrollTo(0);
                return true;
            };
            if (!open(start))
                open(platform::home());

            const auto selected = [list = list.get()] {
                std::vector<fs::path> chosen;
                for (const int index : list->getSelectionModel()->getSelectedIndices())
                    if (index >= 0 && index < list->getItems().size() && !list->getItems().get(index)->folder)
                        chosen.push_back(list->getItems().get(index)->path);
                return chosen;
            };
            const auto enter = [&dialog, open, selected, files, list = list.get()] {
                const int index = list->getSelectionModel()->getSelectedIndex();
                if (index < 0 || index >= list->getItems().size())
                    return;
                const auto entry = list->getItems().get(index);
                if (entry->folder)
                    open(entry->path);
                else if (files)
                    dialog.setResult(selected());
            };
            list->setOnMouseClicked([enter](MouseEvent& event) {
                if (event.getButton() == MouseButton::PRIMARY && event.getClickCount() == 2)
                    enter();
            });
            list->addEventFilter(KeyEvent::KEY_PRESSED, [enter, open, &shown](KeyEvent& event) {
                if (event.getCode() == KeyCode::ENTER)
                    enter();
                else if (event.getCode() == KeyCode::BACK_SPACE)
                    open(shown.parent_path());
                else
                    return;
                event.consume();
            });
            // A path can be typed: a folder is opened, a file is chosen.
            place->addEventFilter(KeyEvent::KEY_PRESSED, [&dialog, &shown, open, files, place = place.get()](KeyEvent& event) {
                if (event.getCode() != KeyCode::ENTER)
                    return;
                event.consume();
                fs::path wanted = trim(place->getText());
                if (wanted.string().starts_with("~"))
                    wanted = platform::home() / fs::path(wanted.string().substr(1)).relative_path();
                if (wanted.is_relative())
                    wanted = shown / wanted;
                std::error_code error;
                if (files && fs::is_regular_file(wanted, error))
                    dialog.setResult(std::vector{wanted});
                else
                    open(wanted);
            });
            hidden->setOnAction([open, &shown] { open(shown); });

            auto top = std::make_shared<HBox>(4.0, toolButton("▲", "The folder above (Backspace in the list)", [open, &shown] { open(shown.parent_path()); }),
                                              toolButton("Home", "Your home folder", [open] { open(platform::home()); }), place);
            top->setAlignment(Pos::CENTER_LEFT);
            int at = 1;
            for (const auto& drive : platform::drives())
                top->getChildren().add(at++, toolButton(drive.root_name().string(), "The drive " + drive.root_name().string(), [open, drive] { open(drive); }));
            if (!files)
                top->getChildren().add(toolButton("New folder…", "Make a folder in this one", [&window, open, &shown, message = message.get()] {
                    const auto name = askText(window, "New folder", "Name:");
                    if (!name)
                        return;
                    std::error_code error;
                    const fs::path folder = shown / sanitizeFileName(*name);
                    if (fs::create_directory(folder, error))
                        open(folder);
                    else
                        message->setText("'" + folder.string() + "' could not be made" + (error ? ": " + error.message() : std::string(", as it is there already.")));
                }));
            auto content = std::make_shared<VBox>(6.0, top, list, hidden, message);
            VBox::setVgrow(list, Priority::ALWAYS);
            dialog.getDialogPane()->setContent(content);
            if (files)
                if (const auto button = dialog.getDialogPane()->lookupButton(accept))
                {
                    button->setDisable(true);
                    list->getSelectionModel()->selectedIndexProperty().addListener([button = button.get(), selected](const auto&, const int&, const int&) { button->setDisable(selected().empty()); });
                }
            dialog.setResultConverter([&shown, accept, files, selected](const std::optional<ButtonType>& button) -> std::optional<std::vector<fs::path>> {
                if (button != accept)
                    return std::nullopt;
                return files ? selected() : std::vector{shown};
            });
            dialog.setOnShown([list](DialogEvent&) { application::Platform::runLater([list] { list->requestFocus(); }); });
            return wait(dialog).value_or(std::vector<fs::path>{});
        }
    }

    std::optional<std::filesystem::path> chooseFolder(Host& host, const std::string& title, const std::filesystem::path& start) { return chooseFolder(static_cast<stage::Window&>(host.stage()), title, start); }

    std::optional<std::filesystem::path> chooseFolder(stage::Window& window, const std::string& title, const std::filesystem::path& start)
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

    Given chooseFiles(Host& host, const std::string& title, const std::filesystem::path& start) { return chooseFiles(static_cast<stage::Window&>(host.stage()), title, start); }

#if defined(__EMSCRIPTEN__)
    Given chooseFiles(stage::Window&, const std::string&, const std::filesystem::path&)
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
    Given chooseFiles(stage::Window& window, const std::string& title, const std::filesystem::path& start) { return Given(browse(window, title, "Choose", start.empty() ? platform::home() : start, true)); }
    Given chooseTarget(Host& host, const std::string& title, const std::filesystem::path& start)
    {
        const auto folder = chooseFolder(host, title, start);
        return folder ? Given({*folder}) : Given();
    }
    Given given(std::vector<std::filesystem::path> files) { return Given(std::move(files)); }
    void handOver(const std::filesystem::path&) {}
#endif
}

#include <CNAUI/scene/control/ProgressBar.hpp>

#include <condition_variable>
#include <mutex>
#include <thread>

#include "ui/Dialogs.hpp"

namespace treemd::ui::dialogs
{
    std::chrono::milliseconds workPatience{400};

#if defined(__EMSCRIPTEN__)
    // A page has no threads: it stands still until the work is done.
    bool work(stage::Window&, const std::string&, const std::function<bool(const WorkProgress&, const std::atomic<bool>&)>& task) { return task([](std::uint64_t, std::uint64_t) {}, false); }
#else
    bool work(stage::Window& window, const std::string& header, const std::function<bool(const WorkProgress&, const std::atomic<bool>&)>& task)
    {
        struct State
        {
            std::atomic<bool> cancelled = false;
            std::mutex mutex;
            std::condition_variable ended;
            bool isEnded = false, isDone = false;
            std::exception_ptr failure;
            // For the thread of the window only.
            Dialog<ButtonType>* dialog = nullptr;
            ProgressBar* bar = nullptr;
            Label* text = nullptr;
        };
        const auto state = std::make_shared<State>();
        std::jthread worker([state, &task] {
            auto told = std::chrono::steady_clock::now();
            const WorkProgress progress = [&](std::uint64_t done, std::uint64_t all) {
                const auto now = std::chrono::steady_clock::now();
                if (now - told < std::chrono::milliseconds(100))
                    return;
                told = now;
                application::Platform::runLater([state, done, all] {
                    if (state->dialog == nullptr)
                        return;
                    state->bar->setProgress(all == 0 ? 0 : static_cast<double>(done) / static_cast<double>(all));
                    state->text->setText(formatSize(static_cast<std::int64_t>(done)) + " of " + formatSize(static_cast<std::int64_t>(all)));
                });
            };
            bool isDone = false;
            std::exception_ptr failure;
            try
            {
                isDone = task(progress, state->cancelled);
            }
            catch (...)
            {
                failure = std::current_exception();
            }
            {
                const std::scoped_lock lock(state->mutex);
                state->isEnded = true;
                state->isDone = isDone;
                state->failure = failure;
            }
            state->ended.notify_all();
            application::Platform::runLater([state] {
                if (state->dialog != nullptr)
                    state->dialog->setResult(ButtonType::OK);
            });
        });
        bool isShort = false;
        {
            std::unique_lock lock(state->mutex);
            isShort = state->ended.wait_for(lock, workPatience, [&] { return state->isEnded; });
        }
        if (!isShort) // else a dialog would only flash
        {
            Dialog<ButtonType> dialog;
            dialog.initOwner(owner(window));
            dialog.setTitle(APP_NAME);
            dialog.setHeaderText(header);
            dialog.getDialogPane()->getButtonTypes().add(ButtonType::CANCEL);
            auto bar = std::make_shared<ProgressBar>(0.0);
            bar->setPrefWidth(px(420));
            auto text = styledLabel("", "dim small");
            dialog.getDialogPane()->setContent(std::make_shared<VBox>(8.0, bar, text));
            state->dialog = &dialog;
            state->bar = bar.get();
            state->text = text.get();
            (void)wait(dialog);
            state->dialog = nullptr;
            const std::scoped_lock lock(state->mutex);
            if (!state->isEnded)
                state->cancelled = true;
        }
        worker.join(); // it hears of the cancelling with its next piece
        if (state->failure)
            std::rethrow_exception(state->failure);
        return state->isDone;
    }
#endif

    std::optional<std::filesystem::path> askNewVault(stage::Window& window, const std::string& header, const std::string& explanation, const std::string& action, const std::string& name)
    {
        namespace fs = std::filesystem;
        const ButtonType make(action, ButtonBar::ButtonData::OK_DONE);
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(window));
        dialog.setTitle(header);
        dialog.setHeaderText(header);
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{make, ButtonType::CANCEL});
        auto nameField = std::make_shared<TextField>(name);
        nameField->setPromptText("Name");
        auto place = std::make_shared<TextField>(AppConfig::defaultVaultDirectory().parent_path().string());
        place->setPrefColumnCount(34);
        HBox::setHgrow(place, Priority::ALWAYS);
        auto choose = std::make_shared<Button>("Choose…");
        choose->setMinWidth(Region::USE_PREF_SIZE);
        choose->setOnAction([&window, place] {
            if (const auto folder = chooseFolder(window, "Where should the vault be?", place->getText()))
                place->setText(folder->string());
        });
        auto wrong = styledLabel("", "error-text");
        wrong->setWrapText(true);
        wrong->setPrefWidth(px(460));
        auto text = std::make_shared<Label>(explanation);
        text->setWrapText(true);
        text->setPrefWidth(px(460));
        auto placeLine = std::make_shared<HBox>(6.0, place, choose);
        placeLine->setAlignment(Pos::CENTER_LEFT);
        dialog.getDialogPane()->setContent(std::make_shared<VBox>(8.0, text, std::make_shared<Label>("Name"), nameField, std::make_shared<Label>("Place"), placeLine, wrong));
        std::optional<fs::path> made;
        dialog.getDialogPane()->lookupButton(make)->addEventFilter(event::ActionEvent::ACTION, [&](event::ActionEvent& event) {
            const std::string wanted = trim(nameField->getText());
            const fs::path folder = trim(place->getText());
            std::string problem;
            std::error_code failure;
            if (wanted.empty())
                problem = "The vault needs a name.";
            else if (sanitizeFileName(wanted) != wanted)
                problem = "A folder cannot have this name.";
            else if (!folder.is_absolute())
                problem = "The place has to be a whole path.";
            else if (Vault::exists(folder / wanted))
                problem = "There is a vault of this name already.";
            else if (fs::exists(folder / wanted, failure) && !(fs::is_directory(folder / wanted, failure) && fs::is_empty(folder / wanted, failure)))
                problem = "There is a folder or a file of this name already, and it is not empty.";
            if (problem.empty())
            {
                made = folder / wanted;
                return;
            }
            wrong->setText(problem);
            nameField->requestFocus();
            event.consume();
        });
        dialog.setOnShown([nameField](DialogEvent&) { application::Platform::runLater([nameField] { nameField->requestFocus(); }); });
        (void)wait(dialog);
        return made;
    }

    std::optional<std::filesystem::path> restoreVault(stage::Window& window)
    {
        const auto files = chooseFiles(window, "Which full backup do you want to restore?");
        if (files.empty())
            return std::nullopt;
        const auto file = files.front();
        try
        {
            if (const std::string wrong = whyNoFullBackup(file); !wrong.empty())
                throw std::runtime_error(wrong);
            const auto directory = askNewVault(window, "Restore a full backup",
                                               "The backup becomes a vault of its own, in a new folder of this name. The vault that it was made of is not touched.", "Restore", file.stem().string());
            if (!directory || !work(window, "The vault is being restored.", [&](const WorkProgress& progress, const std::atomic<bool>& cancelled) { return restoreFullBackup(file, *directory, progress, cancelled); }))
                return std::nullopt;
            return directory;
        }
        catch (const std::exception& failure)
        {
            showError(window, "The backup could not be restored.", failure.what());
            return std::nullopt;
        }
    }
}

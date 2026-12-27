#include <condition_variable>
#include <mutex>
#include <thread>

#include <QLineEdit>
#include <QProgressBar>

#include "ui/Dialogs.hpp"

namespace treemd::ui::dialogs
{
    std::chrono::milliseconds workPatience{400};

#if defined(__EMSCRIPTEN__)
    // A page has no threads: it stands still until the work is done.
    bool work(QWidget*, const std::string&, const std::function<bool(const WorkProgress&, const std::atomic<bool>&)>& task) { return task([](std::uint64_t, std::uint64_t) {}, false); }
#else
    bool work(QWidget* window, const std::string& header, const std::function<bool(const WorkProgress&, const std::atomic<bool>&)>& task)
    {
        struct State
        {
            std::atomic<bool> cancelled = false;
            std::mutex mutex;
            std::condition_variable ended;
            bool isEnded = false, isDone = false;
            std::exception_ptr failure;
            // For the thread of the window only.
            Box* dialog = nullptr;
            QProgressBar* bar = nullptr;
            QLabel* text = nullptr;
        };
        const auto state = std::make_shared<State>();
        std::jthread worker([state, &task] {
            auto told = std::chrono::steady_clock::now();
            const WorkProgress progress = [&](std::uint64_t done, std::uint64_t all) {
                const auto now = std::chrono::steady_clock::now();
                if (now - told < std::chrono::milliseconds(100))
                    return;
                told = now;
                post([state, done, all] {
                    if (state->dialog == nullptr)
                        return;
                    state->bar->setValue(all == 0 ? 0 : static_cast<int>(static_cast<double>(done) / static_cast<double>(all) * state->bar->maximum()));
                    state->text->setText(qs(formatSize(static_cast<std::int64_t>(done)) + " of " + formatSize(static_cast<std::int64_t>(all))));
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
            post([state] {
                if (state->dialog != nullptr)
                    state->dialog->finish(nullptr);
            });
        });
        bool isShort = false;
        {
            std::unique_lock lock(state->mutex);
            isShort = state->ended.wait_for(lock, workPatience, [&] { return state->isEnded; });
        }
        if (!isShort) // else a dialog would only flash
        {
            Box dialog(owner(window), APP_NAME, header);
            dialog.addCancel();
            auto* bar = new QProgressBar;
            bar->setRange(0, 1000);
            bar->setTextVisible(false);
            bar->setFixedSize(px(420), px(20));
            auto* text = styledLabel("", "dim small");
            dialog.setContent(column(8, {bar, text}));
            state->dialog = &dialog;
            state->bar = bar;
            state->text = text;
            (void)dialog.wait();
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

    std::optional<std::filesystem::path> askNewVault(QWidget* window, const std::string& header, const std::string& explanation, const std::string& action, const std::string& name)
    {
        namespace fs = std::filesystem;
        Box dialog(owner(window), header, header);
        dialog.addCancel();
        auto* make = dialog.addButton(action, Box::Place::Accept);
        auto* nameField = new QLineEdit(qs(name));
        nameField->setPlaceholderText("Name");
        auto* place = new QLineEdit(qs(AppConfig::defaultVaultDirectory().parent_path().string()));
        auto* choose = button("Choose…", [window, place] {
            if (const auto folder = chooseFolder(window, "Where should the vault be?", str(place->text())))
                place->setText(qs(folder->string()));
        });
        auto* wrong = wrappedLabel("", "error-text");
        auto* text = wrappedLabel(explanation);
        text->setMinimumWidth(px(460));
        dialog.setContent(column(8, {text, label("Name"), nameField, label("Place"), row(6, {place, choose}), wrong}));
        dialog.setFirst(nameField);
        std::optional<fs::path> made;
        dialog.setCheck([&](QPushButton* pressed) {
            if (pressed != make)
                return true;
            const std::string wanted = trim(str(nameField->text()));
            const fs::path folder = trim(str(place->text()));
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
                return true;
            }
            wrong->setText(qs(problem));
            nameField->setFocus();
            return false;
        });
        (void)dialog.wait();
        return made;
    }

    std::optional<std::filesystem::path> restoreVault(QWidget* window)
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

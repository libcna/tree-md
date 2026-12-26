// Which pages of a PDF Claude gets.
#include <algorithm>
#include <fstream>

#include "core/Pdf.hpp"
#include "ui/Dialogs.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        constexpr std::uintmax_t MOST_READ = 1024ULL * 1024 * 1024;

        /// "roughly 17 to 51 thousand tokens": by the documentation of the API, 1500 to 3000 for the text of a page and up to 1568 for its picture.
        std::string tokensOf(std::size_t pages) { return "roughly " + std::to_string(std::max<std::size_t>(1, pages * 1500 / 1000)) + " to " + std::to_string((pages * 4568 + 999) / 1000) + " thousand tokens"; }

        std::shared_ptr<pdf::Document> read(Host& host, const std::filesystem::path& file)
        {
            std::shared_ptr<pdf::Document> document;
            if (std::filesystem::file_size(file) > MOST_READ)
                throw std::runtime_error("The file is larger than " + formatSize(static_cast<std::int64_t>(MOST_READ)) + ".");
            (void)work(host.stage(), "The PDF is being read.", [&](const WorkProgress&, const std::atomic<bool>&) {
                std::ifstream in(file, std::ios::binary);
                std::string bytes(static_cast<std::size_t>(std::filesystem::file_size(file)), '\0');
                if (!in.read(bytes.data(), static_cast<std::streamsize>(bytes.size())))
                    throw std::runtime_error("The file cannot be read.");
                document = std::make_shared<pdf::Document>(std::move(bytes));
                return true;
            });
            return document;
        }

        std::optional<ai::Pages> choosePages(Host& host, const std::filesystem::path& file, std::size_t pagesBefore, std::size_t bytesBefore)
        {
            const auto document = read(host, file);
            if (!document)
                return std::nullopt;
            ai::Pages chosen;
            chosen.name = file.filename().string();
            chosen.of = document->pages();

            const ButtonType agree("Add", ButtonBar::ButtonData::OK_DONE);
            Dialog<ButtonType> dialog;
            dialog.initOwner(owner(host));
            dialog.setTitle("Claude");
            dialog.setHeaderText("Which pages of '" + chosen.name + "'?");
            dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{agree, ButtonType::CANCEL});
            auto field = std::make_shared<TextField>(chosen.of <= 20 ? pdf::pagesText(pdf::pagesIn("1-", chosen.of)) : std::string());
            field->setPromptText("1-10, 15");
            auto hint = std::make_shared<Label>("The PDF has " + std::to_string(chosen.of) + (chosen.of == 1 ? " page." : " pages. They are counted from the first one of the file; the numbers printed on them may be others.") + " Only the pages that you choose are sent.");
            auto told = styledLabel("", "dim");
            for (const auto& label : {hint, told})
            {
                label->setWrapText(true);
                label->setPrefWidth(px(440));
                label->setMinHeight(Region::USE_PREF_SIZE);
            }
            const auto button = dialog.getDialogPane()->lookupButton(agree);
            const auto look = [&] {
                std::string problem;
                try
                {
                    chosen.pages = pdf::pagesIn(field->getText(), chosen.of);
                    problem = ai::Pages::problem(pagesBefore + chosen.pages.size(), 0);
                }
                catch (const std::exception& failure)
                {
                    problem = failure.what();
                }
                told->setText(problem.empty() ? std::to_string(chosen.pages.size()) + (chosen.pages.size() == 1 ? " page, " : " pages, ") + tokensOf(chosen.pages.size()) : problem);
                button->setDisable(!problem.empty());
            };
            field->textProperty().addListener([&](const auto&, const std::string&, const std::string&) { look(); });
            look();
            button->addEventFilter(event::ActionEvent::ACTION, [&](event::ActionEvent& event) {
                std::string problem;
                try
                {
                    (void)work(host.stage(), "The pages are being taken out of the PDF.", [&](const WorkProgress&, const std::atomic<bool>&) {
                        chosen.data = document->pick(chosen.pages);
                        return true;
                    });
                    problem = ai::Pages::problem(0, bytesBefore + chosen.data.size());
                }
                catch (const std::exception& failure)
                {
                    problem = failure.what();
                }
                if (problem.empty())
                    return;
                told->setText(problem);
                event.consume();
            });
            dialog.getDialogPane()->setContent(std::make_shared<VBox>(px(8), hint, field, told));
            dialog.setOnShown([field](DialogEvent&) { application::Platform::runLater([field] { field->requestFocus(); }); });
            return wait(dialog) == agree ? std::optional(std::move(chosen)) : std::nullopt;
        }
    }

    std::vector<ai::Pages> choosePdfPages(Host& host, std::size_t pagesBefore, std::size_t bytesBefore)
    {
        static std::filesystem::path last;
        std::vector<ai::Pages> result;
        for (const auto& file : chooseFiles(host, "Choose a PDF", last))
            try
            {
                last = file.parent_path();
                if (auto chosen = choosePages(host, file, pagesBefore, bytesBefore))
                {
                    pagesBefore += chosen->pages.size();
                    bytesBefore += chosen->data.size();
                    result.push_back(std::move(*chosen));
                }
            }
            catch (const std::exception& failure)
            {
                showError(host, "'" + file.filename().string() + "' cannot be used.", failure.what());
            }
        return result;
    }
}

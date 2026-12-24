#include <algorithm>
#include <iterator>
#include <ranges>
#include <set>
#include <utility>

#include <CNAUI/scene/control/ComboBox.hpp>

#include "core/Upkeep.hpp"
#include "core/VaultCheck.hpp"
#include "ui/Dialogs.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        constexpr std::size_t MOST_ROWS = 300; ///< more would only be scrolled past, and take long to make

        std::shared_ptr<Button> noteLink(const std::string& title, std::function<void()> action)
        {
            auto button = std::make_shared<Button>(title);
            button->setMnemonicParsing(false);
            button->getStyleClass().add("link-button");
            button->setOnAction(std::move(action));
            return button;
        }
        std::shared_ptr<Tab> page(const std::string& name, std::size_t count, const std::string& text, const std::shared_ptr<VBox>& rows)
        {
            if (count > MOST_ROWS)
                rows->getChildren().add(styledLabel("… and " + std::to_string(count - MOST_ROWS) + " more", "dim"));
            rows->setPadding(Insets(8));
            auto scroll = std::make_shared<ScrollPane>(rows);
            scroll->setFitToWidth(true);
            scroll->setPrefSize(px(620), px(340));
            VBox::setVgrow(scroll, Priority::ALWAYS);
            auto explanation = styledLabel(text, "dim");
            explanation->setWrapText(true);
            explanation->setPadding(Insets(8));
            return std::make_shared<Tab>(name + " (" + std::to_string(count) + ")", std::make_shared<VBox>(explanation, scroll));
        }
    }

    std::optional<Id> showLinkCheck(Host& host)
    {
        Dialog<Id> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Links and attachments");
        dialog.setHeaderText("What leads nowhere, and what nothing leads to");
        dialog.setResizable(true);
        dialog.getDialogPane()->getButtonTypes().add(ButtonType::CLOSE);
        dialog.setResultConverter([](const std::optional<ButtonType>&) -> std::optional<Id> { return std::nullopt; });
        const auto go = [&dialog](Id id) { return [&dialog, id] { dialog.setResult(id); }; };

        auto pages = std::make_shared<TabPane>();
        pages->setTabClosingPolicy(TabPane::TabClosingPolicy::UNAVAILABLE);
        // Made anew when an attachment was removed.
        const std::function<void()> fill = [&, pages = pages.get()] {
            const int shown = std::max(0, pages->getSelectionModel()->getSelectedIndex());
            const LinkReport report = checkLinks(host.vault());
            const auto first = [](std::size_t count) { return std::min(count, MOST_ROWS); };

            auto broken = std::make_shared<VBox>(2.0);
            for (std::size_t i = 0; i < first(report.broken.size()); ++i)
            {
                const auto& each = report.broken[i];
                auto row = std::make_shared<HBox>(4.0, noteLink(each.source.title, go(each.source.id)), styledLabel("→  " + (isUuid(each.target) ? "a note that was deleted" : each.target), "dim"));
                row->setAlignment(Pos::CENTER_LEFT);
                broken->getChildren().add(row);
            }
            auto alone = std::make_shared<VBox>(2.0);
            for (std::size_t i = 0; i < first(report.alone.size()); ++i)
            {
                auto link = noteLink(report.alone[i].title, go(report.alone[i].id));
                link->setTooltip(std::make_shared<Tooltip>(host.vault().store().pathText(report.alone[i].id)));
                alone->getChildren().add(link);
            }
            auto files = std::make_shared<VBox>(2.0);
            for (std::size_t i = 0; i < first(report.attachments.size()); ++i)
            {
                const auto& each = report.attachments[i];
                auto row = std::make_shared<HBox>(4.0, noteLink(each.note.title, go(each.note.id)), std::make_shared<Label>(each.attachment.fileName),
                                                  styledLabel(each.missing ? "its file is missing" : formatSize(each.attachment.size) + ", not in the text", "dim"), spring());
                if (!each.note.isProtected)
                {
                    auto remove = std::make_shared<Button>("Remove");
                    remove->getStyleClass().add("tool-button");
                    remove->setOnAction([&, id = each.attachment.id, name = each.attachment.fileName] {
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
                        application::Platform::runLater(fill); // the button that calls this goes
                    });
                    row->getChildren().add(remove);
                }
                row->setAlignment(Pos::CENTER_LEFT);
                files->getChildren().add(row);
            }
            pages->getTabs().setAll(std::vector<std::shared_ptr<Tab>>{page("Links to nowhere", report.broken.size(), "No note has the title that these links name. The link in the note offers to create it.", broken),
                                                                      page("Notes without links", report.alone.size(), "No other note links to these, and they link to none.", alone),
                                                                      page("Attachments", report.attachments.size(), "Files that the text of their note does not mention, and files that are missing.", files)});
            pages->getSelectionModel()->select(shown);
        };
        fill();
        dialog.getDialogPane()->setContent(pages);
        return wait(dialog);
    }

    std::optional<Id> showVaultCheck(Host& host)
    {
        const VaultReport report = checkVault(host.vault());
        const auto count = [](std::size_t number, const std::string& one) { return std::to_string(number) + " " + one + (number == 1 ? "" : "s"); };
        Dialog<Id> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Check of the vault");
        dialog.setHeaderText(report.isSound() ? "The vault is sound." : "Something is wrong in the vault.");
        dialog.setResizable(true);
        dialog.getDialogPane()->getButtonTypes().add(ButtonType::CLOSE);
        dialog.setResultConverter([](const std::optional<ButtonType>&) -> std::optional<Id> { return std::nullopt; });

        auto rows = std::make_shared<VBox>(4.0);
        const auto text = [&rows](const std::string& content, const char* style) {
            auto label = styledLabel(content, style);
            label->setWrapText(true);
            rows->getChildren().add(label);
        };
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
                text(report.database[i], "label");
            text("Copy the whole folder of the vault before you do anything else. A backup of the database is beside it if one was made; File, Open another vault can look into a copy.", "dim");
        }
        if (report.searchDamaged)
        {
            auto repair = std::make_shared<Button>("Make it anew");
            auto row = std::make_shared<HBox>(8.0, std::make_shared<Label>("The index of the search does not fit the notes. The notes themselves are not concerned."), repair);
            row->setAlignment(Pos::CENTER_LEFT);
            repair->setOnAction([&host, button = repair.get()] {
                try
                {
                    host.vault().store().rebuildSearch();
                    button->setText("Done");
                    button->setDisable(true);
                }
                catch (const std::exception& error)
                {
                    showError(host, "That did not work.", error.what());
                }
            });
            rows->getChildren().add(row);
        }
        text("Attachments", "side-heading");
        if (report.files.empty())
            text(report.attachments == 0 ? std::string("There are none.") : count(static_cast<std::size_t>(report.attachments), "file") + " with " + formatSize(report.bytes) + ": all are there, with their right sizes.", "dim");
        for (std::size_t i = 0; i < std::min(report.files.size(), MOST_ROWS); ++i)
        {
            const auto& each = report.files[i];
            const NodePtr note = each.note.deleted ? NodePtr(std::make_shared<Label>(each.note.title + " (in the trash)")) : NodePtr(noteLink(each.note.title, [&dialog, id = each.note.id] { dialog.setResult(id); }));
            auto row = std::make_shared<HBox>(6.0, note, std::make_shared<Label>(each.attachment.fileName),
                                              styledLabel(each.missing ? "its file is missing" : "has " + formatSize(each.size) + " instead of " + formatSize(each.attachment.size), "dim"));
            row->setAlignment(Pos::CENTER_LEFT);
            rows->getChildren().add(row);
        }
        rest(report.files.size());
        if (!report.strangers.empty())
        {
            text("Files that belong to no note", "side-heading");
            text("They do no harm. Nothing of the vault shows them.", "dim");
            for (std::size_t i = 0; i < std::min(report.strangers.size(), MOST_ROWS); ++i)
                rows->getChildren().add(noteLink(report.strangers[i].lexically_relative(host.vault().attachmentsDirectory()).string(), [&host, folder = report.strangers[i].parent_path()] { host.openExternally(folder.string()); }));
            rest(report.strangers.size());
        }
        rows->setPadding(Insets(8));
        auto scroll = std::make_shared<ScrollPane>(rows);
        scroll->setFitToWidth(true);
        scroll->setPrefSize(px(640), px(360));
        dialog.getDialogPane()->setContent(scroll);
        return wait(dialog);
    }

    bool replaceInNotes(Host& host, Id treeId)
    {
        Store& store = host.vault().store();
        const ButtonType replace("Replace", ButtonBar::ButtonData::OK_DONE);
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Replace in many notes");
        dialog.setHeaderText("Replace a text in the texts of notes");
        dialog.setResizable(true);
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{replace, ButtonType::CANCEL});

        auto wanted = std::make_shared<TextField>(), replacement = std::make_shared<TextField>();
        wanted->setPromptText("Text to find");
        replacement->setPromptText("Text to put in its place; empty removes it");
        auto matchCase = std::make_shared<CheckBox>("Match case"), words = std::make_shared<CheckBox>("Whole words only");
        auto scope = std::make_shared<ComboBox<std::string>>();
        const auto tree = store.tree(treeId);
        scope->getItems().add("All trees");
        if (tree)
            scope->getItems().add("The tree '" + tree->name + "'");
        scope->getSelectionModel()->select(0);

        auto grid = std::make_shared<GridPane>();
        grid->setHgap(10);
        grid->setVgap(6);
        grid->add(std::make_shared<Label>("Find"), 0, 0);
        grid->add(wanted, 1, 0);
        grid->add(std::make_shared<Label>("Replace with"), 0, 1);
        grid->add(replacement, 1, 1);
        grid->add(std::make_shared<Label>("In"), 0, 2);
        grid->add(scope, 1, 2);
        GridPane::setHgrow(*wanted, Priority::ALWAYS);
        auto choices = std::make_shared<HBox>(14.0, matchCase, words);
        auto summary = styledLabel("", "dim");
        summary->setWrapText(true);
        auto rows = std::make_shared<VBox>(6.0);
        rows->setPadding(Insets(8));
        auto scroll = std::make_shared<ScrollPane>(rows);
        scroll->setFitToWidth(true);
        scroll->setPrefSize(px(620), px(320));
        VBox::setVgrow(scroll, Priority::ALWAYS);
        dialog.getDialogPane()->setContent(std::make_shared<VBox>(8.0, grid, choices, summary, scroll));

        const auto button = dialog.getDialogPane()->lookupButton(replace);
        const bool hasHistory = host.settings().historyCount > 0;
        ReplacePlan plan;
        ReplaceOptions options;
        bool isOld = false; // the fields have changed since: what is replaced is what was shown
        std::set<Id> leftOut; // stay so, whatever is typed: nobody wants to look through the list again for a letter
        std::vector<std::shared_ptr<Label>> results; // the lines of the notes that are listed, as they would be
        auto others = std::make_shared<CheckBox>(); // for those that are not listed, which nobody has seen
        const auto chosen = [&] {
            std::vector<Id> notes;
            for (std::size_t i = 0; i < plan.hits.size(); ++i)
                if (!leftOut.contains(plan.hits[i].note.id) && (i < MOST_ROWS || others->isSelected()))
                    notes.push_back(plan.hits[i].note.id);
            return notes;
        };
        const auto tell = [&, button = button.get()] {
            const auto counted = [](int number, const std::string& one) { return std::to_string(number) + " " + one + (number == 1 ? "" : "s"); };
            const auto ids = chosen();
            const std::set<Id> notes(ids.begin(), ids.end());
            int places = 0, all = 0;
            for (const auto& hit : plan.hits)
            {
                all += hit.count;
                places += notes.contains(hit.note.id) ? hit.count : 0;
            }
            std::string text = options.wanted.empty() ? "" : plan.hits.empty() ? "Nothing found." : counted(all, "place") + " in " + counted(static_cast<int>(plan.hits.size()), "note") + ".";
            if (!plan.hits.empty())
                text += " " + (notes.empty() ? std::string("None is chosen.") : counted(places, "place") + " in " + counted(static_cast<int>(notes.size()), "note") + " will change.");
            if (plan.isProtected > 0)
                text += " " + std::to_string(plan.isProtected) + (plan.isProtected == 1 ? " protected note has" : " protected notes have") + " the text too and will not change.";
            if (plan.encrypted > 0)
                text += " Encrypted notes are left out.";
            if (!hasHistory && !plan.hits.empty())
                text += " The settings keep no earlier states, so this cannot be taken back.";
            summary->setText(text);
            button->setDisable(isOld || notes.empty());
        };
        others->setOnAction([&tell] { tell(); });
        const auto search = [&] {
            plan = options.wanted.empty() ? ReplacePlan{} : planReplace(store, options);
            results.clear();
            others->setSelected(false);
            std::vector<NodePtr> made;
            for (std::size_t i = 0; i < std::min(plan.hits.size(), MOST_ROWS); ++i)
            {
                const auto& hit = plan.hits[i];
                auto check = std::make_shared<CheckBox>(hit.note.title + "  (" + std::to_string(hit.count) + ")");
                check->setMnemonicParsing(false);
                check->setSelected(!leftOut.contains(hit.note.id));
                check->setOnAction([&leftOut, &tell, id = hit.note.id, box = check.get()] {
                    if (box->isSelected())
                        leftOut.erase(id);
                    else
                        leftOut.insert(id);
                    tell();
                });
                auto before = styledLabel(hit.before, "diff-removed"), after = styledLabel(hit.after, "diff-added");
                for (const auto& line : {before, after})
                {
                    line->getStyleClass().add("diff-line");
                    line->setMaxWidth(Region::USE_COMPUTED_SIZE);
                    VBox::setMargin(line, Insets(0, 0, 0, 24));
                }
                results.push_back(after);
                made.push_back(std::make_shared<VBox>(1.0, check, before, after));
            }
            if (plan.hits.size() > MOST_ROWS)
            {
                // One that was left out while it was listed stays so when a wider search moves it down here.
                const auto hidden = std::ranges::subrange(plan.hits.begin() + static_cast<std::ptrdiff_t>(MOST_ROWS), plan.hits.end());
                const auto out = std::ranges::count_if(hidden, [&](const ReplaceHit& hit) { return leftOut.contains(hit.note.id); });
                const auto more = std::ssize(hidden) - out;
                if (more > 0)
                {
                    others->setText(more == 1 ? "Change the other note, too, which is not listed here" : "Change the " + std::to_string(more) + " other notes, too, which are not listed here");
                    made.push_back(others);
                }
                if (out > 0)
                    made.push_back(styledLabel(out == 1 ? "One more note, which you have left out, is not listed here." : std::to_string(out) + " more notes, which you have left out, are not listed here.", "dim"));
            }
            rows->getChildren().setAll(made);
        };
        const auto update = [&] {
            isOld = false;
            const ReplaceOptions before = std::exchange(options, {wanted->getText(), replacement->getText(), matchCase->isSelected(), words->isSelected(), scope->getSelectionModel()->getSelectedIndex() == 1 ? treeId : 0});
            // Another replacement finds the same notes: only what comes of them is another text.
            if (before.wanted == options.wanted && before.matchCase == options.matchCase && before.wholeWords == options.wholeWords && before.treeId == options.treeId)
                for (std::size_t i = 0; i < results.size(); ++i)
                    results[i]->setText(replaceAll(plan.hits[i].before, options));
            else
                search();
            tell();
        };
        // A moment after the last change of a field: a vault may be large.
        animation::PauseTransition timer(util::Duration::millis(200));
        timer.setOnFinished(update);
        const auto soon = [&timer, &isOld, button = button.get()] {
            isOld = true;
            button->setDisable(true);
            timer.playFromStart();
        };
        for (const auto& field : {wanted, replacement})
            field->textProperty().addListener([soon](const auto&, const std::string&, const std::string&) { soon(); });
        for (const auto& check : {matchCase, words})
            check->setOnAction([soon] { soon(); });
        scope->setOnAction([soon] { soon(); });
        update();
        dialog.setOnShown([wanted](DialogEvent&) { application::Platform::runLater([wanted] { wanted->requestFocus(); }); });
        const bool agreed = wait(dialog) == replace;
        timer.stop();
        if (!agreed)
            return false;
        const std::vector<Id> notes = chosen();
        try
        {
            const int changed = applyReplace(store, options, notes);
            host.showStatus(std::to_string(changed) + (changed == 1 ? " place" : " places") + " changed in " + std::to_string(notes.size()) + (notes.size() == 1 ? " note." : " notes.") + (hasHistory ? " The texts before are in the history of the notes." : ""));
            return changed > 0;
        }
        catch (const std::exception& error)
        {
            showError(host, "Nothing was replaced.", error.what());
            return false;
        }
    }
}

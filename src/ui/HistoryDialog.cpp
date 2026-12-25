#include "core/Diff.hpp"
#include "ui/Dialogs.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        using VersionPtr = std::shared_ptr<Version>;

        class VersionCell : public ListCell<VersionPtr>
        {
        public:
            explicit VersionCell(const Note& now) : now_(now)
            {
                detail_->getStyleClass().addAll("dim", "small");
                setPrefWidth(0);
                box_->getChildren().addAll(std::vector<NodePtr>{time_, detail_});
            }

        protected:
            void updateItem(const VersionPtr& version, bool empty) override
            {
                ListCell::updateItem(version, empty);
                if (empty || !version)
                {
                    setGraphic(nullptr);
                    return;
                }
                time_->setText(formatTime(version->writtenAt));
                detail_->setText((version->title != now_.title ? "'" + version->title + "', " : std::string()) + std::to_string(countWords(version->content)) + " words");
                setGraphic(box_);
            }

        private:
            const Note& now_;
            std::shared_ptr<Label> time_ = std::make_shared<Label>(), detail_ = std::make_shared<Label>();
            std::shared_ptr<VBox> box_ = std::make_shared<VBox>(1.0);
        };

        std::shared_ptr<Label> line(const std::string& text, const std::string& styleClass)
        {
            auto label = std::make_shared<Label>(text);
            label->getStyleClass().addAll("diff-line", styleClass);
            label->setFont(Font::font(monospaceFamily(), px(12)));
            label->setWrapText(true);
            label->setMaxWidth(Region::MAX_VALUE);
            return label;
        }

        /// What was removed and added since the version; of the lines that are the same only those around the changes.
        void showDiff(VBox& into, const std::string& before, const std::string& after, std::vector<NodePtr> nodes = {})
        {
            constexpr std::size_t around = 3, most = 1500;
            const auto lines = diffLines(before, after);
            std::vector<bool> shown(lines.size(), false);
            for (std::size_t i = 0; i < lines.size(); ++i)
                if (lines[i].kind != DiffLine::Kind::Same)
                    for (std::size_t j = i > around ? i - around : 0; j < std::min(lines.size(), i + around + 1); ++j)
                        shown[j] = true;
            bool gap = false;
            for (std::size_t i = 0; i < lines.size() && nodes.size() < most; ++i)
            {
                if (!shown[i])
                {
                    if (!gap)
                        nodes.push_back(line("…", "diff-gap"));
                    gap = true;
                    continue;
                }
                gap = false;
                const auto kind = lines[i].kind;
                nodes.push_back(kind == DiffLine::Kind::Same      ? line("  " + lines[i].text, "diff-same")
                                : kind == DiffLine::Kind::Removed ? line("− " + lines[i].text, "diff-removed")
                                                                  : line("+ " + lines[i].text, "diff-added"));
            }
            if (nodes.size() >= most)
                nodes.push_back(line("… and more", "diff-gap"));
            into.getChildren().setAll(nodes);
        }
        void showChanges(VBox& into, const Version& version, const Note& now)
        {
            std::vector<NodePtr> titles;
            if (version.title != now.title)
                titles = {line("− Title: " + version.title, "diff-removed"), line("+ Title: " + now.title, "diff-added")};
            else if (version.content == now.content)
                titles = {line("This is the present state.", "diff-gap")};
            if (version.content == now.content)
                into.getChildren().setAll(titles);
            else
                showDiff(into, version.content, now.content, titles);
        }
    }

    NodePtr diffView(const std::string& before, const std::string& after)
    {
        auto changes = std::make_shared<VBox>();
        changes->getStyleClass().add("diff");
        showDiff(*changes, before, after);
        auto scroll = std::make_shared<ScrollPane>(changes);
        scroll->setFitToWidth(true);
        return scroll;
    }

    std::optional<Id> showHistory(Host& host, const NoteInfo& info)
    {
        const auto note = host.vault().store().note(info.id);
        if (!note)
            return std::nullopt;
        Dialog<Id> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("History");
        dialog.setHeaderText("Earlier states of '" + note->title + "'");
        dialog.setResizable(true);
        const ButtonType restore("Restore this version", ButtonBar::ButtonData::OK_DONE);
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{restore, ButtonType::CLOSE});

        auto list = std::make_shared<ListView<VersionPtr>>();
        list->setCellFactory([&note](auto&) { return std::make_shared<VersionCell>(*note); });
        list->setPlaceholder(styledLabel("No earlier states yet.", "dim"));
        list->setPrefSize(px(230), px(420));
        std::vector<VersionPtr> versions;
        for (auto& version : host.vault().store().versions(note->id))
            versions.push_back(std::make_shared<Version>(std::move(version)));
        list->getItems().setAll(versions);

        auto changes = std::make_shared<VBox>();
        changes->getStyleClass().add("diff");
        auto whole = std::make_shared<TextArea>();
        whole->setEditable(false);
        whole->setWrapText(true);
        whole->setFont(Font::font(monospaceFamily(), px(12)));
        auto scroll = std::make_shared<ScrollPane>(changes);
        scroll->setFitToWidth(true);
        auto view = std::make_shared<TabPane>(std::make_shared<Tab>("Changes since then", scroll), std::make_shared<Tab>("The text then", whole));
        view->setTabClosingPolicy(TabPane::TabClosingPolicy::UNAVAILABLE);
        view->setPrefSize(px(560), px(420));
        HBox::setHgrow(view, Priority::ALWAYS);

        const auto selected = [list = list.get()]() -> VersionPtr {
            const int index = list->getSelectionModel()->getSelectedIndex();
            return index >= 0 && index < list->getItems().size() ? list->getItems().get(index) : nullptr;
        };
        const auto update = [&, selected] {
            const auto version = selected();
            if (version)
                showChanges(*changes, *version, *note);
            whole->setText(version ? version->content : std::string());
        };
        list->getSelectionModel()->selectedIndexProperty().addListener([update](const auto&, const int&, const int&) { update(); });
        if (!versions.empty())
            list->getSelectionModel()->select(0);
        if (const auto button = dialog.getDialogPane()->lookupButton(restore))
            button->setDisable(versions.empty() || note->isProtected);
        dialog.setResultConverter([restore, selected](const std::optional<ButtonType>& button) -> std::optional<Id> {
            const auto version = selected();
            return button == restore && version ? std::optional(version->id) : std::nullopt;
        });

        auto content = std::make_shared<VBox>(6.0, std::make_shared<HBox>(8.0, list, view));
        if (note->isProtected)
            content->getChildren().add(styledLabel("The note is protected, so no version can be restored.", "dim"));
        dialog.getDialogPane()->setContent(content);
        return wait(dialog);
    }
}

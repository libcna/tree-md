// A search that is put together from conditions, beside its text.
#include <CNAUI/scene/control/ComboBox.hpp>

#include <algorithm>
#include <limits>
#include <set>

#include "core/Query.hpp"
#include "core/QueryParts.hpp"
#include "ui/Dialogs.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        using Kind = QueryPart::Kind;

        /// The conditions in rows and the text that they make; each follows the other.
        class QueryEditor : public std::enable_shared_from_this<QueryEditor>
        {
        public:
            QueryEditor(Host& host, const std::string& query) : host_(host)
            {
                Store& store = host_.vault().store();
                for (const auto& property : store.allProperties())
                {
                    known_.insert(foldCase(property.key));
                    if (canAskForProperty(property.key))
                        properties_.push_back(property);
                }
                for (const auto& tag : store.allTags())
                    tags_.push_back(tag.name);
                for (const auto& tree : store.trees())
                    trees_.push_back(tree.name);
                rows_->setPadding(geometry::Insets(2, 6, 2, 2));
                text_->setPromptText("Conditions as text");
                HBox::setHgrow(text_, Priority::ALWAYS);
                text_->setText(query);
            }
            /// Not in the constructor, as the controls keep a reference to this one.
            void start()
            {
                text_->textProperty().addListener([this](const auto&, const std::string&, const std::string&) {
                    if (!isWriting_)
                    {
                        read();
                        showRows();
                    }
                    timer_.playFromStart();
                });
                timer_.setOnFinished([this] { count(); });
                read();
                showRows();
                count();
            }

            [[nodiscard]] std::string query() const { return trim(text_->getText()); }
            [[nodiscard]] const std::shared_ptr<TextField>& text() const { return text_; }
            [[nodiscard]] NodePtr rows() const { return rows_; }
            /// Where one begins to write: at the words, or at the text if there are only conditions.
            void focus() const { (words_ ? words_ : text_)->requestFocus(); }
            [[nodiscard]] NodePtr found() const { return found_; }

        private:
            void read()
            {
                parts_ = queryParts(text_->getText(), [this](const std::string& name) { return known_.contains(name); });
                if (parts_.empty())
                    parts_.push_back({QueryPart{}});
            }
            void write()
            {
                isWriting_ = true;
                text_->setText(queryText(parts_));
                isWriting_ = false;
            }
            void count()
            {
                timer_.stop();
                if (query().empty())
                    return found_->setText("");
                constexpr int MOST = 1000;
                Store& store = host_.vault().store();
                const std::size_t notes = store.search(query(), MOST).size();
                std::string says = notes == 0 ? "No note fits." : notes == 1 ? "1 note fits." : std::to_string(notes) + (notes >= MOST ? " or more" : "") + " notes fit.";
                for (const auto& problem : store.problemsOf(query()))
                    says += " " + problem;
                found_->setText(says);
            }
            /// The rows anew, after what fires this has ended: it may be in one of them.
            void later(const std::function<void()>& change)
            {
                application::Platform::runLater([self = weak_from_this(), change] {
                    if (const auto here = self.lock())
                    {
                        change();
                        here->write();
                        here->showRows();
                    }
                });
            }

            static std::shared_ptr<ComboBox<std::string>> box(const std::vector<std::string>& items, const std::string& value, double width)
            {
                auto result = std::make_shared<ComboBox<std::string>>();
                result->getItems().setAll(items);
                result->setValue(value);
                result->setPrefWidth(px(width));
                result->setMinWidth(px(width));
                return result;
            }

            void showRows()
            {
                std::vector<NodePtr> nodes;
                words_.reset();
                for (std::size_t group = 0; group < parts_.size(); ++group)
                {
                    if (group > 0)
                        nodes.push_back(styledLabel("or", "side-heading"));
                    for (std::size_t i = 0; i < parts_[group].size(); ++i)
                        nodes.push_back(row(group, i));
                    auto add = toolButton("+ Condition", "One more condition that a note has to fit, too", [this, group] {
                        later([this, group] { parts_[group].push_back({.kind = Kind::Tag}); });
                    });
                    auto line = std::make_shared<HBox>(4.0, add);
                    if (group + 1 == parts_.size())
                        line->getChildren().add(toolButton("+ Or", "Other conditions: a note needs to fit only one of the two groups", [this] {
                            later([this] { parts_.push_back({{.kind = Kind::Tag}}); });
                        }));
                    nodes.push_back(line);
                }
                rows_->getChildren().setAll(nodes);
            }

            NodePtr row(std::size_t group, std::size_t i)
            {
                const QueryPart part = parts_[group][i];
                const auto change = [this, group, i](const std::function<void(QueryPart&)>& how) {
                    how(parts_[group][i]);
                    write();
                };
                auto line = std::make_shared<HBox>(5.0);
                line->setAlignment(Pos::CENTER_LEFT);

                std::vector<std::string> kinds;
                std::vector<Kind> meant;
                for (int each = 0; each < QueryPart::KINDS; ++each)
                    if (const Kind kind = static_cast<Kind>(each); kind != Kind::Property || !properties_.empty() || part.kind == kind)
                    {
                        kinds.emplace_back(QueryPart::labelOf(kind));
                        meant.push_back(kind);
                    }
                auto kind = box(kinds, QueryPart::labelOf(part.kind), 145);
                kind->getSelectionModel()->selectedIndexProperty().addListener([this, group, i, meant](const auto&, const int&, const int& index) {
                    if (index >= 0)
                        later([this, group, i, chosen = meant[static_cast<std::size_t>(index)]] {
                            QueryPart fresh{.kind = chosen};
                            if (chosen == Kind::Property && !properties_.empty())
                                fresh.name = properties_.front().key;
                            fresh.negated = chosen != Kind::Words && parts_[group][i].negated;
                            parts_[group][i] = fresh;
                        });
                });
                line->getChildren().add(kind);

                if (part.kind == Kind::Property)
                {
                    std::vector<std::string> names;
                    for (const auto& property : properties_)
                        names.push_back(property.key);
                    std::string shown = part.name;
                    for (const auto& name : names)
                        if (foldCase(name) == foldCase(part.name))
                            shown = name;
                    auto name = box(names, shown, 120);
                    name->getSelectionModel()->selectedIndexProperty().addListener([this, group, i, names](const auto&, const int&, const int& index) {
                        if (index >= 0)
                            later([this, group, i, chosen = names[static_cast<std::size_t>(index)]] { parts_[group][i].name = chosen; }); // it has other values
                    });
                    line->getChildren().add(name);
                }
                if (part.kind != Kind::Words)
                {
                    auto negated = std::make_shared<CheckBox>("not");
                    negated->setTooltip(std::make_shared<Tooltip>("Turns the condition round"));
                    negated->setMinWidth(Region::USE_PREF_SIZE);
                    negated->setSelected(part.negated);
                    negated->selectedProperty().addListener([change](const auto&, const bool&, const bool& now) { change([now](QueryPart& each) { each.negated = now; }); });
                    line->getChildren().add(negated);
                }
                const auto ways = QueryPart::waysOf(part.kind);
                if (ways.size() > 1)
                {
                    std::vector<std::string> labels;
                    for (const auto& way : ways)
                        labels.emplace_back(way.label);
                    auto way = box(labels, labels[part.way], 170);
                    way->getSelectionModel()->selectedIndexProperty().addListener([this, group, i](const auto&, const int&, const int& index) {
                        if (index >= 0)
                            later([this, group, i, index] { parts_[group][i].way = static_cast<std::size_t>(index); });
                    });
                    line->getChildren().add(way);
                }
                else if (ways[0].label[0] != '\0')
                    line->getChildren().add(styledLabel(ways[0].label, "dim"));

                if (ways[part.way].hasValue)
                {
                    const auto [choices, isClosed] = choicesOf(part);
                    const auto set = [change](const std::string& value) { change([&value](QueryPart& each) { each.value = value; }); };
                    if (isClosed)
                    {
                        auto value = box(choices, part.value, 130);
                        value->getSelectionModel()->selectedIndexProperty().addListener([set, items = choices](const auto&, const int&, const int& index) {
                            if (index >= 0)
                                set(items[static_cast<std::size_t>(index)]);
                        });
                        line->getChildren().add(value);
                    }
                    else if (!choices.empty())
                    {
                        auto value = box(choices, part.value, 160);
                        value->setEditable(true);
                        value->getEditor()->setText(part.value);
                        value->getEditor()->setPromptText("Value");
                        value->getEditor()->textProperty().addListener([set](const auto&, const std::string&, const std::string& now) { set(now); });
                        value->setMaxWidth(std::numeric_limits<double>::max());
                        HBox::setHgrow(value, Priority::ALWAYS);
                        line->getChildren().add(value);
                    }
                    else
                    {
                        const bool isTime = part.kind == Kind::Changed || part.kind == Kind::Created;
                        auto value = std::make_shared<TextField>(part.value);
                        value->setPromptText(part.kind == Kind::Words ? "tomato \"red soup\"" : !isTime ? "Value" : ways[part.way].after[0] != '\0' ? "7" : "2026-12-24, 2026-12");
                        value->setPrefWidth(px(160));
                        value->textProperty().addListener([set](const auto&, const std::string&, const std::string& now) { set(now); });
                        HBox::setHgrow(value, Priority::ALWAYS);
                        line->getChildren().add(value);
                        if (part.kind == Kind::Words && group == 0)
                            words_ = value;
                        if (part.kind == Kind::Parent || part.kind == Kind::Below || part.kind == Kind::LinksTo || part.kind == Kind::LinkedFrom)
                            line->getChildren().add(toolButton("Choose…", "Choose the note", [this, field = std::weak_ptr(value)] {
                                const auto chosen = host_.chooseNote("Which note?");
                                const auto open = field.lock();
                                if (!chosen || !open)
                                    return;
                                Store& store = host_.vault().store();
                                // Its name, if that means no other note.
                                const auto info = store.info(*chosen);
                                const auto same = store.resolveLink(info->title);
                                open->setText(same.size() == 1 && same.front().id == *chosen && info->title.find('"') == std::string::npos ? info->title : info->uuid);
                            }));
                    }
                }
                if (std::ranges::none_of(line->getChildren().asVector(), [](const NodePtr& each) { return HBox::getHgrow(each) == Priority::ALWAYS; }))
                    line->getChildren().add(spring());
                line->getChildren().add(toolButton("✕", "Remove this condition", [this, group, i] {
                    later([this, group, i] {
                        auto& all = parts_[group];
                        all.erase(all.begin() + static_cast<std::ptrdiff_t>(i));
                        if (all.empty() && parts_.size() > 1)
                            parts_.erase(parts_.begin() + static_cast<std::ptrdiff_t>(group));
                    });
                }));
                return line;
            }

            /// What can be chosen as a value, and whether there is nothing else.
            [[nodiscard]] std::pair<std::vector<std::string>, bool> choicesOf(const QueryPart& part) const
            {
                switch (part.kind)
                {
                case Kind::Tag: return {tags_, false};
                case Kind::Tree: return {trees_, false};
                case Kind::Has: return {{std::begin(Query::Condition::HAVE), std::end(Query::Condition::HAVE)}, true};
                case Kind::Is: return {{"favourite", "protected", "encrypted"}, true};
                case Kind::Property:
                    for (const auto& property : properties_)
                        if (foldCase(property.key) == foldCase(part.name))
                            return {property.values, false};
                    break;
                default: break;
                }
                return {};
            }

            Host& host_;
            std::set<std::string> known_; ///< all properties, in lower case
            std::vector<Store::PropertyCount> properties_;
            std::vector<std::string> tags_, trees_;
            QueryParts parts_;
            bool isWriting_ = false;
            std::shared_ptr<VBox> rows_ = std::make_shared<VBox>(5.0);
            std::shared_ptr<TextField> text_ = std::make_shared<TextField>(), words_;
            std::shared_ptr<Label> found_ = styledLabel("", "dim");
            animation::PauseTransition timer_{util::Duration::millis(200)};
        };
    }

    std::optional<QueryChoice> askQuery(Host& host, const QueryChoice& present)
    {
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle(APP_NAME);
        dialog.setHeaderText(present.name.empty() ? "Search with conditions" : "The kept search '" + present.name + "'");
        dialog.setResizable(true);
        const ButtonType accept("Search", ButtonBar::ButtonData::OK_DONE);
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{accept, ButtonType::CANCEL});

        const auto editor = std::make_shared<QueryEditor>(host, present.query);
        auto scroll = std::make_shared<ScrollPane>(editor->rows());
        scroll->setFitToWidth(true);
        scroll->setHbarPolicy(ScrollPane::ScrollBarPolicy::NEVER);
        scroll->setPrefSize(px(760), px(260));
        VBox::setVgrow(scroll, Priority::ALWAYS);
        auto name = std::make_shared<TextField>(present.name);
        name->setPromptText("A name, to keep this search");
        HBox::setHgrow(name, Priority::ALWAYS);
        const auto line = [](const char* label, const NodePtr& field) {
            auto text = std::make_shared<Label>(label);
            text->setMinWidth(px(70));
            auto result = std::make_shared<HBox>(6.0, text, field);
            result->setAlignment(Pos::CENTER_LEFT);
            return result;
        };
        editor->text()->setTooltip(std::make_shared<Tooltip>("The same search as text, as it stands in the field of the panel and in a table of notes.\nYou can write here, too; the conditions above follow."));
        dialog.getDialogPane()->setContent(std::make_shared<VBox>(8.0, scroll, line("As text:", editor->text()), editor->found(), line("Keep as:", name)));
        if (const auto button = dialog.getDialogPane()->lookupButton(accept))
        {
            const auto check = [button = button.get(), text = editor->text().get()] { button->setDisable(trim(text->getText()).empty()); };
            check();
            editor->text()->textProperty().addListener([check](const auto&, const std::string&, const std::string&) { check(); });
        }
        editor->start();
        dialog.setOnShown([editor](DialogEvent&) { application::Platform::runLater([editor] { editor->focus(); }); });
        if (wait(dialog) != accept || editor->query().empty())
            return std::nullopt;
        return QueryChoice{trim(name->getText()), editor->query()};
    }
}

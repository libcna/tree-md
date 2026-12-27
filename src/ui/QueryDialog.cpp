// A search that is put together from conditions, beside its text.
#include <algorithm>
#include <set>

#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QVBoxLayout>

#include "core/Query.hpp"
#include "core/QueryParts.hpp"
#include "ui/Dialogs.hpp"
#include "ui/Widgets.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        using Kind = QueryPart::Kind;

        /// The conditions in rows and the text that they make; each follows the other.
        class QueryEditor : public QFrame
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

                auto* rows = new QFrame;
                rows_ = new QVBoxLayout(rows);
                rows_->setContentsMargins(2, 2, 6, 2);
                rows_->setSpacing(5);
                auto* scroll = new Sized<ScrollColumn>(QSize(px(760), px(260)), rows);
                scroll->setFrameShape(QFrame::StyledPanel);
                text_ = new QLineEdit(qs(query));
                text_->setPlaceholderText("Conditions as text");
                setTip(text_, "The same search as text, as it stands in the field of the panel and in a table of notes.\nYou can write here, too; the conditions above follow.");
                found_ = cutLabel("", "dim");
                all_ = new QVBoxLayout(this);
                all_->setContentsMargins(0, 0, 0, 0);
                all_->setSpacing(8);
                all_->addWidget(scroll, 1);
                addLine("As text:", text_);
                all_->addWidget(found_);

                timer_.setSingleShot(true);
                timer_.setInterval(200);
                QObject::connect(&timer_, &QTimer::timeout, this, [this] { count(); });
                QObject::connect(text_, &QLineEdit::textChanged, this, [this] {
                    if (!isWriting_)
                    {
                        read();
                        showRows();
                    }
                    timer_.start();
                });
                read();
                showRows();
                count();
            }
            /// One more field below the others.
            void addLine(const std::string& name, QLineEdit* field)
            {
                auto* told = label(name);
                told->setMinimumWidth(px(70));
                all_->addWidget(row(6, {told, field}));
            }

            [[nodiscard]] std::string query() const { return trim(str(text_->text())); }
            [[nodiscard]] QLineEdit* text() const { return text_; }
            /// Where one begins to write: at the words, or at the text if there are only conditions.
            [[nodiscard]] QLineEdit* first() const { return words_ != nullptr ? words_ : text_; }

        private:
            void read()
            {
                parts_ = queryParts(str(text_->text()), [this](const std::string& name) { return known_.contains(name); });
                if (parts_.empty())
                    parts_.push_back({QueryPart{}});
            }
            void write()
            {
                isWriting_ = true;
                text_->setText(qs(queryText(parts_)));
                isWriting_ = false;
            }
            void count()
            {
                timer_.stop();
                if (query().empty())
                    return found_->clear();
                constexpr int MOST = 1000;
                Store& store = host_.vault().store();
                const std::size_t notes = store.search(query(), MOST).size();
                std::string says = notes == 0 ? "No note fits." : notes == 1 ? "1 note fits." : std::to_string(notes) + (notes >= MOST ? " or more" : "") + " notes fit.";
                for (const auto& problem : store.problemsOf(query()))
                    says += " " + problem;
                found_->setText(qs(says));
            }
            /// Changes the conditions and makes the rows anew, after what asks for this has ended: it may be in one of them.
            void changeLater(const std::function<void()>& change)
            {
                later(this, [this, change] {
                    change();
                    write();
                    showRows();
                });
            }

            static QComboBox* box(const std::vector<std::string>& items, const std::string& value, double width)
            {
                auto* made = new QComboBox;
                for (const auto& each : items)
                    made->addItem(qs(each));
                made->setCurrentIndex(made->findText(qs(value), Qt::MatchExactly | Qt::MatchCaseSensitive));
                made->setPlaceholderText(qs(value)); // what is not among them is shown, too
                made->setFixedWidth(px(width));
                return made;
            }

            void showRows()
            {
                clear(rows_);
                words_ = nullptr;
                for (std::size_t group = 0; group < parts_.size(); ++group)
                {
                    if (group > 0)
                        rows_->addWidget(styledLabel("or", "side-heading"));
                    for (std::size_t i = 0; i < parts_[group].size(); ++i)
                        rows_->addWidget(condition(group, i));
                    auto* add = toolButton("+ Condition", "One more condition that a note has to fit, too", [this, group] {
                        changeLater([this, group] { parts_[group].push_back({.kind = Kind::Tag}); });
                    });
                    QPushButton* other = nullptr;
                    if (group + 1 == parts_.size())
                        other = toolButton("+ Or", "Other conditions: a note needs to fit only one of the two groups", [this] {
                            changeLater([this] { parts_.push_back({{.kind = Kind::Tag}}); });
                        });
                    rows_->addWidget(row(4, {add, other, spring()}));
                }
                rows_->addStretch(1);
            }

            /// The fields for one condition.
            QWidget* condition(std::size_t group, std::size_t i)
            {
                const QueryPart part = parts_[group][i];
                auto* line = row(5, {});
                const auto put = [line](QWidget* widget) { line->layout()->addWidget(widget); };

                std::vector<std::string> kinds;
                std::vector<Kind> meant;
                for (int each = 0; each < QueryPart::KINDS; ++each)
                    if (const Kind kind = static_cast<Kind>(each); kind != Kind::Property || !properties_.empty() || part.kind == kind)
                    {
                        kinds.emplace_back(QueryPart::labelOf(kind));
                        meant.push_back(kind);
                    }
                auto* kind = box(kinds, QueryPart::labelOf(part.kind), 145);
                QObject::connect(kind, &QComboBox::currentIndexChanged, this, [this, group, i, meant](int index) {
                    changeLater([this, group, i, chosen = meant[static_cast<std::size_t>(index)]] {
                        QueryPart fresh{.kind = chosen};
                        if (chosen == Kind::Property && !properties_.empty())
                            fresh.name = properties_.front().key;
                        fresh.negated = chosen != Kind::Words && parts_[group][i].negated;
                        parts_[group][i] = fresh;
                    });
                });
                put(kind);

                if (part.kind == Kind::Property)
                {
                    std::vector<std::string> names;
                    std::string shown = part.name;
                    for (const auto& property : properties_)
                    {
                        names.push_back(property.key);
                        if (foldCase(property.key) == foldCase(part.name))
                            shown = property.key;
                    }
                    auto* name = box(names, shown, 120);
                    QObject::connect(name, &QComboBox::currentIndexChanged, this, [this, group, i, names](int index) {
                        changeLater([this, group, i, chosen = names[static_cast<std::size_t>(index)]] { parts_[group][i].name = chosen; }); // it has other values
                    });
                    put(name);
                }
                if (part.kind != Kind::Words)
                {
                    auto* negated = new QCheckBox("not");
                    setTip(negated, "Turns the condition round");
                    negated->setChecked(part.negated);
                    QObject::connect(negated, &QCheckBox::toggled, this, [this, group, i](bool isOn) {
                        parts_[group][i].negated = isOn;
                        write();
                    });
                    put(negated);
                }
                const auto ways = QueryPart::waysOf(part.kind);
                if (ways.size() > 1)
                {
                    std::vector<std::string> labels;
                    for (const auto& way : ways)
                        labels.emplace_back(way.label);
                    auto* way = box(labels, labels[part.way], 170);
                    QObject::connect(way, &QComboBox::currentIndexChanged, this, [this, group, i](int index) {
                        changeLater([this, group, i, index] { parts_[group][i].way = static_cast<std::size_t>(index); });
                    });
                    put(way);
                }
                else if (ways[0].label[0] != '\0')
                    put(styledLabel(ways[0].label, "dim"));

                const bool isWide = ways[part.way].hasValue && putValue(line->layout(), group, i);
                if (!isWide)
                    put(spring());
                put(toolButton("✕", "Remove this condition", [this, group, i] {
                    changeLater([this, group, i] {
                        auto& all = parts_[group];
                        all.erase(all.begin() + static_cast<std::ptrdiff_t>(i));
                        if (all.empty() && parts_.size() > 1)
                            parts_.erase(parts_.begin() + static_cast<std::ptrdiff_t>(group));
                    });
                }));
                return line;
            }

            /// The field for the value of a condition. True if it takes the room that is left in the line.
            bool putValue(QLayout* line, std::size_t group, std::size_t i)
            {
                const QueryPart part = parts_[group][i];
                const auto [choices, isClosed] = choicesOf(part);
                const auto set = [this, group, i](const QString& value) {
                    parts_[group][i].value = str(value);
                    write();
                };
                if (!choices.empty())
                {
                    auto* value = box(choices, part.value, isClosed ? 130 : 160);
                    if (!isClosed)
                    {
                        value->setMaximumWidth(QWIDGETSIZE_MAX);
                        value->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
                        value->setEditable(true);
                        value->setInsertPolicy(QComboBox::NoInsert);
                        value->setCompleter(nullptr);
                        value->setEditText(qs(part.value));
                        value->lineEdit()->setPlaceholderText("Value");
                    }
                    QObject::connect(value, &QComboBox::currentTextChanged, this, set);
                    line->addWidget(value);
                    return !isClosed;
                }
                const bool isTime = part.kind == Kind::Changed || part.kind == Kind::Created;
                auto* value = new QLineEdit(qs(part.value));
                value->setPlaceholderText(part.kind == Kind::Words ? "tomato \"red soup\"" : !isTime ? "Value" : QueryPart::waysOf(part.kind)[part.way].after[0] != '\0' ? "7" : "2026-12-24, 2026-12");
                QObject::connect(value, &QLineEdit::textChanged, this, set);
                line->addWidget(value);
                if (part.kind == Kind::Words && group == 0)
                    words_ = value;
                if (part.kind == Kind::Parent || part.kind == Kind::Below || part.kind == Kind::LinksTo || part.kind == Kind::LinkedFrom)
                    line->addWidget(toolButton("Choose…", "Choose the note", [this, field = QPointer(value)] {
                        const auto chosen = host_.chooseNote("Which note?");
                        if (!chosen || !field)
                            return;
                        Store& store = host_.vault().store();
                        // Its name, if that means no other note.
                        const auto info = store.info(*chosen);
                        const auto same = store.resolveLink(info->title);
                        field->setText(qs(same.size() == 1 && same.front().id == *chosen && info->title.find('"') == std::string::npos ? info->title : info->uuid));
                    }));
                return true;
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
            QVBoxLayout *all_, *rows_;
            QLineEdit *text_, *words_ = nullptr;
            QLabel* found_;
            QTimer timer_;
        };
    }

    std::optional<QueryChoice> askQuery(Host& host, const QueryChoice& present)
    {
        Box dialog(owner(host), APP_NAME, present.name.empty() ? "Search with conditions" : "The kept search '" + present.name + "'");
        dialog.addCancel();
        auto* accept = dialog.addButton("Search", Box::Place::Accept);

        auto* editor = new QueryEditor(host, present.query);
        auto* name = new QLineEdit(qs(present.name));
        name->setPlaceholderText("A name, to keep this search");
        editor->addLine("Keep as:", name);
        const auto check = [accept, editor] { accept->setEnabled(!editor->query().empty()); };
        QObject::connect(editor->text(), &QLineEdit::textChanged, accept, check);
        check();
        dialog.setContent(editor);
        editor->first()->selectAll();
        dialog.setFirst(editor->first());
        if (dialog.wait() != accept || editor->query().empty())
            return std::nullopt;
        return QueryChoice{trim(str(name->text())), editor->query()};
    }
}

#include "treemd/ui/SheetDialogs.hpp"

#include <algorithm>
#include <array>

#include <QCheckBox>
#include <QComboBox>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QRadioButton>
#include <QSignalBlocker>

#include "treemd/ui/Look.hpp"
#include "treemd/ui/Widgets.hpp"

namespace treemd::ui::dialogs
{
    using namespace treemd::core::utils;
    namespace
    {
        using sheet::Rule;
        using Kind = Rule::Kind;
        using Test = Rule::Test;

        constexpr std::array<std::pair<Kind, const char*>, 8> KINDS{{{Kind::Any, "Anything"},
                                                                     {Kind::Integer, "Integer"},
                                                                     {Kind::Decimal, "Decimal number"},
                                                                     {Kind::Date, "Date"},
                                                                     {Kind::Time, "Time"},
                                                                     {Kind::List, "List"},
                                                                     {Kind::Length, "Text length"},
                                                                     {Kind::Custom, "Custom formula"}}};
        constexpr std::array<std::pair<Test, const char*>, 9> TESTS{{{Test::None, "any"},
                                                                     {Test::Between, "between"},
                                                                     {Test::NotBetween, "not between"},
                                                                     {Test::Equal, "equal to"},
                                                                     {Test::NotEqual, "not equal to"},
                                                                     {Test::Greater, "greater than"},
                                                                     {Test::Less, "less than"},
                                                                     {Test::AtLeast, "at least"},
                                                                     {Test::AtMost, "at most"}}};

        template <typename E, std::size_t N>
        QComboBox* boxOf(const std::array<std::pair<E, const char*>, N>& names, E present)
        {
            auto* box = new QComboBox;
            for (const auto& [which, name] : names)
                box->addItem(name, static_cast<int>(which));
            box->setCurrentIndex(box->findData(static_cast<int>(present)));
            return box;
        }
        template <typename E>
        E chosen(const QComboBox* box)
        {
            return static_cast<E>(box->currentData().toInt());
        }

        /// A field with room for so many letters.
        QLineEdit* fieldOf(const std::string& text, int letters)
        {
            auto* field = new LineField(qs(text));
            field->setFixedWidth(field->fontMetrics().horizontalAdvance('W') * letters + px(15));
            return field;
        }

        /// A value with its check box, and behind it in how many rows it is.
        class ValueDelegate : public QStyledItemDelegate
        {
        public:
            using QStyledItemDelegate::QStyledItemDelegate;
            static constexpr int NUMBER = Qt::UserRole, ROWS = Qt::UserRole + 1;

            void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override
            {
                const Theme& t = theme();
                QStyleOptionViewItem all = option;
                initStyleOption(&all, index);
                all.widget->style()->drawPrimitive(QStyle::PE_PanelItemViewItem, &all, painter, all.widget);
                const QRect box = boxOf(all.rect);
                paint::checkBox(*painter, box, all.checkState, false, true);
                const bool isChosen = (all.state & QStyle::State_Selected) != 0 && (all.state & QStyle::State_Active) != 0 && all.widget->hasFocus();
                const QFont small = smallOf(all.font);
                const QString rows = index.data(ROWS).toString();
                const int left = box.right() + 1 + px(6), gap = px(12), most = all.rect.right() + 1 - left - gap - px(8) - QFontMetrics(small).horizontalAdvance(rows);
                const QString text = all.fontMetrics.elidedText(all.text, Qt::ElideRight, most);
                painter->setFont(all.font);
                painter->setPen(isChosen ? t.onAccent : t.text);
                painter->drawText(all.rect.adjusted(left - all.rect.left(), 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, text);
                painter->setFont(small);
                painter->setPen(isChosen ? t.onAccent : t.dim);
                painter->drawText(all.rect.adjusted(left - all.rect.left() + all.fontMetrics.horizontalAdvance(text) + gap, 0, 0, 0),
                                  Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, rows);
            }

            [[nodiscard]] QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return {0, px(24)}; }

            bool editorEvent(QEvent* event, QAbstractItemModel* model, const QStyleOptionViewItem& option, const QModelIndex& index) override
            {
                if (event->type() != QEvent::MouseButtonRelease && event->type() != QEvent::MouseButtonDblClick)
                    return QStyledItemDelegate::editorEvent(event, model, option, index);
                // A click on the text does the same as one on the box.
                QStyleOptionViewItem all = option;
                initStyleOption(&all, index);
                const QRect box = boxOf(all.rect);
                const auto& mouse = static_cast<QMouseEvent&>(*event);
                const double x = mouse.position().x();
                if (event->type() != QEvent::MouseButtonRelease || mouse.button() != Qt::LeftButton || x < box.left() ||
                    x > box.right() + px(6) + all.fontMetrics.horizontalAdvance(all.text))
                    return false;
                return model->setData(index, all.checkState == Qt::Checked ? Qt::Unchecked : Qt::Checked, Qt::CheckStateRole);
            }

        protected:
            void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override
            {
                QStyledItemDelegate::initStyleOption(option, index);
                if (option->text.isEmpty())
                    option->text = "(empty)";
            }

        private:
            [[nodiscard]] static QRect boxOf(const QRect& row)
            {
                const int size = px(18);
                return {row.left() + px(8), row.top() + (row.height() - size) / 2, size, size};
            }
            [[nodiscard]] static QFont smallOf(QFont font)
            {
                font.setPixelSize(px(11));
                return font;
            }
        };
    }

    std::optional<Rule> editRule(Host& host, const std::string& column, const Rule& present)
    {
        Box dialog(owner(host), "Allowed values", "What may stand in the column '" + column + "'?");
        dialog.addCancel();
        auto* accept = dialog.addButton("OK", Box::Place::Accept);

        auto* kind = boxOf(KINDS, present.kind);
        auto* test = boxOf(TESTS, present.test);
        auto* first = fieldOf(present.kind == Kind::List || present.kind == Kind::Custom ? std::string() : present.first, 12);
        auto* second = fieldOf(present.second, 12);
        auto* conjunction = label("and");
        auto* bounds = row(6, {test, first, conjunction, second, spring()});
        auto* list = new TextArea("One value in each line");
        setText(*list, present.kind == Kind::List ? present.first : std::string());
        list->setFixedHeight(7 * list->fontMetrics().height() + px(16));
        auto* formula = new LineField(qs(present.kind == Kind::Custom ? present.first : std::string()));
        formula->setPlaceholderText("=B2>A2");
        auto* empty = new QCheckBox("Empty cells are allowed");
        empty->setChecked(present.allowsEmpty);
        auto *hint = wrappedLabel("", "dim small"), *problem = wrappedLabel("", "error-text");
        auto* content = ui::column(8, {row(0, {kind, spring()}), bounds, list, formula, hint, empty, problem, spring()});
        content->setMinimumWidth(px(460) - 22);
        dialog.setContent(content);

        const auto read = [=] {
            Rule rule;
            rule.kind = chosen<Kind>(kind);
            rule.allowsEmpty = empty->isChecked();
            if (rule.kind == Kind::List)
                rule.first = textOf(*list);
            else if (rule.kind == Kind::Custom)
                rule.first = trim(str(formula->text()));
            else if (rule.kind != Kind::Any)
            {
                rule.test = chosen<Test>(test);
                if (rule.test != Test::None)
                    rule.first = trim(str(first->text()));
                if (rule.test == Test::Between || rule.test == Test::NotBetween)
                    rule.second = trim(str(second->text()));
            }
            return rule;
        };
        const auto show = [=] {
            const Rule rule = read();
            const bool isCompared = rule.kind != Kind::Any && rule.kind != Kind::List && rule.kind != Kind::Custom,
                       hasTwo = rule.test == Test::Between || rule.test == Test::NotBetween;
            bounds->setVisible(isCompared);
            first->setVisible(isCompared && rule.test != Test::None);
            conjunction->setVisible(isCompared && hasTwo);
            second->setVisible(isCompared && hasTwo);
            list->setVisible(rule.kind == Kind::List);
            formula->setVisible(rule.kind == Kind::Custom);
            hint->setText(rule.kind == Kind::Date     ? "Days are written as 2026-12-31 or 31.12.2026."
                          : rule.kind == Kind::Time   ? "Times are written as 18:05."
                          : rule.kind == Kind::List   ? "The cells of the column offer these values: Alt+Down opens the list."
                          : rule.kind == Kind::Length ? "The number of characters in the cell."
                          : rule.kind == Kind::Custom ? "A formula that is TRUE for what is allowed. Write it for the row 2; it moves along for the others."
                                                      : "");
            hint->setVisible(!hint->text().isEmpty());
            problem->clear();
        };
        QObject::connect(kind, &QComboBox::currentIndexChanged, content, show);
        QObject::connect(test, &QComboBox::currentIndexChanged, content, show);
        show();

        // A rule that means nothing is told here, and the dialog stays open.
        dialog.setCheck([&](QPushButton* button) {
            if (button != accept)
                return true;
            const std::string wrong = sheet::problemOf(read());
            problem->setText(qs(wrong));
            return wrong.empty();
        });
        if (dialog.wait() != accept)
            return std::nullopt;
        return read();
    }

    std::optional<FilterChoice> chooseFilter(Host& host, const std::string& column, const std::vector<FilterValue>& values, const FilterChoice& present)
    {
        Box dialog(owner(host), "Filter and order", "Which rows are shown, by the column '" + column + "'?");
        dialog.addCancel();
        auto* accept = dialog.addButton("OK", Box::Place::Accept);

        struct Item
        {
            FilterValue value;
            std::string key; ///< that the search field looks into
            bool isShown = true;
        };
        std::vector<Item> all;
        for (const auto& each : values)
            all.push_back({each, searchKey(sheet::onOneLine(each.text)), !present.shown || present.shown->contains(each.text)});

        auto *none = new QRadioButton("As in the sheet"), *rising = new QRadioButton("Ascending"), *falling = new QRadioButton("Descending");
        (!present.isDescending ? none : *present.isDescending ? falling : rising)->setChecked(true);
        auto* orders = row(12, {label("Order:"), none, rising, falling, spring()});

        auto* field = new LineField;
        field->setPlaceholderText("Find a value");
        auto* list = new Sized<RowList>(QSize(px(420) - 22, px(300)));
        list->setItemDelegate(new ValueDelegate(list));
        auto* state = styledLabel("", "dim small");
        const auto count = [&all, state] {
            int rows = 0, shown = 0;
            for (const auto& each : all)
            {
                rows += each.value.rows;
                shown += each.isShown ? each.value.rows : 0;
            }
            state->setText(qs(std::to_string(shown) + " of " + std::to_string(rows) + " rows"));
        };
        const auto itemOf = [&all](const QListWidgetItem* shown) -> Item& { return all[static_cast<std::size_t>(shown->data(ValueDelegate::NUMBER).toInt())]; };
        QObject::connect(list, &QListWidget::itemChanged, list, [itemOf, count](const QListWidgetItem* changed) {
            itemOf(changed).isShown = changed->checkState() == Qt::Checked;
            count();
        });
        const auto fill = [&all, list, field] {
            const QSignalBlocker quiet(list);
            const std::string wanted = searchKey(trim(str(field->text())));
            list->clear();
            for (std::size_t i = 0; i < all.size(); ++i)
            {
                if (!wanted.empty() && all[i].key.find(wanted) == std::string::npos)
                    continue;
                auto* made = new QListWidgetItem(qs(sheet::onOneLine(all[i].value.text)), list);
                made->setData(ValueDelegate::NUMBER, static_cast<int>(i));
                made->setData(ValueDelegate::ROWS, all[i].value.rows);
                made->setCheckState(all[i].isShown ? Qt::Checked : Qt::Unchecked);
            }
        };
        QObject::connect(field, &QLineEdit::textChanged, list, fill);
        // The buttons are for what the field has found.
        const auto mark = [list, itemOf, count](bool isShown) {
            {
                const QSignalBlocker quiet(list);
                for (int i = 0; i < list->count(); ++i)
                {
                    list->item(i)->setCheckState(isShown ? Qt::Checked : Qt::Unchecked);
                    itemOf(list->item(i)).isShown = isShown;
                }
            }
            count();
        };
        auto* buttons = row(6, {toolButton("All", "Show the rows of all values that are in the list", [mark] { mark(true); }),
                                toolButton("None", "Leave out the rows of all values that are in the list", [mark] { mark(false); }), spring(), state});
        fill();
        count();
        dialog.setContent(ui::column(8, {orders, field, buttons, list}));
        dialog.setFirst(field);
        if (dialog.wait() != accept)
            return std::nullopt;
        FilterChoice choice;
        if (!none->isChecked())
            choice.isDescending = falling->isChecked();
        if (std::ranges::any_of(all, [](const Item& each) { return !each.isShown; }))
        {
            choice.shown.emplace();
            for (const auto& each : all)
                if (each.isShown)
                    choice.shown->insert(each.value.text);
        }
        return choice;
    }
}

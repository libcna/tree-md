#include <QLineEdit>
#include <QPainter>

#include "treemd/ui/Dialogs.hpp"
#include "treemd/ui/NoteLook.hpp"
#include "treemd/ui/Widgets.hpp"

namespace treemd::ui
{
    using namespace core;
    using namespace treemd::core::utils;
    
    const std::vector<std::pair<std::string, std::string>>& noteColors()
    {
        static const std::vector<std::pair<std::string, std::string>> colors{{"red", "#e5484d"},  {"orange", "#f0803c"}, {"yellow", "#e8b90a"}, {"green", "#3fa45b"}, {"teal", "#1fa3a3"},
                                                                             {"blue", "#3b82e6"}, {"purple", "#8e5bd8"}, {"pink", "#e0569b"},   {"brown", "#9a6a43"}, {"grey", "#8a919c"}};
        return colors;
    }

    std::optional<std::string> noteColor(const std::string& text)
    {
        const std::string name = foldCase(trim(text));
        for (const auto& [known, value] : noteColors())
            if (known == name || (known == "grey" && name == "gray"))
                return value;
        if (name.size() != 7 || name[0] != '#' || name.find_first_not_of("0123456789abcdef", 1) != std::string::npos)
            return std::nullopt;
        return name;
    }

    bool isNoteIcon(const std::string& text)
    {
        int letters = 0;
        for (std::size_t at = 0; at < text.size(); at += static_cast<std::size_t>(utf8Length(text, at)))
            ++letters;
        return letters > 0 && letters <= 8 && splitEmoji(text).size() == 1 && (splitEmoji(text).front().emoji || letters <= 2);
    }

    namespace
    {
        constexpr int SPACE = 4; ///< between the dot and the icon

        /// Emoji have a font of their own, in which one is about as wide as it was drawn for: 15 of 100 %.
        QFont iconFont(const std::string& icon, const QFont& usual)
        {
            if (colorEmojiFamily().isEmpty() || !splitEmoji(icon).front().emoji)
                return usual;
            QFont font(colorEmojiFamily());
            font.setPixelSize(px(12));
            return font;
        }
    }

    int noteMarkWidth(const std::string& icon, const std::string& color, const QFont& font)
    {
        const std::string shown = trim(icon);
        const int dot = noteColor(color) ? px(9) : 0, sign = isNoteIcon(shown) ? QFontMetrics(iconFont(shown, font)).horizontalAdvance(qs(shown)) : 0;
        return dot + sign + (dot > 0 && sign > 0 ? SPACE : 0);
    }

    void paintNoteMark(QPainter& painter, const QRect& box, const std::string& icon, const std::string& color)
    {
        painter.save();
        int left = box.left();
        if (const auto wanted = noteColor(color))
        {
            const int size = px(9);
            painter.save();
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(qs(*wanted)));
            painter.drawEllipse(QRectF(left, box.top() + (box.height() - size) / 2.0, size, size));
            painter.restore();
            left += size + SPACE;
        }
        if (const std::string shown = trim(icon); isNoteIcon(shown))
        {
            painter.setFont(iconFont(shown, painter.font()));
            painter.drawText(QRect(left, box.top(), box.right() - left + 1, box.height()), Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine | Qt::TextDontClip, qs(shown));
        }
        painter.restore();
    }
}

namespace treemd::ui::dialogs
{
    namespace
    {
        /// What the tree shows before the title.
        class Mark : public QWidget
        {
        public:
            void show(const std::string& icon, const std::string& color)
            {
                icon_ = icon;
                color_ = color;
                const int wide = noteMarkWidth(icon, color, font());
                setFixedSize(wide, px(18));
                setVisible(wide > 0);
                update();
            }

        protected:
            void paintEvent(QPaintEvent*) override
            {
                QPainter painter(this);
                painter.setPen(theme().text);
                paintNoteMark(painter, rect(), icon_, color_);
            }

        private:
            std::string icon_, color_;
        };

        /// A flat button that shows a mark and puts @p value into @p field.
        QPushButton* choice(const std::string& value, const std::string& icon, const std::string& color, QLineEdit* field)
        {
            auto* made = toolButton({}, {}, [field, value] { field->setText(qs(value)); });
            made->setAccessibleName(qs(value));
            const QSize size(noteMarkWidth(icon, color, made->font()), px(17));
            const double factor = made->devicePixelRatioF();
            QPixmap picture(size * factor);
            picture.setDevicePixelRatio(factor);
            picture.fill(Qt::transparent);
            QPainter painter(&picture);
            painter.setFont(made->font());
            painter.setPen(theme().text);
            paintNoteMark(painter, QRect(QPoint(), size), icon, color);
            painter.end();
            made->setIcon(picture);
            made->setIconSize(size);
            return made;
        }
    }

    std::optional<NoteLook> chooseLook(Host& host, const std::string& title, const NoteLook& present)
    {
        Box dialog(owner(host), "Icon and colour", "How shall the tree show '" + title + "'?");
        dialog.addCancel();
        auto* accept = dialog.addButton("OK", Box::Place::Accept);

        auto* icon = new LineField(qs(present.icon));
        icon->setPlaceholderText("An emoji, or nothing");
        auto* color = new LineField(qs(present.color));
        color->setPlaceholderText("A name, #rrggbb, or nothing");
        auto* mark = new Mark;
        auto* wrong = styledLabel("", "dim");
        auto* sample = row(6, {mark, label(title), wrong, spring()});
        sample->setMinimumHeight(px(24));
        const auto show = [=] {
            const std::string sign = str(icon->text()), name = str(color->text());
            mark->show(sign, name);
            const bool wrongIcon = !trim(sign).empty() && !isNoteIcon(trim(sign)), wrongColor = !trim(name).empty() && !noteColor(name);
            wrong->setText(wrongIcon ? "The icon is one emoji, or one or two letters." : wrongColor ? "This colour is not known." : "");
        };
        QObject::connect(icon, &QLineEdit::textChanged, sample, show);
        QObject::connect(color, &QLineEdit::textChanged, sample, show);
        show();

        auto* icons = new QWidget;
        auto* flow = new FlowLayout(icons, 2);
        for (const char* each : {"📁", "📌", "⭐", "❗", "❓", "✅", "🚧", "🔥", "💡", "📅", "📖", "📝", "📚", "🎓", "💼", "🏠", "👪", "👤", "❤️", "🎂", "💰", "🛒", "🧾", "🏦", "🚗", "✈️", "🗺️", "⛰️",
                                 "🍽️", "☕", "🎵", "🎬", "🎮", "⚽", "💊", "🩺", "🐾", "🌱", "💻", "🐛", "🔧", "⚙️", "🔒", "🌍", "✉️", "📞"})
            flow->addWidget(choice(each, each, {}, icon));
        icons->setFixedWidth(px(420));
        auto* colors = row(2, {});
        for (const auto& [name, value] : noteColors())
        {
            auto* button = choice(name, {}, name, color);
            setTip(button, name);
            colors->layout()->addWidget(button);
        }
        colors->layout()->addWidget(spring());
        const auto line = [](const std::string& name, QLineEdit* field) {
            auto* text = label(name);
            text->setMinimumWidth(px(56));
            return row(8, {text, field, button("None", [field] { field->clear(); })});
        };
        dialog.setContent(column(8, {sample, line("Icon", icon), icons, line("Colour", color), colors, styledLabel("They are kept as the properties 'icon' and 'color' of the note.", "dim")}));
        if (dialog.wait() != accept)
            return std::nullopt;
        return NoteLook{trim(str(icon->text())), trim(str(color->text()))};
    }
}

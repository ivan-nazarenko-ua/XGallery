#include "ui/widgets/wrappingcheckbox.h"

#include "ui/widgets/wrappedtext.h"

#include <QPainter>
#include <QStyle>
#include <QStyleOptionButton>
#include <QTextLayout>

#include <cmath>

WrappingCheckBox::WrappingCheckBox(const QString &text, QWidget *parent)
    : QCheckBox(parent)
    , m_text(text)
{
    setSizePolicy(WrappedText::heightForWidthPolicy());
}

int WrappingCheckBox::heightForWidth(int width) const
{
    const int textHeight = int(std::ceil(WrappedText::height(m_text, font(), width - textLeft())));
    return qMax(indicatorSize().height(), textHeight);
}

QSize WrappingCheckBox::sizeHint() const
{
    const int width = textLeft() + fontMetrics().horizontalAdvance(m_text);
    return QSize(width, heightForWidth(width));
}

void WrappingCheckBox::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    QTextLayout layout(m_text, font());
    const qreal textHeight = WrappedText::layout(layout, qMax(1, width() - textLeft()));
    const QSize box = indicatorSize();
    const qreal firstLine = layout.lineCount() > 0 ? layout.lineAt(0).height() : box.height();

    QStyleOptionButton option;
    initStyleOption(&option);
    option.rect = QRect(QPoint(0, qMax(0, int(std::round((firstLine - box.height()) / 2)))), box);
    style()->drawPrimitive(QStyle::PE_IndicatorCheckBox, &option, &painter, this);

    const QPointF textTopLeft(textLeft(), qMax(0.0, (box.height() - firstLine) / 2));
    painter.setPen(palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled, QPalette::WindowText));
    layout.draw(&painter, textTopLeft);

    if (option.state & QStyle::State_HasFocus) {
        QStyleOptionFocusRect focus;
        focus.initFrom(this);
        focus.rect = QRectF(textTopLeft, QSizeF(layout.boundingRect().width(), textHeight))
                         .toAlignedRect()
                         .adjusted(-1, 0, 1, 0)
                         .intersected(rect());
        style()->drawPrimitive(QStyle::PE_FrameFocusRect, &focus, &painter, this);
    }
}

QSize WrappingCheckBox::indicatorSize() const
{
    return QSize(style()->pixelMetric(QStyle::PM_IndicatorWidth, nullptr, this),
                 style()->pixelMetric(QStyle::PM_IndicatorHeight, nullptr, this));
}

int WrappingCheckBox::textLeft() const
{
    return indicatorSize().width() + style()->pixelMetric(QStyle::PM_CheckBoxLabelSpacing, nullptr, this);
}

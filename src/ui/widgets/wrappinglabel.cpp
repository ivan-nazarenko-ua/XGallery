#include "ui/widgets/wrappinglabel.h"

#include "ui/widgets/wrappedtext.h"

#include <QPainter>
#include <QTextLayout>

#include <cmath>

WrappingLabel::WrappingLabel(const QString &text, QWidget *parent)
    : QWidget(parent)
    , m_text(text)
{
    setSizePolicy(WrappedText::heightForWidthPolicy());
}

int WrappingLabel::heightForWidth(int width) const
{
    return qMax(fontMetrics().height(), int(std::ceil(WrappedText::height(m_text, font(), width))));
}

QSize WrappingLabel::sizeHint() const
{
    const int width = fontMetrics().horizontalAdvance(m_text);
    return QSize(width, heightForWidth(width));
}

void WrappingLabel::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    QTextLayout layout(m_text, font());
    WrappedText::layout(layout, qMax(1, width()));
    painter.setPen(palette().color(QPalette::WindowText));
    layout.draw(&painter, QPointF(0, 0));
}

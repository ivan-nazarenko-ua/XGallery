#include "ui/widgets/wrappingitemdelegate.h"

#include "ui/widgets/wrappedtext.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QPainter>
#include <QResizeEvent>
#include <QTextLayout>

#include <cmath>

WrappingItemDelegate::WrappingItemDelegate(QAbstractItemView *view)
    : QStyledItemDelegate(view)
    , m_view(view)
{
    view->viewport()->installEventFilter(this);
}

bool WrappingItemDelegate::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_view->viewport() && event->type() == QEvent::Resize) {
        const int width = static_cast<QResizeEvent *>(event)->size().width();
        if (width != m_width) {
            m_width = width;
            // Queued: not inside the resize, which a new layout may cause again (scroll bar).
            QMetaObject::invokeMethod(m_view, [view = m_view] { view->doItemsLayout(); }, Qt::QueuedConnection);
        }
    }
    return QStyledItemDelegate::eventFilter(watched, event);
}

QSize WrappingItemDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);
    const auto *view = qobject_cast<const QAbstractItemView *>(opt.widget);
    const int width = view ? view->viewport()->width() : opt.rect.width();
    const int oneLine = QStyledItemDelegate::sizeHint(option, index).height();
    QTextLayout layout(opt.text, opt.font);
    const qreal textHeight = WrappedText::layout(layout, qMax(1, width - 2 * textMargin(opt)));
    // Same padding around the text as a one-line entry has.
    const int padding = oneLine - QFontMetrics(opt.font).height();
    return QSize(width, qMax(oneLine, int(std::ceil(textHeight)) + padding));
}

void WrappingItemDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const
{
    QStyleOptionViewItem opt(option);
    initStyleOption(&opt, index);
    const QString text = opt.text;
    opt.text.clear(); // the style draws the panel only, the text is ours
    QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
    style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);

    const int margin = textMargin(opt);
    const QRect rect = opt.rect.adjusted(margin, 0, -margin, 0);
    QTextLayout layout(text, opt.font);
    const qreal height = WrappedText::layout(layout, qMax(1, rect.width()));
    const QPalette::ColorGroup group = !(opt.state & QStyle::State_Enabled) ? QPalette::Disabled
                                     : (opt.state & QStyle::State_Active)   ? QPalette::Active
                                                                            : QPalette::Inactive;
    const QPalette::ColorRole role = (opt.state & QStyle::State_Selected) ? QPalette::HighlightedText
                                                                           : QPalette::Text;
    painter->save();
    painter->setPen(opt.palette.color(group, role));
    painter->setClipRect(opt.rect);
    layout.draw(painter, QPointF(rect.left(), rect.top() + (rect.height() - height) / 2));
    painter->restore();
}

int WrappingItemDelegate::textMargin(const QStyleOptionViewItem &opt)
{
    // As QCommonStyle places item text.
    const QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
    return style->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, opt.widget) + 1;
}

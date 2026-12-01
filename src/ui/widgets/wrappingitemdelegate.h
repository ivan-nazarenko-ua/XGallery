#ifndef WRAPPINGITEMDELEGATE_H
#define WRAPPINGITEMDELEGATE_H

#include <QStyledItemDelegate>

class QAbstractItemView;

// Tag list entries as wide as the list, long names wrapped onto more lines instead of a
// horizontal scroll bar. Background, selection and colours (grey group headers) come from the style.
class WrappingItemDelegate : public QStyledItemDelegate
{
public:
    explicit WrappingItemDelegate(QAbstractItemView *view);

    // The heights depend on the width of the visible part. It also changes when the vertical scroll
    // bar appears or goes, which the view's own Adjust mode misses: entries kept their old heights
    // and wrapped text ran into the next entry.
    bool eventFilter(QObject *watched, QEvent *event) override;

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override;

private:
    static int textMargin(const QStyleOptionViewItem &opt);

    QAbstractItemView *m_view;
    int m_width = -1; // of the viewport at the last layout request
};

#endif // WRAPPINGITEMDELEGATE_H

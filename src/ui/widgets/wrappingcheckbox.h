#ifndef WRAPPINGCHECKBOX_H
#define WRAPPINGCHECKBOX_H

#include <QCheckBox>
#include <QString>

// A checkbox whose text wraps onto more lines instead of being cut. The box stands beside the first line;
// the whole widget, text included, is clickable. The text is plain (no '&' mnemonic).
class WrappingCheckBox : public QCheckBox
{
public:
    WrappingCheckBox(const QString &text, QWidget *parent);

    bool hasHeightForWidth() const override { return true; }

    int heightForWidth(int width) const override;

    QSize sizeHint() const override;

    QSize minimumSizeHint() const override { return indicatorSize(); }

protected:
    bool hitButton(const QPoint &pos) const override { return rect().contains(pos); }

    void paintEvent(QPaintEvent *) override;

private:
    QSize indicatorSize() const;

    int textLeft() const;

    QString m_text;
};

#endif // WRAPPINGCHECKBOX_H

#ifndef WRAPPINGLABEL_H
#define WRAPPINGLABEL_H

#include <QString>
#include <QWidget>

// A label whose text wraps like WrappingCheckBox's (QLabel can't break a word longer than a line).
class WrappingLabel : public QWidget
{
public:
    WrappingLabel(const QString &text, QWidget *parent);

    bool hasHeightForWidth() const override { return true; }

    int heightForWidth(int width) const override;

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QString m_text;
};

#endif // WRAPPINGLABEL_H

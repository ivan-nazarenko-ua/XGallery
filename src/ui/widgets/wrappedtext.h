#ifndef WRAPPEDTEXT_H
#define WRAPPEDTEXT_H

#include <QSizePolicy>
#include <QtGlobal>

class QFont;
class QString;
class QTextLayout;

namespace WrappedText {

// Lays text out in lines of the given width: at word boundaries, a word longer than a line is
// broken anywhere (like CSS overflow-wrap: break-word). Returns the height of the text.
qreal layout(QTextLayout &layout, qreal width);

// The height of the text laid out that way in lines of the given width.
qreal height(const QString &text, const QFont &font, int width);

// A size policy for equal columns (a long text never widens its column) whose height follows the width.
QSizePolicy heightForWidthPolicy();

} // namespace WrappedText

#endif // WRAPPEDTEXT_H

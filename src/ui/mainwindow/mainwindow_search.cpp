#include "download/downloaddialog.h"
#include "ui/collectiondialog.h"
#include "ui/duplicatesdialog.h"
#include "ui/gallerydialog.h"
#include "ui/imagemetadialog.h"
#include "ui/mainwindow/mainwindow.h"
#include "ui/widgets/wrappedtext.h"

#include <QCheckBox>
#include <QComboBox>
#include <QInputMethodEvent>
#include <QLineEdit>
#include <QTextCharFormat>
#include <QtConcurrent>

// The search fields and what they search for.

// Service entry of the search fields and the tag list: "images without tags". Never a real tag
// ('<' and '>' are not allowed in tag names), shown in the UI language.
QString MainWindow::noTagsDisplayName()
{
    return tr("<без тегів>");
}

QString MainWindow::tagsText(const QStringList &tags, bool noTags)
{
    return (noTags ? QStringList{noTagsDisplayName()} + tags : tags).join(", ");
}

// A translucent selection colour: stays readable with any system theme.
QColor MainWindow::noTagsBackground() const
{
    QColor color = palette().color(QPalette::Highlight);
    color.setAlpha(70);
    return color;
}

// QLineEdit has no API for formatting a part of its text; an input method event without preedit
// text is the way to pass it text formats. They are given relative to the cursor and must be
// sent again after every text change.
void MainWindow::highlightNoTags(QLineEdit *edit)
{
    QTextCharFormat format;
    format.setFontWeight(QFont::Bold);
    format.setBackground(noTagsBackground());

    const QString shownNoTags = Db::normalizeTag(noTagsDisplayName());
    const QString text = edit->text();
    QList<QInputMethodEvent::Attribute> attributes;
    for (qsizetype start = 0; start < text.size();) {
        qsizetype end = text.indexOf(u',', start);
        if (end < 0) {
            end = text.size();
        }
        if (Db::normalizeTag(text.mid(start, end - start)) == shownNoTags) { // the same test as parseTags
            qsizetype first = start, last = end;
            while (text[first].isSpace()) {
                ++first;
            }
            while (text[last - 1].isSpace()) {
                --last;
            }
            attributes << QInputMethodEvent::Attribute(QInputMethodEvent::TextFormat,
                                                       int(first) - edit->cursorPosition(), int(last - first), format);
        }
        start = end + 1;
    }
    QInputMethodEvent event(QString(), attributes);
    QCoreApplication::sendEvent(edit, &event);
}

QStringList MainWindow::parseTags(const QString &text, bool *noTags)
{
    const QString shownNoTags = Db::normalizeTag(noTagsDisplayName());
    if (noTags) {
        *noTags = false;
    }
    QStringList tags;
    for (const QString &part : text.split(',', Qt::SkipEmptyParts)) {
        const QString tag = Db::normalizeTag(part);
        if (tag == shownNoTags) {
            if (noTags) {
                *noTags = true;
            }
        } else if (!tag.isEmpty() && !tags.contains(tag)) {
            tags << tag;
        }
    }
    return tags;
}

void MainWindow::applySearch()
{
    m_query.include = parseTags(m_includeEdit->text(), &m_query.onlyUntagged);
    m_query.exclude = parseTags(m_excludeEdit->text(), &m_query.skipUntagged);
    m_query.exact = m_exactCheck->isChecked();
    // Show what is actually searched for (normalized spelling).
    m_includeEdit->setText(tagsText(m_query.include, m_query.onlyUntagged));
    m_excludeEdit->setText(tagsText(m_query.exclude, m_query.skipUntagged));
    loadPage(0);
    if (m_hideForeignTagsCheck->isChecked()) {
        reloadTags(); // the list follows the latest search
    }
}

void MainWindow::clearSearch()
{
    m_includeEdit->clear();
    m_excludeEdit->clear();
    m_exactCheck->setChecked(false);
    applySearch();
}

void MainWindow::addTagToEdit(QLineEdit *edit, const QString &tag)
{
    bool noTags = false, addNoTags = false;
    QStringList tags = parseTags(edit->text(), &noTags);
    const QString internal = parseTags(tag, &addNoTags).value(0);
    if (!internal.isEmpty() && !tags.contains(internal)) {
        tags << internal;
    }
    edit->setText(tagsText(tags, noTags || addNoTags));
}

Db::SortOrder MainWindow::sortOrder() const
{
    return Db::SortOrder(m_sortCombo->currentData().toInt());
}

Db::TagQuery MainWindow::collectionQuery() const
{
    Db::TagQuery query;
    query.collectionId = m_openCollectionId;
    query.skipHidden = hidesHiddenTags();
    return query;
}

Db::TagQuery MainWindow::searchQuery() const
{
    Db::TagQuery query = m_query;
    query.skipHidden = hidesHiddenTags();
    return query;
}

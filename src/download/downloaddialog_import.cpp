#include "core/freespace.h"
#include "download/downloaddialog.h"
#include "download/downloadnames.h"
#include "ui/widgets/busyspinner.h"

#include <QDir>
#include <QFutureWatcher>
#include <QLabel>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QtConcurrent>

// The end of a run: the downloaded files go into the gallery, then the summary.

namespace {

constexpr int MaxListedFailures = 20;

} // namespace

void DownloadDialog::importDownloads()
{
    if (m_items.isEmpty()) {
        finishRun(downloadSummary(), !failures().isEmpty());
        return;
    }
    m_importing = true;
    m_spinner->stop();
    m_startButton->setEnabled(false);
    m_progress->setRange(0, 0);
    m_statusLabel->setText(tr("Додаю файли в галерею…"));

    // Hidden tags while showing them is off: none of their changes is saved; the ones typed in meanwhile
    // are not given to the files (whoever typed them must not learn they exist).
    const QStringList guarded = m_protectedTags ? m_protectedTags() : QStringList();
    if (!guarded.isEmpty()) {
        for (Scanner::ImportItem &item : m_items) {
            item.tags.removeIf([&](const QString &tag) {
                return guarded.contains(tag) && m_typedWhileConcealing.contains(tag);
            });
        }
    }

    // The groups chosen for new tags go in first: the collection the files make is named with them.
    QHash<QString, TagPlace> groups;
    for (auto it = m_pendingGroups.cbegin(); it != m_pendingGroups.cend(); ++it) {
        if (m_runTags.contains(it.key()) && !guarded.contains(it.key())) {
            groups.insert(it.key(), it.value());
        }
    }
    if (!Db::prepareTagGroups(m_gallery.id, groups)) {
        QMessageBox::warning(this, windowTitle(), tr("Не вдалося змінити групу тегу:\n%1").arg(Db::lastError()));
    }

    auto *watcher = new QFutureWatcher<Scanner::ImportStats>(this);
    connect(watcher, &QFutureWatcherBase::progressRangeChanged, m_progress, &QProgressBar::setRange);
    connect(watcher, &QFutureWatcherBase::progressValueChanged, m_progress, &QProgressBar::setValue);
    connect(watcher, &QFutureWatcherBase::progressTextChanged, m_statusLabel, &QLabel::setText);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        watcher->deleteLater();
        const Scanner::ImportStats stats = watcher->future().resultCount() > 0 ? watcher->result()
                                                                                : Scanner::ImportStats{};
        if (!m_pendingGroups.isEmpty()) {
            // Tags made in advance for their groups that no file got (nothing imported): gone again, still pending.
            QString error;
            Db::deleteUnusedTags(QSqlDatabase::database(Db::MainConnection), m_gallery.id, &error);
            const QHash<QString, TagPlace> pending = m_pendingGroups; // keepPendingGroups clears the member
            keepPendingGroups(pending);
        }
        emit filesAdded();
        QString message = downloadSummary();
        message += "\n" + tr("Додано в галерею — %1 (папка «%2»).").arg(stats.copied).arg(m_targetDir);
        if (stats.outOfSpace) {
            message += "\n" + tr("На диску галереї закінчилося місце: решту файлів не додано.");
        }
        if (stats.reserveReached && !m_reserveReached) {
            message += "\n\n" + FreeSpace::reserveStop();
        }
        if (stats.ignored > 0) {
            message += "\n" + tr("Пропущено службових файлів (Thumbs.db, desktop.ini тощо) — %1.").arg(stats.ignored);
        }
        if (!stats.failed.isEmpty()) {
            message += "\n\n" + tr("Не вдалося скопіювати:\n%1").arg(stats.failed.join('\n'));
        }
        if (!stats.error.isEmpty()) {
            message += "\n\n" + stats.error;
        }
        finishRun(message, !failures().isEmpty() || !stats.failed.isEmpty() || !stats.error.isEmpty()
                               || stats.reserveReached || m_reserveReached);
    });
    const qint64 galleryId = m_gallery.id;
    const QString root = m_gallery.rootFolder;
    const QList<Scanner::ImportItem> items = m_items;
    watcher->setFuture(QtConcurrent::run([galleryId, root, items](QPromise<Scanner::ImportStats> &promise) {
        Scanner::importFiles(promise, galleryId, root, items);
    }));
}

QList<DownloadDialog::Failure> DownloadDialog::failures() const
{
    QList<Failure> all = m_failed;
    if (m_attempt > 1 && m_next < m_retrying.size()) {
        all += m_retrying.mid(m_next); // m_queue follows m_retrying
    }
    return all;
}

QString DownloadDialog::downloadSummary() const
{
    const QList<Failure> failed = failures();
    QString message;
    if (m_stopped) {
        message = tr("Завантаження зупинено.") + "\n";
    }
    if (!m_writeError.isEmpty()) {
        message = tr("Не вдалося записати файл у тимчасову папку (%1): %2\nЗавантаження зупинено без повторних "
                     "спроб, уже завантажене додається в галерею.")
                      .arg(QDir::toNativeSeparators(m_tempDir ? m_tempDir->path() : QDir::tempPath()), m_writeError)
                  + "\n\n";
    }
    if (m_reserveReached) {
        message = FreeSpace::reserveStop() + "\n" + tr("Решту посилань не завантажено.") + "\n\n";
    }
    if (m_runProfile.mode == DownloadProfile::Mode::Page) {
        return message + tr("Сторінку завантажено.");
    }
    message += tr("Знайдено посилань — %1, завантажено — %2, з помилкою — %3.")
                   .arg(m_links.size())
                   .arg(m_items.size())
                   .arg(failed.size());
    if (m_attempt > 1) {
        message += "\n" + tr("Спроб: %1 з %2.").arg(m_attempt).arg(m_runProfile.attempts);
    }
    if (m_retriesDeclined) {
        message += "\n" + tr("Повторні спроби скасовано: пауза була б надто довгою.");
    }
    if (!failed.isEmpty()) {
        QStringList lines;
        for (const Failure &failure : failed.mid(0, MaxListedFailures)) {
            lines << tr("%1 — %2").arg(m_links.at(failure.index).toDisplayString(), failure.reason);
        }
        message += "\n\n" + tr("Не завантажено:") + "\n" + lines.join('\n');
        if (failed.size() > MaxListedFailures) {
            message += "\n" + tr("…і ще %1").arg(failed.size() - MaxListedFailures);
        }
    }
    return message;
}

void DownloadDialog::finishRun(const QString &summary, bool problems)
{
    m_file.reset();
    m_tempDir.reset(); // removes the downloaded copies: the gallery has its own now
    setRunning(false);
    if (problems) {
        QMessageBox::warning(this, windowTitle(), summary);
    } else {
        QMessageBox::information(this, windowTitle(), summary);
    }
}

#include "core/freespace.h"
#include "download/downloaddialog.h"
#include "download/downloadnames.h"
#include "download/htmllinks.h"
#include "ui/tagpickerdialog.h"
#include "ui/widgets/busyspinner.h"

#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QtConcurrent>

// The run: the page, its links, the files one by one, attempts.

namespace {

constexpr qint64 MaxPageBytes = 64LL * 1024 * 1024;          // a page to search for links

constexpr int MinPauseMs = 100;

constexpr int MaxPauseMs = 3000;

constexpr qint64 DefaultRetryPauseMs = 10'000;   // no Retry-After from the server

constexpr qint64 AskAboveRetryPauseMs = 60'000;  // a longer pause only with the user's "yes"

constexpr qint64 MaxTimerMs = 24LL * 3600 * 1000; // QTimer takes an int

} // namespace

void DownloadDialog::startOrStop()
{
    if (!m_running) {
        start();
        return;
    }
    if (m_importing) {
        return;
    }
    m_stopped = true;
    m_startButton->setEnabled(false); // until what's downloaded is in the gallery
    if (m_pauseTimer.isActive() || m_retryTimer.isActive()) {
        m_pauseTimer.stop();
        m_retryTimer.stop();
        m_countdownTimer.stop();
        importDownloads();
    } else {
        m_fetcher->abort(); // its finished() goes on from there
    }
}

void DownloadDialog::start()
{
    QUrl url = QUrl::fromUserInput(m_urlEdit->text().trimmed());
    const QString scheme = url.scheme().toLower();
    if (m_urlEdit->text().trimmed().isEmpty() || !url.isValid() || url.host().isEmpty()
        || (scheme != QLatin1String("http") && scheme != QLatin1String("https"))) {
        QMessageBox::information(this, windowTitle(), tr("Впиши адресу сторінки (http:// або https://)."));
        m_urlEdit->setFocus();
        return;
    }
    const QString folder = m_folderCombo->currentText().trimmed();
    if (folder.isEmpty()) {
        QMessageBox::information(this, windowTitle(), tr("Обери кореневу папку."));
        m_folderCombo->setFocus();
        return;
    }
    if (!Scanner::isValidFolderName(folder)) {
        QMessageBox::warning(this, windowTitle(),
                             tr("Недопустима назва папки. Не можна використовувати символи \\ / : * ? \" < > |"));
        m_folderCombo->setFocus();
        return;
    }
    const QDir root(m_gallery.rootFolder);
    if (!root.exists()) {
        QMessageBox::warning(this, windowTitle(), tr("Папка галереї не існує: %1")
                                                      .arg(QDir::toNativeSeparators(m_gallery.rootFolder)));
        return;
    }
    // The database's own room (owner's rule): at the reserve, nothing is downloaded into the gallery.
    if (FreeSpace::dbReserveReached()) {
        QMessageBox::warning(this, windowTitle(), FreeSpace::reserveRefusal());
        return;
    }
    // Files go to the temporary folder first, then into the gallery: little room on either drive is asked about.
    {
        QStringList low;
        const QString temp = QDir::tempPath();
        for (const QString &path : {m_gallery.rootFolder, temp}) {
            if (path == temp && FreeSpace::sameDrive(temp, m_gallery.rootFolder)) {
                break;
            }
            const qint64 free = FreeSpace::available(path);
            if (free >= 0 && free < FreeSpace::LowSpaceBytes) {
                low << tr("%1 (%2) — вільно %3")
                           .arg(FreeSpace::driveOf(path),
                                path == temp ? tr("тимчасова папка") : tr("галерея"),
                                QLocale().formattedDataSize(free));
            }
        }
        if (!low.isEmpty()
            && QMessageBox::warning(this, windowTitle(),
                                    tr("На диску менше 100 МБ вільного місця:\n%1\n\nКоли місце закінчиться, "
                                       "завантаження зупиниться. Справді почати завантаження?")
                                        .arg(low.join('\n')),
                                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
                   != QMessageBox::Yes) {
            return;
        }
    }
    m_tempDir = std::make_unique<QTemporaryDir>();
    if (!m_tempDir->isValid()) {
        QMessageBox::warning(this, windowTitle(), tr("Не вдалося створити тимчасову папку:\n%1")
                                                      .arg(m_tempDir->errorString()));
        m_tempDir.reset();
        return;
    }

    m_runProfile = profileFromFields();
    m_runTags = m_tags;
    for (const QString &tag : std::as_const(m_concealedTags)) {
        if (!m_runTags.contains(tag)) {
            m_runTags << tag;
        }
    }
    m_targetDir = folder + '/' + DownloadNames::nextFolderName(root.filePath(folder));
    m_links.clear();
    m_queue.clear();
    m_next = 0;
    m_attempt = 1;
    m_retriesDeclined = false;
    m_writeError.clear();
    m_reserveReached = false;
    m_failed.clear();
    m_retrying.clear();
    m_items.clear();
    m_stopped = false;
    m_fetcher->setUserAgent(m_runProfile.userAgent);
    m_fetcher->setCredentials({m_userEdit->text(), m_passwordEdit->text(), m_tokenEdit->text(), url.host()});
    setRunning(true);

    m_progress->setRange(0, 0);
    m_statusLabel->setText(tr("Завантажую сторінку…\n%1").arg(shownUrl(url)));
    connect(m_fetcher, &HttpFetcher::finished, this, &DownloadDialog::onPageFetched, Qt::SingleShotConnection);
    if (m_runProfile.mode == DownloadProfile::Mode::Page) {
        m_file = std::make_unique<QFile>(m_tempDir->filePath(QStringLiteral("page.part")));
        if (!m_file->open(QIODevice::WriteOnly)) {
            disconnect(m_fetcher, &HttpFetcher::finished, this, nullptr);
            finishRun(tr("Не вдалося створити тимчасовий файл:\n%1").arg(m_file->errorString()), true);
            return;
        }
        m_fetcher->get(url, m_file.get());
    } else {
        m_fetcher->get(url, nullptr, MaxPageBytes);
    }
}

void DownloadDialog::onPageFetched(const HttpFetcher::Result &result)
{
    if (m_file) {
        m_file->close();
    }
    if (result.aborted) {
        finishRun(tr("Завантаження зупинено."), false);
        return;
    }
    if (result.ok && m_file && m_file->error() != QFileDevice::NoError) { // close() writes the last bytes
        finishRun(tr("Не вдалося зберегти сторінку:\n%1").arg(m_file->errorString()), true);
        return;
    }
    if (!result.ok) {
        finishRun(tr("Не вдалося завантажити сторінку:\n%1").arg(result.error), true);
        return;
    }

    if (m_runProfile.mode == DownloadProfile::Mode::Page) {
        const QDir target(QDir(m_gallery.rootFolder).filePath(m_targetDir));
        const QString name = DownloadNames::pageFileName(target, result.contentType);
        const QString path = m_tempDir->filePath(name);
        if (!m_file->rename(path)) {
            finishRun(tr("Не вдалося зберегти сторінку:\n%1").arg(m_file->errorString()), true);
            return;
        }
        m_file.reset();
        m_items.append({path, m_targetDir, name, true, m_runTags, false});
        importDownloads();
        return;
    }

    const QString html = HtmlLinks::decodePage(result.body, result.contentType);
    m_links = HtmlLinks::extractLinks(html, m_runProfile, result.finalUrl);
    if (m_links.isEmpty()) {
        finishRun(tr("На сторінці не знайдено посилань, що підходять під профіль."), true);
        return;
    }
    for (int i = 0; i < m_links.size(); ++i) {
        m_queue << i;
    }
    m_progress->setRange(0, int(m_queue.size()));
    m_progress->setValue(0);
    scheduleNextFile();
}

QString DownloadDialog::fileHeader() const
{
    if (m_attempt == 1) {
        return tr("Файл %1 з %2").arg(m_next + 1).arg(m_queue.size());
    }
    return tr("Спроба %1 з %2 · файл %3 з %4")
        .arg(m_attempt)
        .arg(m_runProfile.attempts)
        .arg(m_next + 1)
        .arg(m_queue.size());
}

void DownloadDialog::scheduleNextFile()
{
    if (m_stopped) {
        importDownloads();
        return;
    }
    if (m_next >= m_queue.size()) {
        finishAttempt();
        return;
    }
    // A pause before every request: no load spikes on the server, no anti-bot alarm.
    const int pause = int(QRandomGenerator::global()->bounded(MinPauseMs, MaxPauseMs + 1));
    m_statusLabel->setText(tr("%1: пауза %2 с\n%3")
                               .arg(fileHeader(), QLocale().toString(pause / 1000.0, 'f', 1),
                                    shownUrl(m_links.at(m_queue.at(m_next)))));
    m_spinner->start();
    m_pauseTimer.start(pause);
}

void DownloadDialog::fileFailed(const QString &reason, qint64 retryAfterMs)
{
    m_failed.append({m_queue.at(m_next), reason, retryAfterMs >= 0 ? retryAfterMs : DefaultRetryPauseMs});
    ++m_next;
    m_progress->setValue(m_next);
    scheduleNextFile();
}

void DownloadDialog::localWriteFailed(const QString &reason)
{
    m_failed.append({m_queue.at(m_next), reason, 0});
    ++m_next;
    m_progress->setValue(m_next);
    m_writeError = reason;
    importDownloads(); // no more files, no other attempt
}

void DownloadDialog::finishAttempt()
{
    if (m_failed.isEmpty() || m_attempt >= m_runProfile.attempts) {
        importDownloads();
        return;
    }
    // The longest pause any failed file asked for, waited out after the whole list.
    qint64 pause = 0;
    for (const Failure &failure : std::as_const(m_failed)) {
        pause = qMax(pause, failure.pauseMs);
    }
    pause = qMin(pause, MaxTimerMs);
    if (pause > AskAboveRetryPauseMs) {
        const qint64 seconds = (pause + 999) / 1000;
        const QString wait = seconds >= 3600 ? tr("%1 год %2 хв").arg(seconds / 3600).arg(seconds / 60 % 60)
                                             : tr("%1 хв %2 с").arg(seconds / 60).arg(seconds % 60);
        const auto answer = QMessageBox::question(
            this, windowTitle(),
            tr("Не вдалося завантажити файлів: %1.\n"
               "Сервер просить почекати %2 перед наступною спробою (спроба %3 з %4).\n\n"
               "Чекати? «Ні» — завершити з тим, що вже завантажено.")
                .arg(m_failed.size())
                .arg(wait)
                .arg(m_attempt + 1)
                .arg(m_runProfile.attempts));
        if (answer != QMessageBox::Yes) {
            m_retriesDeclined = true;
            importDownloads();
            return;
        }
    }
    m_retryDeadline = QDeadlineTimer(pause);
    m_spinner->start();
    showRetryCountdown();
    m_countdownTimer.start();
    m_retryTimer.start(int(pause));
}

void DownloadDialog::showRetryCountdown()
{
    const qint64 seconds = (m_retryDeadline.remainingTime() + 999) / 1000;
    const QString left = seconds >= 3600 ? QStringLiteral("%1:%2:%3")
                                               .arg(seconds / 3600)
                                               .arg(seconds / 60 % 60, 2, 10, QLatin1Char('0'))
                                               .arg(seconds % 60, 2, 10, QLatin1Char('0'))
                                         : QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
    m_statusLabel->setText(tr("Не вдалося завантажити файлів: %1.\nСпроба %2 з %3 почнеться через %4")
                               .arg(m_failed.size())
                               .arg(m_attempt + 1)
                               .arg(m_runProfile.attempts)
                               .arg(left));
}

void DownloadDialog::startNextAttempt()
{
    m_countdownTimer.stop();
    m_queue.clear();
    for (const Failure &failure : std::as_const(m_failed)) {
        m_queue << failure.index;
    }
    m_retrying = m_failed;
    m_failed.clear();
    ++m_attempt;
    m_next = 0;
    m_progress->setRange(0, int(m_queue.size()));
    m_progress->setValue(0);
    scheduleNextFile();
}

void DownloadDialog::downloadNextFile()
{
    m_spinner->stop();
    // The database's own room (owner's rule): what is downloaded so far must still fit into the gallery with the
    // reserve left, else the run stops here and that is imported.
    qint64 downloaded = 0;
    for (const Scanner::ImportItem &item : std::as_const(m_items)) {
        downloaded += QFileInfo(item.source).size();
    }
    if (!FreeSpace::keepsDbReserve(m_gallery.rootFolder, downloaded, true)) {
        m_reserveReached = true;
        importDownloads();
        return;
    }
    const int index = m_queue.at(m_next);
    const QUrl url = m_links.at(index);
    // A folder per file: the name it gets later can't collide with another download's.
    // Another attempt of the file reuses its (empty) folder.
    const QString folder = QString::number(index);
    if (!QDir(m_tempDir->path()).mkpath(folder)) {
        localWriteFailed(tr("не вдалося створити тимчасову папку"));
        return;
    }
    m_file = std::make_unique<QFile>(QDir(m_tempDir->filePath(folder)).filePath(QStringLiteral("download.part")));
    if (!m_file->open(QIODevice::WriteOnly)) {
        const QString error = m_file->errorString();
        m_file.reset();
        localWriteFailed(error);
        return;
    }
    const QString header = fileHeader();
    const QString shown = shownUrl(url);
    m_statusLabel->setText(header + "\n" + shown);
    connect(m_fetcher, &HttpFetcher::progress, this, [this, header, shown](qint64 received, qint64) {
        m_statusLabel->setText(tr("%1: %2 КБ\n%3").arg(header).arg(received / 1024).arg(shown));
    });
    connect(m_fetcher, &HttpFetcher::finished, this, &DownloadDialog::onFileFetched, Qt::SingleShotConnection);
    m_fetcher->get(url, m_file.get());
}

void DownloadDialog::onFileFetched(const HttpFetcher::Result &result)
{
    disconnect(m_fetcher, &HttpFetcher::progress, this, nullptr);
    const int index = m_queue.at(m_next);
    const QUrl url = m_links.at(index);
    m_file->close();
    if (result.aborted) {
        m_file->remove();
        m_file.reset();
        importDownloads();
        return;
    }
    // The last buffered bytes are written by close(): a full drive may show only there.
    const bool writeFailed = result.writeFailed || (result.ok && m_file->error() != QFileDevice::NoError);
    if (writeFailed) {
        const QString error = m_file->errorString();
        m_file->remove();
        m_file.reset();
        localWriteFailed(error);
        return;
    }
    if (!result.ok) {
        m_file->remove();
        m_file.reset();
        fileFailed(result.error, result.retryAfterMs);
        return;
    }
    QString name = DownloadNames::nameFromUrl(url);
    if (name.isEmpty()) {
        name = DownloadNames::numberedName(index + 1, int(m_links.size()), DownloadNames::extensionFor(result.contentType));
    }
    const QString path = QFileInfo(m_file->fileName()).dir().filePath(name);
    if (!m_file->rename(path)) {
        const QString error = m_file->errorString();
        m_file->remove();
        m_file.reset();
        fileFailed(error);
        return;
    }
    m_items.append({path, m_targetDir, name, true, m_runTags, false});
    m_file.reset();
    ++m_next;
    m_progress->setValue(m_next);
    scheduleNextFile();
}

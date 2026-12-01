#include "download/downloaddialog.h"
#include "scan/scanner.h"
#include "ui/busydialog.h"
#include "ui/duplicatesdialog.h"
#include "ui/gallerydialog.h"
#include "ui/imagemetadialog.h"
#include "ui/mainwindow/mainwindow.h"
#include "ui/mainwindow/settingskeys.h"
#include "ui/widgets/wrappedtext.h"

#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QtConcurrent>

#include <algorithm>

// Tools of the File and Settings menus: duplicates, junk, junction folders.

void MainWindow::findDuplicates()
{
    const Gallery *gallery = currentGallery();
    if (isBusy()) {
        return;
    }
    if (!gallery) {
        QMessageBox::information(this, tr("Дублікати"), tr("Спершу створи галерею."));
        return;
    }

    DuplicatesDialog dialog(*gallery, this);
    dialog.exec();
    if (dialog.changed()) {
        reloadTags();
        loadPage(m_offset);
    }
}

void MainWindow::deleteJunk()
{
    const Gallery *gallery = currentGallery();
    if (isBusy()) {
        return;
    }
    if (!gallery) {
        QMessageBox::information(this, tr("Сміття"), tr("Спершу створи галерею."));
        return;
    }
    if (!QFileInfo(gallery->rootFolder).isDir()) {
        QMessageBox::warning(this, tr("Сміття"),
                             tr("Папка недоступна:\n%1").arg(QDir::toNativeSeparators(gallery->rootFolder)));
        return;
    }

    auto *watcher = new QFutureWatcher<Scanner::JunkScan>(this);
    runBusy(watcher, tr("Шукаю сміття…"));
    const QString root = gallery->rootFolder;
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, root] {
        const Scanner::JunkScan junk = watcher->result();
        if (junk.junkFiles.isEmpty() && junk.emptyFolders.isEmpty()) {
            QMessageBox::information(this, tr("Сміття"), tr("Сміття не знайдено."));
            return;
        }

        auto sortedRelative = [&root](const QStringList &paths) {
            QStringList list;
            for (const QString &path : paths) {
                list << QDir::toNativeSeparators(QDir(root).relativeFilePath(path));
            }
            std::sort(list.begin(), list.end(), [](const QString &a, const QString &b) {
                return QString::compare(a, b, Qt::CaseInsensitive) < 0;
            });
            return list;
        };
        QString details;
        if (!junk.junkFiles.isEmpty()) {
            details += tr("Файли:\n") + sortedRelative(junk.junkFiles).join('\n') + "\n\n";
        }
        if (!junk.emptyFolders.isEmpty()) {
            details += tr("Папки:\n") + sortedRelative(junk.emptyFolders).join('\n');
        }

        QMessageBox box(QMessageBox::Warning, tr("Сміття"),
                        tr("Знайдено файлів Thumbs.db / desktop.ini: %1, пустих папок: %2.\n"
                           "Видалити їх остаточно (без Кошика)?")
                            .arg(junk.junkFiles.size())
                            .arg(junk.emptyFolders.size()),
                        QMessageBox::Yes | QMessageBox::No, this);
        box.setInformativeText(tr("Повний список — у подробицях (кнопка нижче)."));
        box.setDetailedText(details.trimmed());
        box.setDefaultButton(QMessageBox::No);
        if (box.exec() != QMessageBox::Yes) {
            return;
        }

        auto *removal = new QFutureWatcher<Scanner::JunkRemoval>(this);
        runBusy(removal, tr("Видаляю сміття…"));
        connect(removal, &QFutureWatcherBase::finished, this, [this, removal] {
            const Scanner::JunkRemoval done = removal->result();
            statusBar()->showMessage(tr("Видалено файлів: %1, папок: %2").arg(done.removedFiles).arg(done.removedFolders),
                                     10000);
            if (!done.failedFolders.isEmpty()) {
                QMessageBox::warning(this, tr("Сміття"),
                                     tr("Ці папки видалити не вдалося (можливо, зайняті або немає прав):\n\n%1")
                                         .arg(done.failedFolders.join('\n')));
            }
        });
        removal->setFuture(QtConcurrent::run([junk] { return Scanner::removeJunk(junk); }));
    });
    watcher->setFuture(QtConcurrent::run([root] { return Scanner::findJunk(root); }));
}

void MainWindow::setFollowFolderLinks(bool follow)
{
    QMessageBox box(QMessageBox::Warning, tr("Заходити в junction-папки"),
                    follow ? tr("Увімкнути перехід у junction-папки?") : tr("Вимкнути перехід у junction-папки?"),
                    QMessageBox::NoButton, this);
    box.setInformativeText(
        follow ? tr("Рескан і «Додати папку» заходитимуть також у junction-папки й символьні посилання на папки.\n\n"
                    "• Файли, на які вони ведуть, можуть лежати поза кореневою папкою галереї: на іншому диску, "
                    "у мережі, в іншій галереї. Після наступного рескану вони з'являться в галереї.\n"
                    "• Усе, що програма робить із такими файлами (поворот, перейменування, видалення в Кошик), "
                    "змінює оригінали, а не посилання.\n"
                    "• Кожна папка обходиться лише раз, тож посилання, що веде вгору, не зациклить програму.\n"
                    "• «Видалити сміття» в такі папки не заходить ніколи.")
               : tr("Рескан і «Додати папку» більше не заходитимуть у junction-папки й символьні посилання на папки.\n\n"
                    "• Наступний рескан прибере з бази всі файли, знайдені через такі папки, разом з їхніми тегами. "
                    "Колекції, що лишаться без файлів, зникнуть разом із назвами, рейтингами й обкладинками.\n"
                    "• Самі файли на диску не зміняться.\n"
                    "• Якщо потім знову увімкнути, ці файли повернуться як нові, без ручних тегів."));
    QPushButton *yes = box.addButton(follow ? tr("Увімкнути") : tr("Вимкнути"), QMessageBox::AcceptRole);
    QPushButton *no = box.addButton(tr("Скасувати"), QMessageBox::RejectRole);
    box.setDefaultButton(no);
    box.exec();
    if (box.clickedButton() != yes) {
        m_followLinksAction->setChecked(!follow); // setChecked doesn't emit triggered
        return;
    }
    Db::setSetting(SettingsKeys::FollowFolderLinks, follow ? "1" : "0");
    statusBar()->showMessage(tr("Зміниться під час наступного рескану."), 5000);
}

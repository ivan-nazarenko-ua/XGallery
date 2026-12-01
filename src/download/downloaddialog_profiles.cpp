#include "download/downloaddialog.h"
#include "download/downloadnames.h"
#include "ui/tagpickerdialog.h"

#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QRadioButton>
#include <QSaveFile>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTableWidget>
#include <QtConcurrent>

#include <algorithm>

// Profiles: saved like PuTTY sessions, exported and imported as JSON.

namespace {

const char ProfilesFolderKey[] = "download_profiles_folder"; // last folder of profile export/import

} // namespace

DownloadProfile DownloadDialog::profileFromFields() const
{
    DownloadProfile profile;
    profile.name = m_profileNameEdit->text();
    profile.userAgent = m_userAgentEdit->text();
    profile.mode = m_pageModeRadio->isChecked() ? DownloadProfile::Mode::Page : DownloadProfile::Mode::Files;
    profile.tag = DownloadProfile::Tag(m_tagCombo->currentData().toInt());
    profile.source = m_sourceEdit->text();
    profile.classes = m_classesEdit->text();
    profile.attempts = m_attemptsSpin->value();
    for (int row = 0; row < m_attributesTable->rowCount(); ++row) {
        const QTableWidgetItem *name = m_attributesTable->item(row, 0);
        const QTableWidgetItem *value = m_attributesTable->item(row, 1);
        profile.attributes.append({name ? name->text() : QString(), value ? value->text() : QString()});
    }
    profile.normalize();
    return profile;
}

void DownloadDialog::showProfile(const DownloadProfile &profile)
{
    m_profileNameEdit->setText(profile.name);
    m_userAgentEdit->setText(profile.userAgent);
    (profile.mode == DownloadProfile::Mode::Page ? m_pageModeRadio : m_filesModeRadio)->setChecked(true);
    m_tagCombo->setCurrentIndex(qMax(0, m_tagCombo->findData(int(profile.tag))));
    m_sourceEdit->setText(profile.source);
    m_classesEdit->setText(profile.classes);
    m_attemptsSpin->setValue(profile.attempts);
    m_attributesTable->setRowCount(0);
    for (const auto &attribute : profile.attributes) {
        addAttributeRow(attribute.first, attribute.second);
    }
    updateModeUi();
}

void DownloadDialog::addAttributeRow(const QString &name, const QString &value)
{
    const int row = m_attributesTable->rowCount();
    m_attributesTable->insertRow(row);
    m_attributesTable->setItem(row, 0, new QTableWidgetItem(name));
    m_attributesTable->setItem(row, 1, new QTableWidgetItem(value));
}

void DownloadDialog::updateModeUi()
{
    m_filesOptions->setEnabled(!m_pageModeRadio->isChecked());
}

void DownloadDialog::reloadProfiles(const QString &select)
{
    const QString typed = m_profileNameEdit->text();
    m_profileList->clear();
    const QList<DownloadProfile> profiles = Db::downloadProfiles();
    for (const DownloadProfile &profile : profiles) {
        auto *item = new QListWidgetItem(profile.name, m_profileList);
        if (profile.name == select) {
            m_profileList->setCurrentItem(item);
        }
    }
    if (select.isEmpty()) {
        m_profileNameEdit->setText(typed); // clearing the list must not change the typed name
    }
}

QListWidgetItem *DownloadDialog::selectedProfileItem() const
{
    const QList<QListWidgetItem *> selected = m_profileList->selectedItems();
    return selected.isEmpty() ? nullptr : selected.first();
}

void DownloadDialog::loadSelectedProfile()
{
    const QListWidgetItem *item = selectedProfileItem();
    if (!item) {
        QMessageBox::information(this, windowTitle(), tr("Обери профіль у списку."));
        return;
    }
    const QList<DownloadProfile> profiles = Db::downloadProfiles();
    for (const DownloadProfile &profile : profiles) {
        if (profile.name == item->text()) {
            showProfile(profile);
            return;
        }
    }
    reloadProfiles(QString()); // deleted meanwhile
}

void DownloadDialog::saveProfile()
{
    const DownloadProfile profile = profileFromFields();
    if (profile.name.isEmpty()) {
        QMessageBox::information(this, windowTitle(), tr("Впиши назву профілю."));
        m_profileNameEdit->setFocus();
        return;
    }
    const QList<DownloadProfile> profiles = Db::downloadProfiles();
    const bool exists = std::any_of(profiles.cbegin(), profiles.cend(),
                                    [&profile](const DownloadProfile &p) { return p.name == profile.name; });
    if (exists
        && QMessageBox::question(this, windowTitle(), tr("Профіль «%1» уже є. Замінити його?").arg(profile.name))
               != QMessageBox::Yes) {
        return;
    }
    if (!Db::saveDownloadProfile(profile)) {
        QMessageBox::warning(this, windowTitle(), tr("Не вдалося зберегти профіль:\n%1").arg(Db::lastError()));
        return;
    }
    showProfile(profile); // trimmed, attributes without a name gone
    reloadProfiles(profile.name);
}

void DownloadDialog::deleteProfile()
{
    const QListWidgetItem *item = selectedProfileItem();
    if (!item) {
        QMessageBox::information(this, windowTitle(), tr("Обери профіль у списку."));
        return;
    }
    const QString name = item->text();
    if (QMessageBox::question(this, windowTitle(), tr("Видалити профіль «%1»?").arg(name)) != QMessageBox::Yes) {
        return;
    }
    if (!Db::deleteDownloadProfile(name)) {
        QMessageBox::warning(this, windowTitle(), tr("Не вдалося видалити профіль:\n%1").arg(Db::lastError()));
        return;
    }
    reloadProfiles(QString());
}

void DownloadDialog::exportProfiles()
{
    const QList<DownloadProfile> profiles = Db::downloadProfiles();
    if (profiles.isEmpty()) {
        QMessageBox::information(this, windowTitle(), tr("Збережених профілів немає."));
        return;
    }
    const QString folder = Db::setting(ProfilesFolderKey,
                                       QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
    const QString path = QFileDialog::getSaveFileName(this, tr("Експорт профілів"),
                                                      QDir(folder).filePath(QStringLiteral("xgallery-profiles.json")),
                                                      tr("JSON-файли (*.json)"));
    if (path.isEmpty()) {
        return;
    }
    Db::setSetting(ProfilesFolderKey, QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(DownloadProfiles::toFile(profiles)) < 0 || !file.commit()) {
        QMessageBox::warning(this, windowTitle(), tr("Не вдалося записати файл:\n%1").arg(file.errorString()));
        return;
    }
    QMessageBox::information(this, windowTitle(), tr("Експортовано профілів: %1.").arg(profiles.size()));
}

void DownloadDialog::importProfiles()
{
    const QString folder = Db::setting(ProfilesFolderKey,
                                       QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
    const QString path = QFileDialog::getOpenFileName(this, tr("Імпорт профілів"), folder, tr("JSON-файли (*.json)"));
    if (path.isEmpty()) {
        return;
    }
    Db::setSetting(ProfilesFolderKey, QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, windowTitle(), tr("Не вдалося прочитати файл:\n%1").arg(file.errorString()));
        return;
    }
    QList<DownloadProfile> profiles;
    int skipped = 0;
    QString error;
    if (!DownloadProfiles::fromFile(file.readAll(), &profiles, &skipped, &error)) {
        QMessageBox::warning(this, windowTitle(), error);
        return;
    }
    int replaced = 0;
    if (!profiles.isEmpty() && !Db::saveDownloadProfiles(profiles, &replaced)) {
        QMessageBox::warning(this, windowTitle(), tr("Не вдалося зберегти профілі:\n%1").arg(Db::lastError()));
        return;
    }
    reloadProfiles(QString());
    QString message = tr("Імпортовано профілів: %1 (з них замінено наявних: %2).").arg(profiles.size()).arg(replaced);
    if (skipped > 0) {
        message += "\n" + tr("Пропущено пошкоджених записів: %1.").arg(skipped);
    }
    QMessageBox::information(this, windowTitle(), message);
}

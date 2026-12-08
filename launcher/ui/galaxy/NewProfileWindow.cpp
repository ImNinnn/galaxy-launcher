// SPDX-License-Identifier: GPL-3.0-only
/*
 *  Galaxy Launcher - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "NewProfileWindow.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

#include "Application.h"
#include "InstanceImportTask.h"
#include "InstanceList.h"
#include "Version.h"
#include "icons/IconList.h"
#include "meta/Index.h"
#include "meta/VersionList.h"
#include "minecraft/VanillaInstanceCreationTask.h"
#include "settings/SettingsObject.h"
#include "ui/dialogs/IconPickerDialog.h"
#include "ui/dialogs/NewInstanceDialog.h"
#include "ui/widgets/PageContainer.h"
#include "ui/galaxy/GalaxyModal.h"

namespace {

enum Loader { None, Fabric, Quilt, Forge, NeoForge };

struct LoaderInfo {
    const char* name;
    const char* uid;
};

const LoaderInfo Loaders[] = { { QT_TRANSLATE_NOOP("NewProfileWindow", "None"), "" },
                               { "Fabric", "net.fabricmc.fabric-loader" },
                               { "Quilt", "org.quiltmc.quilt-loader" },
                               { "Forge", "net.minecraftforge" },
                               { "NeoForge", "net.neoforged" } };

/** The rows of a version list, newest first. */
QList<int> newestFirst(BaseVersionList* list)
{
    QList<int> rows;
    for (int row = 0; row < list->rowCount(QModelIndex()); row++) {
        rows << row;
    }
    std::stable_sort(rows.begin(), rows.end(), [list](int a, int b) {
        return list->data(list->index(a), BaseVersionList::SortRole).toLongLong() > list->data(list->index(b), BaseVersionList::SortRole).toLongLong();
    });
    return rows;
}

QString defaultInstanceDir()
{
    const auto dir = APPLICATION->settings()->get("InstanceDir").toString();
    const auto canonical = QDir(dir).canonicalPath();
    return canonical.isEmpty() ? dir : canonical;
}

}  // namespace

NewProfileWindow::NewProfileWindow(GalaxyModal* modal, const QString& category, std::function<void(InstanceTask*)> create)
    : QWidget(modal->body()), m_modal(modal), m_create(std::move(create)), m_categoryName(category)
{
    auto* layout = new QHBoxLayout(modal->body());
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_nav = new GalaxyNav(modal->body());
    m_nav->setFixedWidth(232);
    m_nav->addSection(tr("New profile"));
    m_nav->addEntry("create", QIcon::fromTheme("new"), tr("Create"));
    m_nav->addEntry("import", QIcon::fromTheme("viewfolder"), tr("Import"));
    m_nav->addSection(tr("Modpacks"));
    m_nav->addEntry("modrinth", QIcon::fromTheme("modrinth"), tr("Modrinth"));
    m_nav->addEntry("flame", QIcon::fromTheme("flame"), tr("CurseForge"));
    m_nav->addEntry("atl", QIcon::fromTheme("atlauncher"), tr("ATLauncher"));
    m_nav->addEntry("ftb", QIcon::fromTheme("ftb_logo"), tr("FTB"));
    m_nav->addEntry("technic", QIcon::fromTheme("technic"), tr("Technic"));
    m_nav->addSection(tr("More"));
    m_nav->addEntry("import_ftb", QIcon::fromTheme("ftb_logo"), tr("From the FTB app"));
    m_nav->addEntry("legacy_ftb", QIcon::fromTheme("ftb_logo"), tr("FTB Legacy"));
    m_nav->addStretch();
    layout->addWidget(m_nav);

    auto* divider = new QFrame(modal->body());
    divider->setObjectName("galaxyModalRule");
    divider->setFixedWidth(1);
    divider->setStyleSheet(QStringLiteral("max-height: 16777215px;"));
    layout->addWidget(divider);

    m_pages = new QStackedWidget(this);
    m_pages->addWidget(buildCreatePage());
    m_pages->addWidget(buildImportPage());
    auto* holder = new QVBoxLayout(this);
    holder->setContentsMargins(24, 16, 24, 18);
    holder->addWidget(m_pages);
    layout->addWidget(this, 1);

    connect(m_nav, &GalaxyNav::activated, this, [this](const QString& id) { showPage(id); });

    const auto groups = APPLICATION->instances()->getGroups();
    m_category->addItem(tr("No category"), QString());
    for (const auto& group : groups) {
        if (!group.isEmpty()) {
            m_category->addItem(group, group);
        }
    }
    if (const int index = m_category->findData(category); index >= 0) {
        m_category->setCurrentIndex(index);
    }

    showPage("create");
    loadMinecraftVersions();
}

void NewProfileWindow::showPage(const QString& id)
{
    m_nav->setCurrent(id);
    if (id != "create" && id != "import") {
        m_modal->setMaximumCardSize(QSize(1180, 820));  // the browsers need room
        showModpacks(id);
        return;
    }
    m_modal->setMaximumCardSize(QSize(900, 640));
    m_pages->setCurrentIndex(id == "import" ? 1 : 0);
    if (id == "import") {
        m_importSource->setFocus();
    } else {
        m_name->setFocus();
    }
}

void NewProfileWindow::showModpacks(const QString& pageId)
{
    if (!m_modpacks) {
        // Prism's New Instance dialog, as a page of this window: its browsers without their list (the navigation on
        // the left picks them), its name, category and icon fields, and its Create button.
        auto* dialog = new NewInstanceDialog(m_categoryName, QString(), {}, nullptr);
        dialog->setParent(m_pages, Qt::Widget);
        dialog->container()->hidePageList();
        dialog->container()->hideHeader();
        if (auto* buttons = dialog->findChild<QDialogButtonBox*>()) {
            for (auto role : { QDialogButtonBox::Cancel, QDialogButtonBox::Help }) {
                if (auto* button = buttons->button(static_cast<QDialogButtonBox::StandardButton>(role))) {
                    button->hide();  // this window has its own close button
                }
            }
            if (auto* ok = buttons->button(QDialogButtonBox::Ok)) {
                ok->setText(tr("Create profile"));
                ok->setMinimumWidth(130);
            }
        }
        connect(dialog, &QDialog::accepted, this, [this, dialog] {
            APPLICATION->settings()->set("LastUsedGroupForNewInstance", dialog->instGroup());
            APPLICATION->settings()->set("LastUsedInstDirForNewInstance", dialog->instDir());
            if (auto* task = dialog->extractTask()) {
                m_create(task);
            }
            emit finished();
        });
        connect(dialog, &QDialog::rejected, this, &NewProfileWindow::finished);
        m_pages->addWidget(dialog);
        GalaxyModal::markUntitledGroups(dialog);
        dialog->show();
        m_modpacks = dialog;
    }
    m_modpacks->selectPage(pageId);
    m_pages->setCurrentWidget(m_modpacks);
}

QWidget* NewProfileWindow::buildCreatePage()
{
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(14);

    // Icon, name and category.
    auto* identity = new QHBoxLayout;
    identity->setSpacing(16);
    m_iconButton = new QToolButton(page);
    m_iconButton->setObjectName("galaxyProfileIcon");
    m_iconButton->setIconSize(QSize(56, 56));
    m_iconButton->setFixedSize(76, 76);
    m_iconButton->setIcon(APPLICATION->icons()->getIcon(m_iconKey));
    m_iconButton->setToolTip(tr("Choose an icon"));
    m_iconButton->setCursor(Qt::PointingHandCursor);
    connect(m_iconButton, &QToolButton::clicked, this, &NewProfileWindow::chooseIcon);
    identity->addWidget(m_iconButton, 0, Qt::AlignTop);
    auto* fields = new QFormLayout;
    fields->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    fields->setHorizontalSpacing(14);
    fields->setVerticalSpacing(10);
    m_name = new QLineEdit(page);
    m_name->setMaxLength(128);
    connect(m_name, &QLineEdit::textChanged, this, &NewProfileWindow::updateState);
    fields->addRow(tr("Name"), m_name);
    m_category = new QComboBox(page);
    m_category->setEditable(true);
    m_category->setInsertPolicy(QComboBox::NoInsert);
    fields->addRow(tr("Category"), m_category);
    identity->addLayout(fields, 1);
    layout->addLayout(identity);

    // The game: a Minecraft version and a loader.
    auto* game = new QGroupBox(tr("Game"), page);
    auto* gameLayout = new QFormLayout(game);
    gameLayout->setHorizontalSpacing(14);
    gameLayout->setVerticalSpacing(12);
    auto* versionRow = new QHBoxLayout;
    m_minecraft = new QComboBox(game);
    m_minecraft->setObjectName("galaxyNewMinecraft");
    m_minecraft->setMinimumWidth(220);
    m_minecraft->setMaxVisibleItems(16);
    connect(m_minecraft, &QComboBox::currentIndexChanged, this, [this] {
        loaderChanged();
        updateState();
    });
    versionRow->addWidget(m_minecraft, 1);
    versionRow->addSpacing(12);
    m_snapshots = new QCheckBox(tr("Snapshots"), game);
    m_snapshots->setToolTip(tr("Also list snapshots and other test versions"));
    connect(m_snapshots, &QCheckBox::toggled, this, &NewProfileWindow::fillMinecraftVersions);
    versionRow->addWidget(m_snapshots);
    gameLayout->addRow(tr("Minecraft"), versionRow);

    auto* loaderButtons = new QHBoxLayout;
    loaderButtons->setSpacing(6);
    m_loaders = new QButtonGroup(this);
    for (int i = None; i <= NeoForge; i++) {
        auto* button = new QPushButton(tr(Loaders[i].name), game);
        button->setCheckable(true);
        button->setCursor(Qt::PointingHandCursor);
        button->setObjectName("galaxyLoaderChoice");
        m_loaders->addButton(button, i);
        loaderButtons->addWidget(button);
    }
    loaderButtons->addStretch(1);
    m_loaders->button(None)->setChecked(true);
    connect(m_loaders, &QButtonGroup::idToggled, this, [this](int, bool checked) {
        if (checked) {
            loaderChanged();
            updateState();
        }
    });
    gameLayout->addRow(tr("Mod loader"), loaderButtons);

    m_loaderRow = new QWidget(game);
    auto* loaderVersionRow = new QHBoxLayout(m_loaderRow);
    loaderVersionRow->setContentsMargins(0, 0, 0, 0);
    m_loaderVersion = new QComboBox(m_loaderRow);
    m_loaderVersion->setObjectName("galaxyNewLoaderVersion");
    m_loaderVersion->setMinimumWidth(220);
    m_loaderVersion->setMaxVisibleItems(16);
    connect(m_loaderVersion, &QComboBox::currentIndexChanged, this, &NewProfileWindow::updateState);
    loaderVersionRow->addWidget(m_loaderVersion, 1);
    gameLayout->addRow(tr("Loader version"), m_loaderRow);
    gameLayout->labelForField(m_loaderRow)->setVisible(false);
    m_loaderRow->setVisible(false);
    layout->addWidget(game);

    m_status = new QLabel(page);
    m_status->setWordWrap(true);
    m_status->setObjectName("galaxyModalSubtitle");
    layout->addWidget(m_status);
    layout->addStretch(1);

    auto* footer = new QHBoxLayout;
    footer->addStretch(1);
    auto* cancel = new QPushButton(tr("Cancel"), page);
    connect(cancel, &QPushButton::clicked, this, &NewProfileWindow::finished);
    footer->addWidget(cancel);
    m_createButton = new QPushButton(tr("Create profile"), page);
    m_createButton->setObjectName("galaxyNewCreate");
    m_createButton->setDefault(true);
    m_createButton->setMinimumWidth(m_createButton->sizeHint().width() + 24);
    connect(m_createButton, &QPushButton::clicked, this, &NewProfileWindow::createProfile);
    footer->addWidget(m_createButton);
    layout->addLayout(footer);
    connect(m_name, &QLineEdit::returnPressed, this, &NewProfileWindow::createProfile);
    return page;
}

QWidget* NewProfileWindow::buildImportPage()
{
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(14);

    auto* box = new QGroupBox(tr("Import a modpack or a profile"), page);
    auto* boxLayout = new QVBoxLayout(box);
    boxLayout->setSpacing(10);
    auto* hint = new QLabel(tr("A Modrinth pack (.mrpack), a CurseForge modpack, or a profile exported from Galaxy, Prism or MultiMC "
                               "(.zip), from this computer or a link."),
                            box);
    hint->setWordWrap(true);
    hint->setObjectName("galaxyModalSubtitle");
    boxLayout->addWidget(hint);
    auto* sourceRow = new QHBoxLayout;
    m_importSource = new QLineEdit(box);
    m_importSource->setPlaceholderText(tr("File or link"));
    sourceRow->addWidget(m_importSource, 1);
    auto* browse = new QPushButton(tr("Choose a file…"), box);
    connect(browse, &QPushButton::clicked, this, [this] {
        const auto file = QFileDialog::getOpenFileName(this, tr("Choose a modpack"), QString(),
                                                       tr("Modpacks and profiles") + QStringLiteral(" (*.zip *.mrpack)"));
        if (!file.isEmpty()) {
            m_importSource->setText(QDir::toNativeSeparators(file));
        }
    });
    sourceRow->addWidget(browse);
    boxLayout->addLayout(sourceRow);
    auto* nameRow = new QFormLayout;
    m_importName = new QLineEdit(box);
    m_importName->setPlaceholderText(tr("From the modpack"));
    nameRow->addRow(tr("Name"), m_importName);
    boxLayout->addLayout(nameRow);
    layout->addWidget(box);
    layout->addStretch(1);

    auto* footer = new QHBoxLayout;
    footer->addStretch(1);
    auto* cancel = new QPushButton(tr("Cancel"), page);
    connect(cancel, &QPushButton::clicked, this, &NewProfileWindow::finished);
    footer->addWidget(cancel);
    m_importButton = new QPushButton(tr("Import"), page);
    m_importButton->setDefault(true);
    m_importButton->setMinimumWidth(110);
    m_importButton->setEnabled(false);
    connect(m_importSource, &QLineEdit::textChanged, this,
            [this](const QString& text) { m_importButton->setEnabled(!text.trimmed().isEmpty()); });
    connect(m_importButton, &QPushButton::clicked, this, &NewProfileWindow::importProfile);
    connect(m_importSource, &QLineEdit::returnPressed, this, &NewProfileWindow::importProfile);
    footer->addWidget(m_importButton);
    layout->addLayout(footer);
    return page;
}

void NewProfileWindow::loadMinecraftVersions()
{
    auto list = APPLICATION->metadataIndex()->get("net.minecraft");
    m_minecraftList = list.get();
    if (m_minecraftList->isLoaded()) {
        fillMinecraftVersions();
        return;
    }
    m_status->setText(tr("Loading Minecraft versions…"));
    m_minecraftLoad = m_minecraftList->getLoadTask();
    connect(m_minecraftLoad.get(), &Task::finished, this, [this] {
        m_status->clear();
        fillMinecraftVersions();
    });
    connect(m_minecraftLoad.get(), &Task::failed, this,
            [this](const QString& reason) { m_status->setText(tr("Could not load the Minecraft versions: %1").arg(reason)); });
    if (!m_minecraftLoad->isRunning()) {
        m_minecraftLoad->start();
    }
}

void NewProfileWindow::fillMinecraftVersions()
{
    if (!m_minecraftList) {
        return;
    }
    const auto previous = m_minecraft->currentText();
    const QSignalBlocker blocker(m_minecraft);
    m_minecraft->clear();
    const bool snapshots = m_snapshots->isChecked();
    for (const int row : newestFirst(m_minecraftList)) {
        const auto index = m_minecraftList->index(row);
        const auto type = m_minecraftList->data(index, BaseVersionList::TypeRole).toString();
        if (type != "release" && !(snapshots && (type == "snapshot" || type == "experiment"))) {
            continue;
        }
        m_minecraft->addItem(m_minecraftList->data(index, BaseVersionList::VersionRole).toString(),
                             m_minecraftList->data(index, BaseVersionList::VersionPointerRole));
    }
    const int keep = m_minecraft->findText(previous);
    m_minecraft->setCurrentIndex(keep >= 0 ? keep : 0);  // the newest release by default
    loaderChanged();
    updateState();
}

QString NewProfileWindow::loaderUid() const
{
    return QString::fromLatin1(Loaders[std::max(0, m_loaders->checkedId())].uid);
}

void NewProfileWindow::loaderChanged()
{
    const bool loader = m_loaders->checkedId() > None;
    m_loaderRow->setVisible(loader);
    if (auto* label = qobject_cast<QFormLayout*>(m_loaderRow->parentWidget()->layout())->labelForField(m_loaderRow)) {
        label->setVisible(loader);
    }
    m_loaderVersion->clear();
    m_loaderList = nullptr;
    if (!loader || m_minecraft->currentIndex() < 0) {
        m_status->clear();
        return;
    }
    auto list = APPLICATION->metadataIndex()->get(loaderUid());
    m_loaderList = list.get();
    if (m_loaderList->isLoaded()) {
        fillLoaderVersions();
        return;
    }
    m_status->setText(tr("Loading %1 versions…").arg(m_loaders->checkedButton()->text()));
    m_loaderLoad = m_loaderList->getLoadTask();
    auto* expected = m_loaderList;
    connect(m_loaderLoad.get(), &Task::finished, this, [this, expected] {
        if (m_loaderList == expected) {
            fillLoaderVersions();
        }
    });
    if (!m_loaderLoad->isRunning()) {
        m_loaderLoad->start();
    }
}

void NewProfileWindow::fillLoaderVersions()
{
    const QSignalBlocker blocker(m_loaderVersion);
    m_loaderVersion->clear();
    const auto minecraft = m_minecraft->currentText();
    const int loader = m_loaders->checkedId();
    const bool anyMinecraft = loader == Fabric || loader == Quilt;  // their loader versions work with every game version
    if (anyMinecraft && Version(minecraft) < Version("1.14")) {
        m_status->setText(tr("%1 does not support Minecraft %2.").arg(m_loaders->checkedButton()->text(), minecraft));
        updateState();
        return;
    }
    int recommended = -1;
    for (const int row : newestFirst(m_loaderList)) {
        const auto index = m_loaderList->index(row);
        if (!anyMinecraft && m_loaderList->data(index, BaseVersionList::ParentVersionRole).toString() != minecraft) {
            continue;
        }
        auto text = m_loaderList->data(index, BaseVersionList::VersionRole).toString();
        const bool isRecommended = m_loaderList->data(index, BaseVersionList::RecommendedRole).toBool();
        if (isRecommended && recommended < 0) {
            recommended = m_loaderVersion->count();
            text = tr("%1 (recommended)").arg(text);
        }
        m_loaderVersion->addItem(text, m_loaderList->data(index, BaseVersionList::VersionPointerRole));
    }
    m_loaderVersion->setCurrentIndex(recommended >= 0 ? recommended : 0);
    m_status->setText(m_loaderVersion->count() == 0
                          ? tr("%1 has no version for Minecraft %2 yet.").arg(m_loaders->checkedButton()->text(), minecraft)
                          : QString());
    updateState();
}

QString NewProfileWindow::suggestedName() const
{
    const auto minecraft = m_minecraft->currentText();
    if (minecraft.isEmpty()) {
        return QString();
    }
    const int loader = m_loaders->checkedId();
    return loader > None ? QStringLiteral("%1 %2").arg(m_loaders->checkedButton()->text(), minecraft) : tr("Minecraft %1").arg(minecraft);
}

void NewProfileWindow::updateState()
{
    m_name->setPlaceholderText(suggestedName());
    const bool hasMinecraft = m_minecraft->currentIndex() >= 0;
    const bool hasLoader = m_loaders->checkedId() <= None || m_loaderVersion->currentIndex() >= 0;
    m_createButton->setEnabled(hasMinecraft && hasLoader);
}

void NewProfileWindow::chooseIcon()
{
    IconPickerDialog dialog(this);
    GalaxyModal::host(&dialog);
    if (dialog.execWithSelection(m_iconKey)) {
        m_iconKey = dialog.selectedIconKey;
        m_iconButton->setIcon(APPLICATION->icons()->getIcon(m_iconKey));
    }
}

void NewProfileWindow::createProfile()
{
    if (!m_createButton->isEnabled()) {
        return;
    }
    const auto version = m_minecraft->currentData().value<BaseVersion::Ptr>();
    if (!version) {
        return;
    }
    InstanceTask* task = nullptr;
    if (m_loaders->checkedId() > None) {
        const auto loaderVersion = m_loaderVersion->currentData().value<BaseVersion::Ptr>();
        if (!loaderVersion) {
            return;
        }
        task = new VanillaCreationTask(version, loaderUid(), loaderVersion);
    } else {
        task = new VanillaCreationTask(version);
    }
    const auto name = m_name->text().trimmed().isEmpty() ? suggestedName() : m_name->text().trimmed();
    const auto category = m_category->currentText() == m_category->itemText(0) ? QString() : m_category->currentText().trimmed();
    task->setName(name);
    task->setGroup(category);
    task->setIcon(m_iconKey);
    task->setTargetDir(defaultInstanceDir());
    APPLICATION->settings()->set("LastUsedGroupForNewInstance", category);
    emit finished();
    m_create(task);
}

void NewProfileWindow::importProfile()
{
    const auto source = m_importSource->text().trimmed();
    if (source.isEmpty()) {
        return;
    }
    QUrl url = QUrl::fromUserInput(source);
    if (QFileInfo::exists(source)) {
        url = QUrl::fromLocalFile(QFileInfo(source).absoluteFilePath());
    }
    auto* task = new InstanceImportTask(url, false, window());
    const auto fileName = QFileInfo(url.path()).completeBaseName();
    const auto name = m_importName->text().trimmed().isEmpty() ? fileName : m_importName->text().trimmed();
    task->setName(name);
    task->setOriginalName(fileName, QString());
    task->setGroup(m_category->currentText() == m_category->itemText(0) ? QString() : m_category->currentText().trimmed());
    task->setIcon(QStringLiteral("default"));
    task->setTargetDir(defaultInstanceDir());
    emit finished();
    m_create(task);
}

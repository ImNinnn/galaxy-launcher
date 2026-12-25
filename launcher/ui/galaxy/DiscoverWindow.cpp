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

#include "DiscoverWindow.h"

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QSplitter>
#include <QToolButton>
#include <QFrame>
#include <QVBoxLayout>

#include "Application.h"
#include "GalaxySettings.h"
#include "InstanceList.h"
#include "SunColor.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/mod/DataPackFolderModel.h"
#include "minecraft/mod/ModFolderModel.h"
#include "minecraft/mod/ResourcePackFolderModel.h"
#include "minecraft/mod/ShaderPackFolderModel.h"
#include "settings/SettingsObject.h"
#include "ui/dialogs/InstallLoaderDialog.h"
#include "ui/dialogs/ResourceDownloadDialog.h"
#include "ui/pages/BasePage.h"
#include "ui/widgets/PageContainer.h"
#include "ui/galaxy/GalaxyModal.h"
#include <QButtonGroup>
#include "ui/pages/modplatform/ResourcePage.h"
#include "ui/themes/GalaxyTheme.h"
#include "GalaxyLook.h"

using Category = ProjectActions::Category;

QPointer<DiscoverWindow> DiscoverWindow::s_window;
QPointer<GalaxyModal> DiscoverWindow::s_modal;

namespace {

QIcon sunIcon(const QColor& color)
{
    QPixmap pixmap(16, 16);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(color);
    p.drawEllipse(QRectF(2, 2, 12, 12));
    return QIcon(pixmap);
}

QString categoryNoun(Category category)
{
    switch (category) {
        case Category::Mods:
            return DiscoverWindow::tr("mods");
        case Category::ResourcePacks:
            return DiscoverWindow::tr("resource packs");
        case Category::ShaderPacks:
            return DiscoverWindow::tr("shader packs");
        case Category::DataPacks:
            return DiscoverWindow::tr("data packs");
    }
    return {};
}

QString categoryTitle(Category category)
{
    switch (category) {
        case Category::Mods:
            return DiscoverWindow::tr("Mods");
        case Category::ResourcePacks:
            return DiscoverWindow::tr("Resource packs");
        case Category::ShaderPacks:
            return DiscoverWindow::tr("Shader packs");
        case Category::DataPacks:
            return DiscoverWindow::tr("Data packs");
    }
    return {};
}

}  // namespace

bool DiscoverWindow::isOpenBeside()
{
    return s_window && s_window->m_embedded && s_window->isVisible();
}

bool DiscoverWindow::closeBeside()
{
    return !isOpenBeside() || s_window->close();  // close() asks first when a selection is not installed yet
}

void DiscoverWindow::showFor(QWidget* parent, MinecraftInstance* instance, Category category, const QString& search)
{
    // Over the main window like settings, unless a real dialog is open (then as a window, as before).
    auto* mainWindow = GalaxyModal::mainWindow();
    const bool embed = mainWindow && mainWindow->isVisible() && !QApplication::activeModalWidget();
    if (s_window && !s_window->isVisible() && (s_window->m_embedded != embed || (s_modal && s_modal->lookOutdated()))) {
        // The kept window is over the main window, but this time it has to be a window of its own (or the reverse),
        // or it was kept through a change of look: a new one is quicker than restyling it.
        s_modal = nullptr;
        delete s_window.data();  // its modal goes with it
    }
    static const bool dropOnThemeChange = [] {
        QObject::connect(GalaxyLook::notifier(), &GalaxyLook::Notifier::aboutToChangeTheme, qApp, [] {
            if (s_window && s_window->m_embedded && !s_window->isVisible()) {
                s_modal = nullptr;
                delete s_window.data();  // a new theme restyles every widget, hidden ones too: a new window later is quicker
            }
        });
        return true;
    }();
    Q_UNUSED(dropOnThemeChange)
    if (!s_window) {
        if (embed) {
            auto* modal = new GalaxyModal(mainWindow, tr("Discover"), GalaxyModal::mainWindowTopInset());
            modal->setMaximumCardSize(QSize(1240, 860));
            auto* layout = new QVBoxLayout(modal->body());
            layout->setContentsMargins(0, 0, 0, 0);
            s_window = new DiscoverWindow(modal->body(), true);
            layout->addWidget(s_window);
            s_modal = modal;
            connect(modal, &GalaxyModal::closeRequested, s_window, &QWidget::close);
            connect(s_window, &QObject::destroyed, modal, &GalaxyModal::dismiss);
            modal->open();
        } else {
            s_window = new DiscoverWindow(parent ? parent->window() : nullptr, false);
        }
    } else if (s_modal && !s_modal->isVisible()) {
        s_modal->setTopInset(GalaxyModal::mainWindowTopInset());
        s_modal->open();
    } else if (s_modal) {
        s_modal->raise();
    }
    s_window->setTarget(instance, category, search);
    s_window->show();
    if (!s_window->m_embedded) {
        s_window->raise();
        s_window->activateWindow();
    }
}

DiscoverWindow::DiscoverWindow(QWidget* parent, bool embedded) : QDialog(parent, embedded ? Qt::Widget : Qt::Window), m_embedded(embedded)
{
    setObjectName("galaxyDiscoverWindow");
    // Over the main window it is kept (hidden) after closing, with its search, so it opens again instantly.
    setAttribute(Qt::WA_DeleteOnClose, !embedded);
    setWindowTitle(tr("Discover"));
    setWindowIcon(QIcon::fromTheme("new"));
    setModal(false);
    if (m_embedded) {
        setWindowFlags(Qt::Widget);  // QDialog's constructor makes it a dialog window otherwise
    } else {
        // A window of its own: the same look as the windows over the main window.
        setAttribute(Qt::WA_StyledBackground, true);
        GalaxyLook::onChange(this, [this] {
            setStyleSheet(GalaxyModal::styleSheet("#galaxyDiscoverWindow") +
                          QStringLiteral("#galaxyDiscoverWindow { background-color: %1; border: none; border-radius: 0px; }").arg(GalaxyLook::orbit() ? "#1C1C20" : "#130F2A"));
        });
        setMinimumSize(980, 620);
        resize(1180, 780);
        if (const auto geometry = APPLICATION->settings()->get(GalaxySettings::DiscoverGeometry).toString(); !geometry.isEmpty()) {
            restoreGeometry(QByteArray::fromBase64(geometry.toUtf8()));
        }
    }

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    // Left: what kind of content to look for, like the settings' sections. Order matches ProjectActions::Category.
    m_nav = new GalaxyNav(this);
    m_nav->setFixedWidth(220);
    m_nav->addSection(tr("Content"));
    for (int i = 0; i < 4; i++) {
        m_nav->addEntry(QString::number(i), QIcon(), categoryTitle(static_cast<Category>(i)));
    }
    m_nav->addStretch();
    auto* hint = new QLabel(tr("Nothing is installed until you review and confirm it."));
    hint->setObjectName("galaxyNavFooter");
    hint->setWordWrap(true);
    m_nav->addFooter(hint);
    layout->addWidget(m_nav);
    auto* divider = new QFrame(this);
    divider->setObjectName("galaxyModalRule");
    divider->setFixedWidth(1);
    divider->setStyleSheet(QStringLiteral("max-height: 16777215px;"));
    layout->addWidget(divider);

    auto* column = new QWidget(this);
    auto* columnLayout = new QVBoxLayout(column);
    columnLayout->setContentsMargins(18, 12, 16, 10);
    columnLayout->setSpacing(8);
    layout->addWidget(column, 1);

    // Top: the sources, then where things get installed.
    auto* topRow = new QHBoxLayout;
    topRow->setSpacing(6);
    m_sourceRow = new QWidget(column);
    m_sources = new QHBoxLayout(m_sourceRow);
    m_sources->setContentsMargins(0, 0, 0, 0);
    m_sources->setSpacing(6);
    topRow->addWidget(m_sourceRow);
    topRow->addStretch(1);
    auto* into = new QLabel(tr("Install into"), column);
    into->setObjectName("galaxyModalSubtitle");
    m_profile = new QComboBox(column);
    m_profile->setMinimumWidth(220);
    m_profile->setAccessibleName(tr("Profile to install into"));
    topRow->addWidget(into);
    topRow->addWidget(m_profile);
    columnLayout->addLayout(topRow);

    m_host = new QWidget(column);
    m_hostLayout = new QVBoxLayout(m_host);
    m_hostLayout->setContentsMargins(0, 0, 0, 0);
    columnLayout->addWidget(m_host, 1);

    m_status = new QLabel(column);
    m_status->setObjectName("galaxyModalSubtitle");
    m_status->setWordWrap(true);
    columnLayout->addWidget(m_status);

    GalaxyLook::onChange(m_nav, [this] {
        const char* icons[] = { "loadermods", "resourcepacks", "shaderpacks", "datapacks" };
        const char* pixel[] = { "bundle", "image", "star", "grid" };
        // The entries are the navigation's tool buttons, in order.
        const auto entries = m_nav->findChildren<QToolButton*>("galaxyNavEntry");
        for (int i = 0; i < entries.size() && i < 4; i++) {
            entries[i]->setIcon(GalaxyLook::icon(QIcon::fromTheme(icons[i]), pixel[i]));
        }
    });

    reloadProfiles();

    connect(m_nav, &GalaxyNav::activated, this, [this](const QString& id) {
        if (m_switching) {
            return;
        }
        const auto category = static_cast<Category>(id.toInt());
        if (category == m_category && m_current) {
            return;
        }
        if (!confirmDiscard()) {
            m_nav->setCurrent(QString::number(static_cast<int>(m_category)));
            return;
        }
        m_category = category;
        rebuild();
    });
    connect(m_profile, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (m_switching) {
            return;
        }
        auto* instance = APPLICATION->instances()->getInstanceById(m_profile->itemData(index).toString());
        if (instance == m_instance) {
            return;
        }
        if (!confirmDiscard()) {
            m_switching = true;
            m_profile->setCurrentIndex(m_profile->findData(m_instance ? m_instance->id() : QString()));
            m_switching = false;
            return;
        }
        m_instance = instance;
        rebuild();
    });
    auto* instances = APPLICATION->instances();
    connect(instances, &QAbstractItemModel::rowsInserted, this, &DiscoverWindow::reloadProfiles);
    connect(instances, &QAbstractItemModel::dataChanged, this, &DiscoverWindow::reloadProfiles);
    connect(instances, &QAbstractItemModel::rowsAboutToBeRemoved, this, [this, instances](const QModelIndex&, int first, int last) {
        for (int row = first; row <= last; row++) {
            if (instances->at(row) == m_instance) {
                // The profile is going away: drop the browser before its models are destroyed.
                m_instance = nullptr;
                rebuild();
            }
        }
    });
    connect(instances, &QAbstractItemModel::rowsRemoved, this, &DiscoverWindow::reloadProfiles);
}

void DiscoverWindow::updateTitle()
{
    setWindowTitle(m_instance ? tr("Discover %1 for %2").arg(categoryNoun(m_category), m_instance->name()) : tr("Discover"));
    if (m_embedded && s_modal) {
        s_modal->setSubtitle(m_instance ? tr("%1 for %2").arg(categoryTitle(m_category), m_instance->name()) : QString());
    }
}

void DiscoverWindow::reloadProfiles()
{
    auto* list = APPLICATION->instances();
    QList<MinecraftInstance*> instances;
    for (int i = 0; i < list->count(); i++) {
        instances.append(list->at(i));
    }
    std::sort(instances.begin(), instances.end(),
              [](MinecraftInstance* a, MinecraftInstance* b) { return QString::localeAwareCompare(a->name(), b->name()) < 0; });
    m_switching = true;
    m_profile->clear();
    for (auto* instance : instances) {
        m_profile->addItem(sunIcon(SunColor::get(instance)), instance->name(), instance->id());
    }
    m_profile->setCurrentIndex(m_instance ? m_profile->findData(m_instance->id()) : -1);
    m_switching = false;
}

void DiscoverWindow::setTarget(MinecraftInstance* instance, Category category, const QString& search)
{
    const bool same = instance == m_instance && category == m_category && m_current && !m_stale;
    if (same && search.isEmpty()) {
        return;
    }
    if (!confirmDiscard()) {
        return;
    }
    m_instance = instance;
    m_category = category;
    m_switching = true;
    m_nav->setCurrent(QString::number(static_cast<int>(category)));
    m_profile->setCurrentIndex(instance ? m_profile->findData(instance->id()) : -1);
    m_switching = false;
    rebuild(search);
}

bool DiscoverWindow::confirmDiscard()
{
    if (!m_dialog || m_dialog->getTasks().isEmpty()) {
        return true;
    }
    const auto reply = QMessageBox::question(this, tr("Discard selection?"),
                                             tr("You selected %n project(s) that are not installed yet. Discard the selection?", "",
                                                static_cast<int>(m_dialog->getTasks().size())),
                                             QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel);
    return reply == QMessageBox::Discard;
}

void DiscoverWindow::showPlaceholder(const QString& text, const QString& buttonText, const std::function<void()>& action)
{
    auto* placeholder = new QWidget(m_host);
    auto* layout = new QVBoxLayout(placeholder);
    layout->addStretch();
    auto* label = new QLabel(text, placeholder);
    label->setWordWrap(true);
    label->setAlignment(Qt::AlignCenter);
    label->setMaximumWidth(560);
    layout->addWidget(label, 0, Qt::AlignHCenter);
    if (!buttonText.isEmpty()) {
        auto* button = new QPushButton(buttonText, placeholder);
        button->setObjectName("galaxyPrimaryButton");
        button->setStyleSheet(GalaxyTheme::chromeStyleSheet());
        connect(button, &QPushButton::clicked, this, action);
        layout->addSpacing(10);
        layout->addWidget(button, 0, Qt::AlignHCenter);
    }
    layout->addStretch();
    m_current = placeholder;
    m_hostLayout->addWidget(placeholder);
}

void DiscoverWindow::rebuild(const QString& search)
{
    m_stale = false;
    if (m_current) {
        m_current->hide();
        m_hostLayout->removeWidget(m_current);
        m_current->deleteLater();
        m_current = nullptr;
    }
    m_dialog = nullptr;
    // The sources belong to the browser being replaced.
    while (auto* item = m_sources->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    m_nav->setCurrent(QString::number(static_cast<int>(m_category)));
    updateTitle();

    auto* instance = m_instance.data();
    if (!instance) {
        m_status->clear();
        showPlaceholder(APPLICATION->instances()->count() > 0 ? tr("Choose a profile to install into.")
                                                              : tr("Create a profile first: content is always installed into a profile."),
                        QString(), {});
        return;
    }
    using Dialog = ResourceDownload::ResourceDownloadDialog;
    Dialog* dialog = nullptr;
    ResourceFolderModel* model = nullptr;
    switch (m_category) {
        case Category::Mods: {
            if (!instance->getPackProfile()->getModLoaders().has_value()) {
                m_status->clear();
                showPlaceholder(tr("\"%1\" has no mod loader, so it cannot run mods yet.\n\n"
                                   "Install Fabric, Quilt, Forge or NeoForge first. Resource packs, shader packs and data packs work "
                                   "without one.")
                                    .arg(instance->name()),
                                tr("Install a mod loader…"), [this, instance] {
                                    InstallLoaderDialog dialog(instance->getPackProfile(), QString(), this);
                                    GalaxyModal::host(&dialog);
                                    dialog.exec();
                                    rebuild();
                                });
                return;
            }
            model = instance->loaderModList();
            dialog = Dialog::createMod(m_host, model, instance);
            break;
        }
        case Category::ResourcePacks:
            model = instance->resourcePackList();
            dialog = Dialog::createResourcePack(m_host, model, instance);
            break;
        case Category::ShaderPacks:
            model = instance->shaderPackList();
            dialog = Dialog::createShaderPack(m_host, model, instance);
            break;
        case Category::DataPacks:
            model = instance->dataPackList();
            if (!model) {
                m_status->clear();
                showPlaceholder(tr("Minecraft keeps data packs per world, which you manage from a world's folder.\n\n"
                                   "Prism can also keep one data pack folder for the whole profile, loaded into every world by mods "
                                   "such as Global Packs, Paxi or Open Loader. It is turned off for \"%1\".")
                                    .arg(instance->name()),
                                tr("Use a profile-wide data pack folder"), [this, instance] {
                                    instance->settings()->set("GlobalDataPacksEnabled", true);
                                    rebuild();
                                });
                return;
            }
            dialog = Dialog::createDataPack(m_host, model, instance);
            break;
    }
    if (!dialog) {
        return;
    }

    // Embed Prism's browser as a page of this window.
    dialog->setWindowFlags(Qt::Widget);
    dialog->setWindowModality(Qt::NonModal);
    if (auto* buttons = dialog->findChild<QDialogButtonBox*>()) {
        if (auto* cancel = buttons->button(QDialogButtonBox::Cancel)) {
            cancel->hide();  // the window has its own close button
        }
        if (auto* help = buttons->button(QDialogButtonBox::Help)) {
            help->hide();
        }
    }
    if (dialog->getPages().isEmpty()) {
        dialog->deleteLater();
        showPlaceholder(tr("No source offers %1 for this profile's Minecraft version and loader.").arg(categoryNoun(m_category)),
                        QString(), {});
        return;
    }
    for (auto* page : dialog->getPages()) {
        if (auto* resourcePage = dynamic_cast<ResourceDownload::ResourcePage*>(page); resourcePage && !search.isEmpty()) {
            resourcePage->setSearchTerm(search);
            QMetaObject::invokeMethod(resourcePage, "triggerSearch", Qt::QueuedConnection);
        }
    }
    dialog->installEventFilter(this);
    m_dialog = dialog;

    // Galaxy: the sources are buttons in the top row (before "Install into") instead of a list on the left.
    auto* page = new QWidget(m_host);
    page->setObjectName("galaxyDiscoverBody");
    auto* pageLayout = new QVBoxLayout(page);
    pageLayout->setContentsMargins(0, 0, 0, 0);
    pageLayout->setSpacing(6);
    auto* sourceLabel = new QLabel(tr("Source"), m_sourceRow);
    sourceLabel->setObjectName("galaxyModalSubtitle");
    m_sources->addWidget(sourceLabel);
    auto* sourceGroup = new QButtonGroup(page);
    auto* container = dialog->container();
    for (auto* resourcePage : dialog->getPages()) {
        auto* pill = new QPushButton(resourcePage->icon(), resourcePage->displayName(), m_sourceRow);
        pill->setObjectName("galaxySourcePill");
        pill->setCheckable(true);
        pill->setCursor(Qt::PointingHandCursor);
        pill->setProperty("pageId", resourcePage->id());
        sourceGroup->addButton(pill);
        m_sources->addWidget(pill);
        connect(pill, &QPushButton::clicked, container, [container, id = resourcePage->id()] { container->selectPage(id); });
        if (container->selectedPage() == resourcePage) {
            pill->setChecked(true);
        }
    }
    connect(container, &PageContainer::selectedPageChanged, page, [sourceGroup](BasePage*, BasePage* selected) {
        for (auto* button : sourceGroup->buttons()) {
            button->setChecked(selected && button->property("pageId").toString() == selected->id());
        }
    });
    container->hidePageList();
    container->hideHeader();
    // The results get more room than the description beside them.
    for (auto* splitter : dialog->findChildren<QSplitter*>()) {
        if (splitter->count() == 2 && splitter->orientation() == Qt::Horizontal) {
            splitter->setStretchFactor(0, 3);
            splitter->setStretchFactor(1, 2);
            splitter->setSizes({ 600, 400 });
        }
    }
    pageLayout->addWidget(dialog, 1);
    GalaxyModal::markUntitledGroups(page);

    m_current = page;
    m_hostLayout->addWidget(page);
    dialog->show();

    m_status->setText(tr("Search, select projects (and versions), then Install: you review everything before it is installed. "
                         "The filter button next to the search field narrows by version, loader and category."));

    QPointer<ResourceFolderModel> guardedModel(model);
    connect(dialog, &QDialog::finished, this, [this, dialog, guardedModel](int result) {
        if (result != 0) {
            const auto count = dialog->getTasks().size();
            ProjectActions::runDownloads(this, dialog, guardedModel);
            m_status->setText(tr("Installing %n project(s) into %1 (see the notification). Search for more, or close this window.", "",
                                 static_cast<int>(count))
                                  .arg(m_instance ? m_instance->name() : QString()));
            const auto status = m_status->text();
            QMetaObject::invokeMethod(this, [this, status] {
                rebuild();
                m_status->setText(status);
            }, Qt::QueuedConnection);
        } else {
            QMetaObject::invokeMethod(this, [this] { rebuild(); }, Qt::QueuedConnection);
        }
    });
}

bool DiscoverWindow::eventFilter(QObject* watched, QEvent* event)
{
    // Escape inside the embedded browser closes this window (after the discard check) instead of resetting it.
    if (watched == m_dialog && event->type() == QEvent::KeyPress && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
        close();
        return true;
    }
    return QDialog::eventFilter(watched, event);
}

void DiscoverWindow::reject()
{
    close();  // goes through closeEvent: discard check and geometry
}

void DiscoverWindow::closeEvent(QCloseEvent* event)
{
    if (!confirmDiscard()) {
        event->ignore();
        return;
    }
    if (m_dialog && !m_dialog->getTasks().isEmpty()) {
        m_stale = true;  // the selection was discarded: the kept window starts over when it opens again
    }
    if (m_embedded && s_modal) {
        s_modal->conceal();
    }
    if (!m_embedded) {
        APPLICATION->settings()->set(GalaxySettings::DiscoverGeometry, QString::fromUtf8(saveGeometry().toBase64()));
    }
    // Not QDialog::closeEvent(): it calls reject(), which calls close() again; that nested close fails while this one
    // is in progress, so QDialog would ignore the event and the window could never be closed.
    event->accept();
}

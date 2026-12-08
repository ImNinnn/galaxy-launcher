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

#include "ProfileContentsPanel.h"

#include <QButtonGroup>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "Application.h"
#include "InstanceList.h"
#include "minecraft/MinecraftInstance.h"
#include "ui/pages/BasePageProvider.h"
#include "ui/pages/instance/DataPackPage.h"
#include "ui/pages/instance/ModFolderPage.h"
#include "ui/pages/instance/ResourcePackPage.h"
#include "ui/pages/instance/ShaderPackPage.h"
#include "ui/pages/instance/TexturePackPage.h"
#include "ui/widgets/PageContainer.h"
#include "icons/IconList.h"
#include "ui/galaxy/GalaxyLook.h"
#include "ui/galaxy/GalaxyModal.h"
#include "ui/galaxy/SystemContent.h"

#include <QTimer>

#include "UpdateChecker.h"

namespace {

class ContentPageProvider : public BasePageProvider {
   public:
    explicit ContentPageProvider(MinecraftInstance* instance) : m_instance(instance) {}

    QList<BasePage*> getPages() override
    {
        QList<BasePage*> pages;
        auto* mods = new ModFolderPage(m_instance, m_instance->loaderModList());
        mods->setFilter("%1 (*.zip *.jar *.litemod *.nilmod)");
        pages.append(mods);
        pages.append(new ResourcePackPage(m_instance, m_instance->resourcePackList()));
        pages.append(new ShaderPackPage(m_instance, m_instance->shaderPackList()));
        pages.append(new GlobalDataPackPage(m_instance));
        pages.append(new TexturePackPage(m_instance, m_instance->texturePackList()));
        return pages;
    }

    QString dialogTitle() override { return QObject::tr("Installed content"); }

   private:
    MinecraftInstance* m_instance;
};

}  // namespace

ProfileContentsPanel::ProfileContentsPanel(QWidget* parent) : QWidget(parent)
{
    setObjectName("galaxyContentsPanel");
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(12, 12, 12, 12);

    // One card, like the windows over the main window: the profile on top, its pages as pills, then the page.
    m_card = new QFrame(this);
    m_card->setObjectName("galaxyContentsCard");
    m_card->setAttribute(Qt::WA_StyledBackground, true);
    GalaxyLook::onChange(m_card, [this] { m_card->setStyleSheet(GalaxyModal::styleSheet("#galaxyContentsCard")); });
    outer->addWidget(m_card);
    m_layout = new QVBoxLayout(m_card);
    m_layout->setContentsMargins(20, 16, 16, 12);
    m_layout->setSpacing(10);

    auto* header = new QHBoxLayout;
    header->setSpacing(12);
    m_icon = new QLabel(m_card);
    m_icon->setFixedSize(40, 40);
    header->addWidget(m_icon);
    auto* titles = new QVBoxLayout;
    titles->setSpacing(0);
    m_title = new QLabel(m_card);
    m_title->setObjectName("galaxyModalTitle");
    titles->addWidget(m_title);
    m_subtitle = new QLabel(m_card);
    m_subtitle->setObjectName("galaxyModalSubtitle");
    titles->addWidget(m_subtitle);
    header->addLayout(titles, 1);
    m_layout->addLayout(header);

    m_pillRow = new QWidget(m_card);
    m_pills = new QHBoxLayout(m_pillRow);
    m_pills->setContentsMargins(0, 0, 0, 0);
    m_pills->setSpacing(6);
    m_pillGroup = new QButtonGroup(this);
    m_layout->addWidget(m_pillRow);

    m_placeholder = new QLabel(tr("Select a profile to see its installed mods, packs and shaders."), m_card);
    m_placeholder->setObjectName("galaxyModalSubtitle");
    m_placeholder->setAlignment(Qt::AlignCenter);
    m_placeholder->setWordWrap(true);
    m_layout->addWidget(m_placeholder, 1);
    setInstance(nullptr);

    // The pages hold pointers into the instance and its models: let go before Prism destroys a removed profile.
    auto* instances = APPLICATION->instances();
    connect(instances, &QAbstractItemModel::rowsAboutToBeRemoved, this, [this, instances](const QModelIndex&, int first, int last) {
        for (int row = first; row <= last; row++) {
            if (m_instance && instances->at(row) == m_instance) {
                setInstance(nullptr);
                return;
            }
        }
    });
    connect(instances, &QAbstractItemModel::modelAboutToBeReset, this, [this] { setInstance(nullptr); });
}

ProfileContentsPanel::~ProfileContentsPanel()
{
    release();
}

void ProfileContentsPanel::release()
{
    if (m_container) {
        m_container->prepareToClose();
        // Hide and detach now; the pages are deleted once control returns to the event loop.
        m_container->hide();
        m_layout->removeWidget(m_container);
        m_container->deleteLater();
        m_container = nullptr;
    }
    m_provider.reset();
    m_instance = nullptr;
}

void ProfileContentsPanel::setInstance(MinecraftInstance* instance)
{
    if (instance && instance == m_instance && m_container) {
        return;
    }
    release();
    m_instance = instance;
    m_placeholder->setVisible(!instance);
    while (auto* item = m_pills->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    m_pillRow->setVisible(instance != nullptr);
    m_title->setText(instance ? instance->name() : tr("Installed content"));
    m_icon->setVisible(instance != nullptr);
    m_subtitle->setVisible(instance != nullptr);
    if (!instance) {
        return;
    }
    m_icon->setPixmap(APPLICATION->icons()->getIcon(instance->iconKey()).pixmap(QSize(40, 40), devicePixelRatioF()));
    const auto loaders = SystemContent::loaderSummary(instance);
    const auto version = SystemContent::minecraftVersion(instance);
    m_subtitle->setText(loaders.isEmpty() ? version : QStringLiteral("%1 · %2").arg(version, loaders));

    m_provider = std::make_unique<ContentPageProvider>(instance);
    m_container = new PageContainer(m_provider.get(), "mods", m_card);
    m_container->hidePageList();
    m_container->hideHeader();
    GalaxyModal::markUntitledGroups(m_container);
    for (auto* page : m_container->getPages()) {
        if (!page->shouldDisplay()) {
            continue;
        }
        auto* pill = new QPushButton(page->icon(), page->displayName(), m_pillRow);
        pill->setObjectName("galaxySourcePill");
        pill->setCheckable(true);
        pill->setCursor(Qt::PointingHandCursor);
        pill->setChecked(m_container->selectedPage() == page);
        m_pillGroup->addButton(pill);
        m_pills->addWidget(pill);
        connect(pill, &QPushButton::clicked, m_container, [container = m_container, id = page->id()] { container->selectPage(id); });
    }
    m_pills->addStretch(1);
    connect(m_container, &PageContainer::selectedPageChanged, m_pillRow, [this](BasePage*, BasePage* selected) {
        const auto pills = m_pillRow->findChildren<QPushButton*>();
        for (auto* pill : pills) {
            pill->setChecked(selected && pill->text() == selected->displayName());
        }
    });
    QTimer::singleShot(1500, this, [instance = QPointer<MinecraftInstance>(instance)] { UpdateChecker::instance()->check(instance); });
    m_layout->addWidget(m_container, 1);
}

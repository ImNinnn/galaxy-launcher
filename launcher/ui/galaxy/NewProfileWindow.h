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

#pragma once

#include <QPointer>
#include <QWidget>

#include <functional>

#include "BaseVersion.h"
#include "tasks/Task.h"

class BaseVersionList;
class GalaxyModal;
class GalaxyNav;
class InstanceTask;
class QAbstractButton;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QToolButton;

/**
 * Galaxy's "New profile" window, shown in a GalaxyModal: a name and an icon, a Minecraft version, and a mod loader
 * picked with one click (its recommended version preselected). Import takes a modpack file or link. The modpack
 * browsers (Modrinth, CurseForge, ATLauncher, FTB, Technic) are Prism's own pages, shown in this window.
 *
 * Creating hands Prism's own task (VanillaCreationTask or InstanceImportTask) to @p create; nothing here touches files.
 */
class NewProfileWindow : public QWidget {
    Q_OBJECT
   public:
    NewProfileWindow(GalaxyModal* modal, const QString& category, std::function<void(InstanceTask*)> create);

    /** Shows Create, Import or a modpack browser ("create", "import", or a modpack page's ID such as "modrinth"). */
    void showPage(const QString& id);

   signals:
    void finished();

   private:
    QWidget* buildCreatePage();
    QWidget* buildImportPage();
    void showModpacks(const QString& pageId);
    void loadMinecraftVersions();
    void fillMinecraftVersions();
    void loaderChanged();
    void fillLoaderVersions();
    void updateState();
    QString suggestedName() const;
    void chooseIcon();
    void createProfile();
    void importProfile();
    QString loaderUid() const;

    GalaxyModal* m_modal = nullptr;
    GalaxyNav* m_nav = nullptr;
    QStackedWidget* m_pages = nullptr;
    std::function<void(InstanceTask*)> m_create;
    QString m_categoryName;
    QPointer<class NewInstanceDialog> m_modpacks;  ///< Prism's modpack browsers, embedded (created when first shown)

    // Create
    QToolButton* m_iconButton = nullptr;
    QString m_iconKey = QStringLiteral("default");
    QLineEdit* m_name = nullptr;
    QComboBox* m_category = nullptr;
    QComboBox* m_minecraft = nullptr;
    QCheckBox* m_snapshots = nullptr;
    QButtonGroup* m_loaders = nullptr;
    QWidget* m_loaderRow = nullptr;
    QComboBox* m_loaderVersion = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_createButton = nullptr;
    BaseVersionList* m_minecraftList = nullptr;
    BaseVersionList* m_loaderList = nullptr;
    Task::Ptr m_minecraftLoad;
    Task::Ptr m_loaderLoad;

    // Import
    QLineEdit* m_importSource = nullptr;
    QLineEdit* m_importName = nullptr;
    QPushButton* m_importButton = nullptr;
};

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

#include <memory>

#include "QObjectPtr.h"
#include "minecraft/mod/tasks/GetModDependenciesTask.h"
#include "modplatform/ModIndex.h"
#include "tasks/Task.h"

class BaseVersionList;
class GalaxyModal;
class MinecraftInstance;
class QButtonGroup;
class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;
class ResourceDownloadTask;
class ResourceFolderModel;

/**
 * Moving a profile to another Minecraft version or mod loader (for example Fabric 1.20.1 to NeoForge 1.21.1).
 *
 * The window checks every mod, resource pack, shader pack and data pack against the target (Check, read only). On
 * confirmation the upgrade (UpgradeTask) works on a copy of the profile by default: it switches Minecraft and the
 * loader, installs the target's version of everything that has one, disables mods that have none (packs and shaders
 * stay enabled), adds missing dependencies and unlinks the profile from its modpack.
 */
namespace VersionUpgrade {

enum class Loader : std::uint8_t { None, Fabric, Quilt, Forge, NeoForge };

QString loaderName(Loader loader);
/** The loader's component in a profile (empty for None). */
QString loaderUid(Loader loader);
/** The loader a profile uses now. */
Loader loaderOf(MinecraftInstance* instance);
/** The profile's Minecraft version ("1.21.1"). */
QString minecraftOf(MinecraftInstance* instance);
/** The loaders whose mods run on @p loader with Minecraft @p minecraft (Quilt runs Fabric mods, NeoForge 1.20.1 Forge's). */
QList<ModPlatform::ModLoaderType> modLoaders(Loader loader, const QString& minecraft);

struct Target {
    QString minecraft;
    Loader loader = Loader::None;
    QString loaderVersion;  ///< The loader component's version (empty for None).
};

/** Checks a profile's content against a target. Changes no files but Prism's metadata for files found on Modrinth or CurseForge. */
class Check : public QObject {
    Q_OBJECT
   public:
    enum class Outcome : std::uint8_t {
        Update,       ///< The target has another version of it: installed by the upgrade.
        Compatible,   ///< The installed file already supports the target.
        Unavailable,  ///< No version for the target: mods are disabled, packs kept.
        Unknown,      ///< Not found on Modrinth or CurseForge, so it cannot be checked: mods are disabled, packs kept.
    };
    enum class Kind : std::uint8_t { Mod, ResourcePack, ShaderPack, DataPack };
    struct Item {
        Kind kind = Kind::Mod;
        Outcome outcome = Outcome::Unknown;
        QString name;
        QString internalId;
        QString oldVersion;
        QString newVersion;
        bool enabled = true;
        QPointer<ResourceFolderModel> model;
        shared_qobject_ptr<ResourceDownloadTask> download;  ///< For Update: installs the target's version (runs once).
    };

    Check(MinecraftInstance* instance, Target target, QObject* parent = nullptr);
    ~Check() override;

    void start();
    void abort();
    const QList<Item>& items() const { return m_items; }
    /** The versions the check settled on, for Prism's dependency resolution. */
    QList<std::shared_ptr<GetModDependenciesTask::PackDependency>> dependencies() const { return m_dependencies; }

   signals:
    void status(const QString& text);
    void finished(bool ok, const QString& error);

   private:
    struct State;
    void loadFolders();
    void ensureMetadata();
    void checkVersions();
    void collect();

    QPointer<MinecraftInstance> m_instance;
    Target m_target;
    std::unique_ptr<State> m_state;
    QList<Item> m_items;
    QList<std::shared_ptr<GetModDependenciesTask::PackDependency>> m_dependencies;
};

/** Upgrades a profile (or a copy of it) to a target; see the namespace's description. */
class UpgradeTask : public Task {
    Q_OBJECT
   public:
    /** @param copyName the copy's name; empty: the profile itself is upgraded. */
    UpgradeTask(MinecraftInstance* instance, Target target, QString copyName);
    ~UpgradeTask() override;

    /** The upgraded profile (the copy, once made). */
    QString resultInstanceId() const { return m_resultId; }
    QString summary() const { return m_summary; }

    bool abort() override;

   protected:
    void executeTask() override;

   private:
    void copyProfile();
    void switchVersion();
    void checkContent();
    void installContent();
    void addDependencies();
    void finish();
    void runDownloads(const QList<shared_qobject_ptr<ResourceDownloadTask>>& downloads, const QString& status, std::function<void()> next);
    void reloadMods(std::function<void()> next);

    QPointer<MinecraftInstance> m_source;
    QPointer<MinecraftInstance> m_target;
    Target m_targetVersion;
    QString m_copyName;
    QString m_resultId;
    QString m_summary;
    Task::Ptr m_step;
    QPointer<Check> m_check;
    int m_updated = 0;
    int m_disabled = 0;
    int m_added = 0;
    QStringList m_disabledNames;
};

}  // namespace VersionUpgrade

/** The window: pick the target, review what happens to each project, then upgrade (a copy by default). */
class VersionUpgradeWindow : public QWidget {
    Q_OBJECT
    friend class GalaxyDevTour;

   public:
    VersionUpgradeWindow(GalaxyModal* modal, MinecraftInstance* instance);

   signals:
    void finished();
    /** Confirmed: the caller runs the upgrade (UpgradeTask). @p copyName is empty to upgrade the profile itself. */
    void upgradeRequested(MinecraftInstance* instance, VersionUpgrade::Target target, const QString& copyName);

   private:
    void loadMinecraftVersions();
    void fillMinecraftVersions();
    void loaderChanged();
    void fillLoaderVersions();
    VersionUpgrade::Loader selectedLoader() const;
    VersionUpgrade::Target target() const;
    void targetChanged();
    void runCheck();
    void showResults();
    void upgrade();

    GalaxyModal* m_modal = nullptr;
    QPointer<MinecraftInstance> m_instance;
    QComboBox* m_minecraft = nullptr;
    QButtonGroup* m_loaders = nullptr;
    QWidget* m_loaderRow = nullptr;
    QComboBox* m_loaderVersion = nullptr;
    QPushButton* m_checkButton = nullptr;
    QLabel* m_status = nullptr;
    QLabel* m_note = nullptr;
    QTreeWidget* m_results = nullptr;
    QCheckBox* m_keepOriginal = nullptr;
    QLineEdit* m_copyName = nullptr;
    QPushButton* m_upgradeButton = nullptr;
    BaseVersionList* m_minecraftList = nullptr;
    BaseVersionList* m_loaderList = nullptr;
    Task::Ptr m_minecraftLoad;
    Task::Ptr m_loaderLoad;
    QPointer<VersionUpgrade::Check> m_check;
    VersionUpgrade::Target m_checkedTarget;
};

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

#include "VersionUpgrade.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <vector>

#include "Application.h"
#include "BaseVersionList.h"
#include "InstanceCopyPrefs.h"
#include "InstanceCopyTask.h"
#include "InstanceList.h"
#include "ResourceDownloadTask.h"
#include "Version.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/mod/DataPackFolderModel.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/ModFolderModel.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "minecraft/mod/ResourcePackFolderModel.h"
#include "minecraft/mod/ShaderPackFolderModel.h"
#include "meta/Index.h"
#include "meta/VersionList.h"
#include "modplatform/EnsureMetadataTask.h"
#include "modplatform/flame/FlameCheckUpdate.h"
#include "modplatform/gravity/GravityAPI.h"
#include "modplatform/modrinth/ModrinthCheckUpdate.h"
#include "settings/SettingsObject.h"
#include "tasks/ConcurrentTask.h"
#include "tasks/SequentialTask.h"
#include "ui/galaxy/GalaxyModal.h"
#include "ui/galaxy/SystemContent.h"
#include "ui/galaxy/UpdateChecker.h"

namespace VersionUpgrade {

namespace {

const Loader AllLoaders[] = { Loader::Fabric, Loader::Quilt, Loader::Forge, Loader::NeoForge };

}  // namespace

QString loaderName(Loader loader)
{
    switch (loader) {
        case Loader::Fabric:
            return QStringLiteral("Fabric");
        case Loader::Quilt:
            return QStringLiteral("Quilt");
        case Loader::Forge:
            return QStringLiteral("Forge");
        case Loader::NeoForge:
            return QStringLiteral("NeoForge");
        case Loader::None:
            break;
    }
    return QCoreApplication::translate("VersionUpgrade", "No mod loader");
}

QString loaderUid(Loader loader)
{
    switch (loader) {
        case Loader::Fabric:
            return QStringLiteral("net.fabricmc.fabric-loader");
        case Loader::Quilt:
            return QStringLiteral("org.quiltmc.quilt-loader");
        case Loader::Forge:
            return QStringLiteral("net.minecraftforge");
        case Loader::NeoForge:
            return QStringLiteral("net.neoforged");
        case Loader::None:
            break;
    }
    return {};
}

Loader loaderOf(MinecraftInstance* instance)
{
    auto* profile = instance ? instance->getPackProfile() : nullptr;
    if (!profile) {
        return Loader::None;
    }
    for (const auto loader : AllLoaders) {
        if (profile->getComponent(loaderUid(loader))) {
            return loader;
        }
    }
    return Loader::None;
}

QString minecraftOf(MinecraftInstance* instance)
{
    auto* profile = instance ? instance->getPackProfile() : nullptr;
    return profile ? profile->getComponentVersion("net.minecraft") : QString();
}

QList<ModPlatform::ModLoaderType> modLoaders(Loader loader, const QString& minecraft)
{
    switch (loader) {
        case Loader::Fabric:
            return { ModPlatform::Fabric };
        case Loader::Quilt:
            return { ModPlatform::Quilt, ModPlatform::Fabric };
        case Loader::Forge:
            return { ModPlatform::Forge };
        case Loader::NeoForge:
            // NeoForge for 1.20.1 still loads Forge mods; later versions do not.
            return minecraft == QLatin1String("1.20.1") ? QList<ModPlatform::ModLoaderType>{ ModPlatform::NeoForge, ModPlatform::Forge }
                                                        : QList<ModPlatform::ModLoaderType>{ ModPlatform::NeoForge };
        case Loader::None:
            break;
    }
    return {};
}

// ---------------------------------------------------------------------------------------------------------------------
// Check

namespace {

struct Source {
    Check::Kind kind = Check::Kind::Mod;
    QPointer<ResourceFolderModel> model;
    QList<ModPlatform::ModLoaderType> loaders;
};

/** One update check (one folder, one provider); Prism's task keeps references to these lists. */
struct Job {
    int source = 0;
    QList<Resource*> resources;
    std::vector<Version> versions;
    shared_qobject_ptr<CheckUpdateTask> task;
};

}  // namespace

struct Check::State {
    QList<Source> sources;
    QList<Resource::Ptr> keepAlive;  ///< Every file looked at: the folders may reload meanwhile.
    QList<std::shared_ptr<QList<Resource*>>> metadataLists;  ///< Referenced by EnsureMetadataTask.
    QList<std::shared_ptr<Job>> jobs;
    QSet<Resource*> unavailable;  ///< No version for the target.
    QList<QMetaObject::Connection> waits;
    int pendingFolders = 0;
    Task::Ptr running;
    bool aborted = false;
};

Check::Check(MinecraftInstance* instance, Target target, QObject* parent)
    : QObject(parent), m_instance(instance), m_target(std::move(target)), m_state(std::make_unique<State>())
{}

Check::~Check()
{
    abort();
}

void Check::abort()
{
    m_state->aborted = true;
    for (const auto& connection : m_state->waits) {
        disconnect(connection);
    }
    m_state->waits.clear();
    if (m_state->running && m_state->running->isRunning()) {
        m_state->running->abort();
    }
}

void Check::start()
{
    if (!m_instance) {
        emit finished(false, tr("The profile is gone."));
        return;
    }
    m_state->sources.append({ Kind::Mod, m_instance->loaderModList(), modLoaders(m_target.loader, m_target.minecraft) });
    m_state->sources.append({ Kind::ResourcePack, m_instance->resourcePackList(), {} });
    m_state->sources.append({ Kind::ShaderPack, m_instance->shaderPackList(), {} });
    if (auto* dataPacks = m_instance->dataPackList()) {
        m_state->sources.append({ Kind::DataPack, dataPacks, { ModPlatform::DataPack } });
    }
    loadFolders();
}

void Check::loadFolders()
{
    // Every folder is read again: a profile that was never opened (or a fresh copy) has not been read yet.
    emit status(tr("Reading the profile's files…"));
    for (const auto& source : m_state->sources) {
        auto* model = source.model.data();
        if (!model) {
            continue;
        }
        m_state->pendingFolders++;
        auto connection = std::make_shared<QMetaObject::Connection>();
        *connection = connect(model, &ResourceFolderModel::updateFinished, this, [this, connection] {
            disconnect(*connection);
            if (--m_state->pendingFolders == 0 && !m_state->aborted) {
                ensureMetadata();
            }
        });
        m_state->waits.append(*connection);
        if (!model->update() && !model->isUpdating()) {
            disconnect(*connection);
            m_state->pendingFolders--;
        }
    }
    if (m_state->pendingFolders == 0) {
        QMetaObject::invokeMethod(this, [this] { ensureMetadata(); }, Qt::QueuedConnection);
    }
}

void Check::ensureMetadata()
{
    // Files installed by hand have no metadata: Modrinth, then CurseForge, are asked which project each file is.
    if (APPLICATION->settings()->get("ModMetadataDisabled").toBool()) {
        checkVersions();
        return;
    }
    auto sequence = makeShared<SequentialTask>(tr("Identifying files"));
    int queued = 0;
    auto flameCandidates = std::make_shared<QHash<int, QList<Resource*>>>();
    const bool flame = APPLICATION->capabilities() & Application::SupportsFlame;
    for (int i = 0; i < m_state->sources.size(); i++) {
        auto* model = m_state->sources[i].model.data();
        if (!model) {
            continue;
        }
        auto missing = std::make_shared<QList<Resource*>>();
        for (auto* resource : model->allResources()) {
            if (!resource || resource->type() == ResourceType::FOLDER || resource->metadata()) {
                continue;
            }
            if (auto ptr = model->find(resource->internalId())) {
                m_state->keepAlive.append(ptr);
                missing->append(ptr.get());
            }
        }
        if (missing->isEmpty()) {
            continue;
        }
        m_state->metadataLists.append(missing);
        auto task = makeShared<EnsureMetadataTask>(*missing, model->indexDir(), ModPlatform::ResourceProvider::MODRINTH);
        if (task->getHashingTask()) {
            sequence->addTask(task->getHashingTask());  // the task sends the hashes this computes
        }
        if (flame) {
            connect(task.get(), &EnsureMetadataTask::metadataFailed, this,
                    [flameCandidates, i](Resource* resource) { (*flameCandidates)[i].append(resource); });
        }
        sequence->addTask(task);
        queued++;
    }
    auto afterFlame = [this] {
        if (!m_state->aborted) {
            checkVersions();
        }
    };
    if (queued == 0) {
        checkVersions();
        return;
    }
    m_state->running = sequence;
    emit status(tr("Identifying files installed by hand…"));
    connect(sequence.get(), &Task::finished, this, [this, flameCandidates, afterFlame] {
        if (m_state->aborted) {
            return;
        }
        auto flameSequence = makeShared<SequentialTask>(tr("Identifying files on CurseForge"));
        int flameQueued = 0;
        for (auto it = flameCandidates->begin(); it != flameCandidates->end(); ++it) {
            auto* model = m_state->sources[it.key()].model.data();
            if (!model || it.value().isEmpty()) {
                continue;
            }
            auto list = std::make_shared<QList<Resource*>>(it.value());
            m_state->metadataLists.append(list);
            auto flameTask = makeShared<EnsureMetadataTask>(*list, model->indexDir(), ModPlatform::ResourceProvider::FLAME);
            if (flameTask->getHashingTask()) {
                flameSequence->addTask(flameTask->getHashingTask());
            }
            flameSequence->addTask(flameTask);
            flameQueued++;
        }
        if (flameQueued == 0) {
            afterFlame();
            return;
        }
        m_state->running = flameSequence;
        connect(flameSequence.get(), &Task::finished, this, afterFlame);
        flameSequence->start();
    });
    sequence->start();
}

void Check::checkVersions()
{
    emit status(tr("Looking for versions for Minecraft %1…").arg(m_target.minecraft));
    auto sequence = makeShared<SequentialTask>(tr("Checking versions"));
    QList<ModPlatform::ResourceProvider> providers{ ModPlatform::ResourceProvider::MODRINTH, ModPlatform::ResourceProvider::GRAVITY };
    if (APPLICATION->capabilities() & Application::SupportsFlame) {
        providers.append(ModPlatform::ResourceProvider::FLAME);
    }
    for (int i = 0; i < m_state->sources.size(); i++) {
        const auto& source = m_state->sources[i];
        auto* model = source.model.data();
        // Without a loader, no mod can run: nothing to look for.
        if (!model || (source.kind == Kind::Mod && source.loaders.isEmpty())) {
            continue;
        }
        for (const auto provider : providers) {
            auto job = std::make_shared<Job>();
            job->source = i;
            for (auto* resource : model->allResources()) {
                if (!resource || resource->type() == ResourceType::FOLDER || !resource->metadata() || resource->metadata()->provider != provider) {
                    continue;
                }
                if (auto ptr = model->find(resource->internalId())) {
                    m_state->keepAlive.append(ptr);
                    job->resources.append(ptr.get());
                }
            }
            if (job->resources.isEmpty()) {
                continue;
            }
            job->versions = { Version(m_target.minecraft) };
            if (provider == ModPlatform::ResourceProvider::FLAME) {
                job->task.reset(new FlameCheckUpdate(job->resources, job->versions, source.loaders, model));
            } else if (provider == ModPlatform::ResourceProvider::GRAVITY) {
                job->task.reset(new ModrinthCheckUpdate(job->resources, job->versions, source.loaders, model, {}, &GravityAPI::get(),
                                                        ModPlatform::ResourceProvider::GRAVITY));
            } else {
                job->task.reset(new ModrinthCheckUpdate(job->resources, job->versions, source.loaders, model));
            }
            job->task->setStrictLoaders(true);
            connect(job->task.get(), &CheckUpdateTask::checkFailed, this,
                    [this](Resource* resource, const QString&, const QUrl&) { m_state->unavailable.insert(resource); });
            sequence->addTask(job->task);
            m_state->jobs.append(job);
        }
    }
    if (m_state->jobs.isEmpty()) {
        collect();
        return;
    }
    m_state->running = sequence;
    connect(sequence.get(), &Task::finished, this, [this] {
        if (!m_state->aborted) {
            collect();
        }
    });
    sequence->start();
}

void Check::collect()
{
    QHash<Resource*, Item> found;  // resources with an update
    QSet<Resource*> checked;
    for (const auto& job : m_state->jobs) {
        const auto& source = m_state->sources[job->source];
        for (auto* resource : job->resources) {
            checked.insert(resource);
        }
        for (const auto& update : job->task->getUpdates()) {
            for (auto* resource : job->resources) {
                const auto meta = resource->metadata();
                if (meta && (meta->hash == update.oldHash || meta->name == update.name)) {
                    Item item;
                    item.kind = source.kind;
                    item.outcome = Outcome::Update;
                    item.newVersion = update.newVersion;
                    item.model = source.model;
                    item.download = update.download;
                    found.insert(resource, item);
                    break;
                }
            }
        }
        m_dependencies.append(job->task->getDependencies());
    }

    m_items.clear();
    for (const auto& source : m_state->sources) {
        if (!source.model) {
            continue;
        }
        for (auto* resource : source.model->allResources()) {
            if (!resource || resource->type() == ResourceType::FOLDER) {
                continue;
            }
            Item item = found.value(resource);
            item.kind = source.kind;
            item.model = source.model;
            item.name = resource->name();
            item.internalId = resource->internalId();
            item.enabled = resource->enabled();
            if (const auto meta = resource->metadata()) {
                item.oldVersion = meta->versionNumber;
            }
            if (const auto* mod = dynamic_cast<const Mod*>(resource); item.oldVersion.isEmpty() && mod) {
                item.oldVersion = mod->details().version;
            }
            if (found.contains(resource)) {
                // set above
            } else if (source.kind == Kind::Mod && source.loaders.isEmpty()) {
                item.outcome = Outcome::Unavailable;  // no loader to run it
            } else if (m_state->unavailable.contains(resource)) {
                item.outcome = Outcome::Unavailable;
            } else if (checked.contains(resource)) {
                item.outcome = Outcome::Compatible;
            } else {
                item.outcome = Outcome::Unknown;
            }
            m_items.append(item);
        }
    }
    std::sort(m_items.begin(), m_items.end(), [](const Item& a, const Item& b) {
        if (a.kind != b.kind) {
            return a.kind < b.kind;
        }
        return QString::localeAwareCompare(a.name, b.name) < 0;
    });
    m_state->running.reset();
    emit finished(true, QString());
}

// ---------------------------------------------------------------------------------------------------------------------
// UpgradeTask

UpgradeTask::UpgradeTask(MinecraftInstance* instance, Target target, QString copyName)
    : m_source(instance), m_targetVersion(std::move(target)), m_copyName(std::move(copyName))
{}

UpgradeTask::~UpgradeTask() = default;

bool UpgradeTask::abort()
{
    if (m_check) {
        m_check->abort();
    }
    if (m_step && m_step->isRunning()) {
        m_step->abort();
    }
    emitAborted();
    return true;
}

void UpgradeTask::executeTask()
{
    if (!m_source) {
        emitFailed(tr("The profile is gone."));
        return;
    }
    if (m_source->isRunning()) {
        emitFailed(tr("Stop the game first."));
        return;
    }
    if (m_copyName.isEmpty()) {
        m_target = m_source;
        m_resultId = m_source->id();
        switchVersion();
    } else {
        copyProfile();
    }
}

void UpgradeTask::copyProfile()
{
    setStatus(tr("Copying %1…").arg(m_source->name()));
    InstanceCopyPrefs prefs;  // everything, worlds included
    auto* copy = new InstanceCopyTask(m_source, prefs);
    copy->setName(m_copyName);
    copy->setIcon(m_source->iconKey());
    copy->setGroup(APPLICATION->instances()->getInstanceGroup(m_source->id()));
    m_step.reset(APPLICATION->instances()->wrapInstanceTask(copy));
    connect(APPLICATION->instances(), &InstanceList::instanceSelectRequest, this, [this](const QString& id) { m_resultId = id; },
            Qt::SingleShotConnection);
    connect(m_step.get(), &Task::progress, this, &Task::setProgress);
    connect(m_step.get(), &Task::finished, this, [this] {
        if (!isRunning()) {
            return;  // aborted
        }
        if (!m_step->wasSuccessful()) {
            emitFailed(tr("Could not copy the profile: %1").arg(m_step->failReason()));
            return;
        }
        m_target = APPLICATION->instances()->getInstanceById(m_resultId);
        if (!m_target) {
            emitFailed(tr("The copy of the profile could not be found."));
            return;
        }
        switchVersion();
    });
    m_step->start();
}

void UpgradeTask::switchVersion()
{
    setStatus(tr("Switching to Minecraft %1 with %2…").arg(m_targetVersion.minecraft, loaderName(m_targetVersion.loader)));
    auto* profile = m_target->getPackProfile();
    auto* settings = m_target->settings();
    // As Prism's version page does when Minecraft changes: the Java it picked for the old version may not fit.
    if (APPLICATION->settings()->get("AutomaticJavaSwitch").toBool() && settings->get("AutomaticJava").toBool() &&
        settings->get("OverrideJavaLocation").toBool()) {
        settings->set("OverrideJavaLocation", false);
        settings->set("JavaPath", "");
    }
    if (settings->get("UseLatestMinecraftVersion").toBool()) {
        settings->set("UseLatestMinecraftVersion", false);
    }
    // Its content no longer matches the modpack's: the profile stops following it.
    settings->set("ManagedPack", false);

    for (const auto loader : AllLoaders) {
        if (loader != m_targetVersion.loader && profile->getComponent(loaderUid(loader))) {
            profile->remove(loaderUid(loader));
        }
    }
    if (m_targetVersion.loader != Loader::None) {
        profile->setComponentVersion(loaderUid(m_targetVersion.loader), m_targetVersion.loaderVersion);
        if (auto component = profile->getComponent(loaderUid(m_targetVersion.loader))) {
            component->setEnabled(true);
        }
    }
    // Important: resolves the profile again (libraries, mappings, the loader's requirements).
    profile->setComponentVersion("net.minecraft", m_targetVersion.minecraft, true);
    m_step = profile->getCurrentTask();
    if (!m_step) {
        profile->resolve(Net::Mode::Online);
        m_step = profile->getCurrentTask();
    }
    auto resolved = [this] {
        if (!isRunning()) {
            return;
        }
        if (m_step && !m_step->wasSuccessful()) {
            emitFailed(tr("Could not set up Minecraft %1 with %2: %3")
                           .arg(m_targetVersion.minecraft, loaderName(m_targetVersion.loader), m_step->failReason()));
            return;
        }
        m_target->getPackProfile()->saveNow();
        checkContent();
    };
    if (!m_step || m_step->isFinished()) {
        resolved();
        return;
    }
    connect(m_step.get(), &Task::finished, this, resolved);
}

void UpgradeTask::checkContent()
{
    // Checked again on the upgraded profile: its download tasks must write into its own folders.
    m_check = new Check(m_target, m_targetVersion, this);
    connect(m_check, &Check::status, this, &Task::setStatus);
    connect(m_check, &Check::finished, this, [this](bool ok, const QString& error) {
        if (!isRunning()) {
            return;
        }
        if (!ok) {
            emitFailed(error);
            return;
        }
        installContent();
    });
    m_check->start();
}

void UpgradeTask::installContent()
{
    QList<shared_qobject_ptr<ResourceDownloadTask>> downloads;
    for (const auto& item : m_check->items()) {
        if (item.outcome == Check::Outcome::Update && item.download) {
            downloads.append(item.download);
            m_updated++;
            continue;
        }
        // Mods without a version for the target would stop the game from starting: they are disabled (kept).
        const bool missing = item.outcome == Check::Outcome::Unavailable || item.outcome == Check::Outcome::Unknown;
        if (item.kind == Check::Kind::Mod && missing && item.enabled && item.model) {
            for (int row = 0; row < item.model->size(); row++) {
                if (item.model->at(row).internalId() == item.internalId) {
                    // The base class's: the mod list's own asks (in a dialog) about the mods that depend on it.
                    if (item.model->ResourceFolderModel::setResourceEnabled({ item.model->index(row, 0) }, EnableAction::DISABLE)) {
                        m_disabled++;
                        m_disabledNames.append(item.name);
                    }
                    break;
                }
            }
        }
    }
    // Updated files that were disabled stay disabled.
    QList<std::pair<QPointer<ResourceFolderModel>, shared_qobject_ptr<ResourceDownloadTask>>> keepDisabled;
    for (const auto& item : m_check->items()) {
        if (item.outcome == Check::Outcome::Update && item.download && !item.enabled) {
            keepDisabled.append({ item.model, item.download });
        }
    }
    runDownloads(downloads, tr("Installing %n version(s) for Minecraft %1…", nullptr, static_cast<int>(downloads.size()))
                                .arg(m_targetVersion.minecraft),
                 [this, keepDisabled] {
                     for (const auto& [model, download] : keepDisabled) {
                         if (model && download->wasSuccessful() && !download->getFilename().isEmpty()) {
                             const QString path = model->dir().filePath(download->getFilename());
                             if (QFileInfo::exists(path) && !QFile::rename(path, path + ".disabled")) {
                                 qWarning() << "Could not keep" << path << "disabled after upgrading it";
                             }
                         }
                     }
                     reloadMods([this] { addDependencies(); });
                 });
}

void UpgradeTask::addDependencies()
{
    auto* mods = m_target ? m_target->loaderModList() : nullptr;
    if (!mods || m_targetVersion.loader == Loader::None || APPLICATION->settings()->get("ModDependenciesDisabled").toBool()) {
        finish();
        return;
    }
    // A new version may need a library the old one did not.
    setStatus(tr("Looking for missing dependencies…"));
    auto task = makeShared<GetModDependenciesTask>(m_target, mods, m_check->dependencies());
    m_step = task;
    connect(task.get(), &Task::finished, this, [this, task, mods] {
        if (!isRunning()) {
            return;
        }
        if (!task->wasSuccessful()) {
            logWarning(tr("Could not look for missing dependencies: %1").arg(task->failReason()));
            finish();
            return;
        }
        const auto extra = task->getExtraInfo();
        QList<shared_qobject_ptr<ResourceDownloadTask>> downloads;
        for (const auto& dependency : task->getDependecies()) {
            const auto info = extra.value(dependency->version.addonId.toString());
            if (info.maybeInstalled) {
                continue;
            }
            downloads.append(makeShared<ResourceDownloadTask>(dependency->pack, dependency->version, mods, true, "dependency",
                                                              info.requiredByIds.value(0)));
        }
        m_added = static_cast<int>(downloads.size());
        runDownloads(downloads, tr("Adding %n missing dependency(s)…", nullptr, m_added), [this] { reloadMods([this] { finish(); }); });
    });
    task->start();
}

void UpgradeTask::runDownloads(const QList<shared_qobject_ptr<ResourceDownloadTask>>& downloads,
                               const QString& status,
                               std::function<void()> next)
{
    if (downloads.isEmpty()) {
        next();
        return;
    }
    setStatus(status);
    auto tasks = makeShared<ConcurrentTask>(tr("Downloads"), APPLICATION->settings()->get("NumberOfConcurrentDownloads").toInt());
    for (const auto& download : downloads) {
        tasks->addTask(download);
    }
    m_step = tasks;
    connect(tasks.get(), &Task::progress, this, &Task::setProgress);
    connect(tasks.get(), &Task::finished, this, [this, tasks, downloads, next = std::move(next)] {
        if (!isRunning()) {
            return;
        }
        for (const auto& download : downloads) {
            if (!download->wasSuccessful()) {
                logWarning(tr("Could not download %1: %2").arg(download->getName(), download->failReason()));
            }
        }
        next();
    });
    tasks->start();
}

void UpgradeTask::reloadMods(std::function<void()> next)
{
    if (!m_target) {
        next();
        return;
    }
    for (auto* model : std::initializer_list<ResourceFolderModel*>{ m_target->resourcePackList(), m_target->shaderPackList() }) {
        if (model) {
            model->update();
        }
    }
    auto* mods = m_target->loaderModList();
    if (!mods) {
        next();
        return;
    }
    auto connection = std::make_shared<QMetaObject::Connection>();
    *connection = connect(mods, &ResourceFolderModel::updateFinished, this, [connection, next] {
        disconnect(*connection);
        next();
    });
    if (!mods->update() && !mods->isUpdating()) {
        disconnect(*connection);
        next();
    }
}

void UpgradeTask::finish()
{
    if (!isRunning()) {
        return;
    }
    QStringList parts;
    parts << tr("%n project(s) updated", nullptr, m_updated);
    if (m_disabled > 0) {
        parts << tr("%n mod(s) disabled", nullptr, m_disabled);
    }
    if (m_added > 0) {
        parts << tr("%n dependency(s) added", nullptr, m_added);
    }
    m_summary = parts.join(QStringLiteral(", ")) + '.';
    if (!m_disabledNames.isEmpty()) {
        m_summary += ' ' + tr("Disabled: %1.").arg(m_disabledNames.join(QStringLiteral(", ")));
    }
    if (m_target) {
        UpdateChecker::instance()->check(m_target, true);
    }
    emitSucceeded();
}

}  // namespace VersionUpgrade

// ---------------------------------------------------------------------------------------------------------------------
// VersionUpgradeWindow

using namespace VersionUpgrade;

namespace {

/** The rows of a version list, newest first. */
QList<int> newestFirst(BaseVersionList* list)
{
    QList<int> rows;
    for (int row = 0; row < list->rowCount(QModelIndex()); row++) {
        rows << row;
    }
    std::sort(rows.begin(), rows.end(), [list](int a, int b) {
        return list->data(list->index(a), BaseVersionList::SortRole).toLongLong() >
               list->data(list->index(b), BaseVersionList::SortRole).toLongLong();
    });
    return rows;
}

bool operator==(const Target& a, const Target& b)
{
    return a.minecraft == b.minecraft && a.loader == b.loader && a.loaderVersion == b.loaderVersion;
}

}  // namespace

VersionUpgradeWindow::VersionUpgradeWindow(GalaxyModal* modal, MinecraftInstance* instance)
    : QWidget(modal->body()), m_modal(modal), m_instance(instance)
{
    auto* outer = new QVBoxLayout(modal->body());
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(this);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 12, 24, 18);
    layout->setSpacing(10);

    const auto current = minecraftOf(instance);
    const auto currentLoader = loaderOf(instance);
    auto* intro = new QLabel(tr("Moves \"%1\" (Minecraft %2, %3) to another Minecraft version or mod loader. Every mod, pack and "
                                "shader is checked first; nothing changes until you upgrade.")
                                 .arg(instance->name(), current, loaderName(currentLoader)),
                             this);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    auto* targetBox = new QGroupBox(tr("New version"), this);
    auto* form = new QFormLayout(targetBox);
    m_minecraft = new QComboBox(targetBox);
    m_minecraft->setMinimumWidth(220);
    m_minecraft->setAccessibleName(tr("Minecraft version"));
    form->addRow(tr("Minecraft:"), m_minecraft);
    auto* loaderButtons = new QWidget(targetBox);
    auto* loaderLayout = new QHBoxLayout(loaderButtons);
    loaderLayout->setContentsMargins(0, 0, 0, 0);
    m_loaders = new QButtonGroup(this);
    const Loader choices[] = { Loader::None, Loader::Fabric, Loader::Quilt, Loader::Forge, Loader::NeoForge };
    for (const auto loader : choices) {
        auto* button = new QRadioButton(loader == Loader::None ? tr("None") : loaderName(loader), loaderButtons);
        m_loaders->addButton(button, static_cast<int>(loader));
        loaderLayout->addWidget(button);
        button->setChecked(loader == currentLoader);
    }
    loaderLayout->addStretch();
    form->addRow(tr("Mod loader:"), loaderButtons);
    m_loaderRow = new QWidget(targetBox);
    auto* loaderVersionLayout = new QHBoxLayout(m_loaderRow);
    loaderVersionLayout->setContentsMargins(0, 0, 0, 0);
    m_loaderVersion = new QComboBox(m_loaderRow);
    m_loaderVersion->setMinimumWidth(220);
    m_loaderVersion->setAccessibleName(tr("Loader version"));
    loaderVersionLayout->addWidget(m_loaderVersion);
    loaderVersionLayout->addStretch();
    form->addRow(tr("Loader version:"), m_loaderRow);
    layout->addWidget(targetBox);

    auto* checkRow = new QHBoxLayout;
    m_checkButton = new QPushButton(tr("Check compatibility"), this);
    checkRow->addWidget(m_checkButton);
    m_status = new QLabel(this);
    m_status->setObjectName("galaxyModalSubtitle");
    m_status->setWordWrap(true);
    checkRow->addWidget(m_status, 1);
    layout->addLayout(checkRow);

    m_note = new QLabel(this);
    m_note->setWordWrap(true);
    m_note->setTextFormat(Qt::RichText);
    m_note->hide();
    layout->addWidget(m_note);
    connect(m_note, &QLabel::linkActivated, this, [this](const QString& link) {
        if (link == QLatin1String("modpack") && m_instance) {
            auto* instance = m_instance.data();
            emit finished();
            APPLICATION->showInstanceWindow(instance, "managed_pack");
        }
    });

    m_results = new QTreeWidget(this);
    m_results->setColumnCount(3);
    m_results->setHeaderLabels({ tr("Project"), tr("Installed"), tr("New version") });
    m_results->setRootIsDecorated(true);
    m_results->setUniformRowHeights(true);
    m_results->header()->setStretchLastSection(false);
    m_results->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_results->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_results->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    layout->addWidget(m_results, 1);

    auto* footer = new QHBoxLayout;
    m_keepOriginal = new QCheckBox(tr("Keep \"%1\" and upgrade a copy named").arg(instance->name()), this);
    m_keepOriginal->setChecked(true);
    m_keepOriginal->setToolTip(tr("Recommended: the original profile, its worlds included, stays as it is."));
    footer->addWidget(m_keepOriginal);
    m_copyName = new QLineEdit(this);
    m_copyName->setMinimumWidth(240);
    footer->addWidget(m_copyName, 1);
    connect(m_keepOriginal, &QCheckBox::toggled, m_copyName, &QWidget::setEnabled);
    m_upgradeButton = new QPushButton(tr("Upgrade"), this);
    m_upgradeButton->setDefault(true);
    m_upgradeButton->setEnabled(false);
    footer->addWidget(m_upgradeButton);
    layout->addLayout(footer);

    connect(m_minecraft, &QComboBox::currentIndexChanged, this, [this] {
        loaderChanged();
    });
    connect(m_loaders, &QButtonGroup::idToggled, this, [this](int, bool checked) {
        if (checked) {
            loaderChanged();
        }
    });
    connect(m_loaderVersion, &QComboBox::currentIndexChanged, this, &VersionUpgradeWindow::targetChanged);
    connect(m_checkButton, &QPushButton::clicked, this, &VersionUpgradeWindow::runCheck);
    connect(m_upgradeButton, &QPushButton::clicked, this, &VersionUpgradeWindow::upgrade);

    loadMinecraftVersions();
}

Loader VersionUpgradeWindow::selectedLoader() const
{
    return static_cast<Loader>(std::max(0, m_loaders->checkedId()));
}

Target VersionUpgradeWindow::target() const
{
    Target target;
    target.minecraft = m_minecraft->currentText();
    target.loader = selectedLoader();
    if (target.loader != Loader::None && m_loaderVersion->currentIndex() >= 0) {
        if (auto version = m_loaderVersion->currentData().value<BaseVersion::Ptr>()) {
            target.loaderVersion = version->descriptor();
        }
    }
    return target;
}

void VersionUpgradeWindow::loadMinecraftVersions()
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

void VersionUpgradeWindow::fillMinecraftVersions()
{
    if (!m_minecraftList) {
        return;
    }
    const QSignalBlocker blocker(m_minecraft);
    m_minecraft->clear();
    for (const int row : newestFirst(m_minecraftList)) {
        const auto index = m_minecraftList->index(row);
        if (m_minecraftList->data(index, BaseVersionList::TypeRole).toString() != QLatin1String("release")) {
            continue;
        }
        m_minecraft->addItem(m_minecraftList->data(index, BaseVersionList::VersionRole).toString());
    }
    m_minecraft->setCurrentIndex(0);  // the newest release
    loaderChanged();
}

void VersionUpgradeWindow::loaderChanged()
{
    const auto loader = selectedLoader();
    m_loaderRow->setEnabled(loader != Loader::None);
    m_loaderVersion->clear();
    m_loaderList = nullptr;
    if (loader == Loader::None || m_minecraft->currentIndex() < 0) {
        targetChanged();
        return;
    }
    auto list = APPLICATION->metadataIndex()->get(loaderUid(loader));
    m_loaderList = list.get();
    if (m_loaderList->isLoaded()) {
        fillLoaderVersions();
        return;
    }
    m_status->setText(tr("Loading %1 versions…").arg(loaderName(loader)));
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

void VersionUpgradeWindow::fillLoaderVersions()
{
    const QSignalBlocker blocker(m_loaderVersion);
    m_loaderVersion->clear();
    const auto minecraft = m_minecraft->currentText();
    const auto loader = selectedLoader();
    const bool anyMinecraft = loader == Loader::Fabric || loader == Loader::Quilt;  // their versions work with every game version
    int recommended = -1;
    if (!anyMinecraft || Version(minecraft) >= Version("1.14")) {
        for (const int row : newestFirst(m_loaderList)) {
            const auto index = m_loaderList->index(row);
            if (!anyMinecraft && m_loaderList->data(index, BaseVersionList::ParentVersionRole).toString() != minecraft) {
                continue;
            }
            auto text = m_loaderList->data(index, BaseVersionList::VersionRole).toString();
            if (m_loaderList->data(index, BaseVersionList::RecommendedRole).toBool() && recommended < 0) {
                recommended = m_loaderVersion->count();
                text = tr("%1 (recommended)").arg(text);
            }
            m_loaderVersion->addItem(text, m_loaderList->data(index, BaseVersionList::VersionPointerRole));
        }
    }
    m_loaderVersion->setCurrentIndex(recommended >= 0 ? recommended : 0);
    m_status->clear();
    targetChanged();
}

void VersionUpgradeWindow::targetChanged()
{
    // Results belong to the target they were checked for.
    if (m_check) {
        m_check->abort();
        m_check->deleteLater();
        m_check = nullptr;
    }
    m_results->clear();
    m_upgradeButton->setEnabled(false);
    const auto chosen = target();
    const auto loader = selectedLoader();
    const bool loaderMissing = loader != Loader::None && chosen.loaderVersion.isEmpty();
    const bool same = m_instance && chosen.minecraft == minecraftOf(m_instance) && loader == loaderOf(m_instance);
    m_checkButton->setEnabled(!chosen.minecraft.isEmpty() && !loaderMissing && !same);
    if (loaderMissing && m_loaderList && m_loaderList->isLoaded()) {
        m_status->setText(tr("%1 has no version for Minecraft %2.").arg(loaderName(loader), chosen.minecraft));
    } else if (same) {
        m_status->setText(tr("This is the profile's current version and loader."));
    } else if (!m_status->text().startsWith(tr("Loading"))) {
        m_status->clear();
    }
    m_copyName->setText(m_instance ? QStringLiteral("%1 (%2%3)").arg(m_instance->name(), chosen.minecraft,
                                                                       loader == Loader::None ? QString() : ' ' + loaderName(loader))
                                   : QString());

    QStringList notes;
    if (m_instance && m_instance->isManagedPack()) {
        notes << tr("\"%1\" comes from the modpack %2. If the modpack has a release for this version, updating the modpack is "
                    "safer: <a href=\"modpack\">open its modpack page</a>. Upgrading here unlinks the profile from the modpack.")
                     .arg(m_instance->name().toHtmlEscaped(), m_instance->getManagedPackName().toHtmlEscaped());
    }
    if (m_instance && !chosen.minecraft.isEmpty() && Version(chosen.minecraft) < Version(minecraftOf(m_instance))) {
        notes << tr("Worlds saved with a newer Minecraft can break when an older one opens them: keep the original profile.");
    }
    m_note->setText(notes.join(QStringLiteral("<br><br>")));
    m_note->setVisible(!notes.isEmpty());
}

void VersionUpgradeWindow::runCheck()
{
    if (!m_instance) {
        return;
    }
    targetChanged();
    m_checkedTarget = target();
    m_check = new Check(m_instance, m_checkedTarget, this);
    m_checkButton->setEnabled(false);
    connect(m_check, &Check::status, m_status, &QLabel::setText);
    connect(m_check, &Check::finished, this, [this](bool ok, const QString& error) {
        m_checkButton->setEnabled(true);
        if (!ok) {
            m_status->setText(error);
            return;
        }
        showResults();
    });
    m_check->start();
}

void VersionUpgradeWindow::showResults()
{
    m_results->clear();
    const auto& items = m_check->items();
    const auto targetText = QStringLiteral("%1 %2").arg(loaderName(m_checkedTarget.loader), m_checkedTarget.minecraft);
    struct Group {
        QString title;
        std::function<bool(const Check::Item&)> matches;
        QTreeWidgetItem* item = nullptr;
        int count = 0;
    };
    auto missing = [](const Check::Item& item) {
        return item.outcome == Check::Outcome::Unavailable || item.outcome == Check::Outcome::Unknown;
    };
    QList<Group> groups{
        { tr("Updated to their version for %1").arg(targetText), [](const Check::Item& item) { return item.outcome == Check::Outcome::Update; } },
        { tr("Disabled: no version for %1").arg(targetText),
          [](const Check::Item& item) { return item.kind == Check::Kind::Mod && item.outcome == Check::Outcome::Unavailable; } },
        { tr("Disabled: not found on Modrinth or CurseForge, so they cannot be checked"),
          [](const Check::Item& item) { return item.kind == Check::Kind::Mod && item.outcome == Check::Outcome::Unknown; } },
        { tr("Packs and shaders that may not work (kept enabled)"),
          [missing](const Check::Item& item) { return item.kind != Check::Kind::Mod && missing(item); } },
        { tr("Already compatible"), [](const Check::Item& item) { return item.outcome == Check::Outcome::Compatible; } },
    };
    auto kindName = [](Check::Kind kind) {
        switch (kind) {
            case Check::Kind::Mod:
                return QString();
            case Check::Kind::ResourcePack:
                return tr("resource pack");
            case Check::Kind::ShaderPack:
                return tr("shader pack");
            case Check::Kind::DataPack:
                return tr("data pack");
        }
        return QString();
    };
    for (auto& group : groups) {
        for (const auto& item : items) {
            if (!group.matches(item)) {
                continue;
            }
            if (!group.item) {
                group.item = new QTreeWidgetItem(m_results);
                group.item->setFirstColumnSpanned(true);
                auto font = group.item->font(0);
                font.setBold(true);
                group.item->setFont(0, font);
            }
            QString name = item.name;
            if (const auto kind = kindName(item.kind); !kind.isEmpty()) {
                name = tr("%1 (%2)").arg(name, kind);
            }
            if (!item.enabled) {
                name = tr("%1 (disabled)").arg(name);
            }
            auto* row = new QTreeWidgetItem(group.item, { name, item.oldVersion, item.newVersion });
            row->setToolTip(0, item.name);
            group.count++;
        }
        if (group.item) {
            group.item->setText(0, QStringLiteral("%1 (%2)").arg(group.title).arg(group.count));
            group.item->setExpanded(group.count <= 40);
        }
    }
    const int updates = groups[0].count;
    const int disabled = groups[1].count + groups[2].count;
    m_status->setText(items.isEmpty() ? tr("The profile has no mods, packs or shaders: only Minecraft and the loader change.")
                                      : tr("%n project(s) get a new version", nullptr, updates) + ", " +
                                            tr("%n mod(s) would be disabled", nullptr, disabled) + '.');
    const bool running = m_instance && m_instance->isRunning();
    if (running) {
        m_status->setText(m_status->text() + ' ' + tr("Stop the game to upgrade."));
    }
    m_upgradeButton->setEnabled(!running);
}

void VersionUpgradeWindow::upgrade()
{
    if (!m_instance || !m_check || !(target() == m_checkedTarget)) {
        return;
    }
    const bool copy = m_keepOriginal->isChecked();
    const auto name = m_copyName->text().trimmed();
    if (copy && name.isEmpty()) {
        m_copyName->setFocus();
        return;
    }
    if (!copy) {
        const auto answer = QMessageBox::question(
            this, tr("Upgrade without a copy?"),
            tr("\"%1\" itself is changed: updated mods replace their old files, and its worlds open with the new version. This "
               "cannot be undone.")
                .arg(m_instance->name()),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
        if (answer != QMessageBox::Yes) {
            return;
        }
    }
    auto* instance = m_instance.data();
    const auto chosen = m_checkedTarget;
    emit finished();
    emit upgradeRequested(instance, chosen, copy ? name : QString());
}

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

#include "UpdateChecker.h"

#include <QPointer>

#include <memory>
#include <vector>

#include "Application.h"
#include "GalaxySettings.h"
#include "Version.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/mod/DataPackFolderModel.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/ModFolderModel.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "minecraft/mod/ResourcePackFolderModel.h"
#include "minecraft/mod/ShaderPackFolderModel.h"
#include "ResourceDownloadTask.h"
#include "Json.h"
#include "modplatform/EnsureMetadataTask.h"
#include "modplatform/flame/FlameCheckUpdate.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "modplatform/gravity/GravityAPI.h"
#include "modplatform/modrinth/ModrinthCheckUpdate.h"
#include "settings/SettingsObject.h"
#include "tasks/SequentialTask.h"

namespace {

/** Everything one check needs to stay alive while it runs (Prism's task keeps references to these lists). */
struct Job {
    QPointer<ResourceFolderModel> model;
    QList<Resource::Ptr> keepAlive;  // the model may replace its resources meanwhile; these stay valid
    QList<Resource*> resources;
    std::vector<Version> versions;
    shared_qobject_ptr<CheckUpdateTask> task;
};

}  // namespace

UpdateChecker* UpdateChecker::instance()
{
    static auto* checker = new UpdateChecker();
    return checker;
}

UpdateChecker::UpdateChecker()
{
    // Prism's list pages ask this hook to color resources with updates (see ResourceFolderModel::ProxyModel).
    ResourceFolderModel::s_updateLookup = [](const Resource& resource) { return UpdateChecker::instance()->latestVersionFor(resource); };
    ResourceFolderModel::s_upgradeLookup = [](const Resource& resource) { return UpdateChecker::instance()->isUpgrade(resource); };
}

QString UpdateChecker::keyFor(const QFileInfo& file)
{
    // Includes size and modification time: once a file is updated or replaced, the old result no longer applies.
    return QStringLiteral("%1|%2|%3").arg(file.absoluteFilePath()).arg(file.size()).arg(file.lastModified().toMSecsSinceEpoch());
}

QString UpdateChecker::latestVersionFor(const QFileInfo& file) const
{
    return m_latest.value(keyFor(file));
}

QString UpdateChecker::latestVersionFor(const Resource& resource) const
{
    return latestVersionFor(resource.fileinfo());
}

bool UpdateChecker::isUpgrade(const QFileInfo& file) const
{
    return m_upgrades.contains(keyFor(file));
}

bool UpdateChecker::isUpgrade(const Resource& resource) const
{
    return isUpgrade(resource.fileinfo());
}

QList<UpdateChecker::PendingUpdate> UpdateChecker::updatesFor(const QString& instanceId) const
{
    QList<PendingUpdate> result;
    for (const auto& [key, update] : m_pending.value(instanceId)) {
        // Skip files that were changed, updated or removed since the check.
        if (!update.model || !update.download) {
            continue;
        }
        const auto resource = update.model->find(update.internalId);
        if (resource && keyFor(resource->fileinfo()) == key) {
            result.append(update);
        }
    }
    return result;
}

void UpdateChecker::discardPending(const QString& instanceId)
{
    if (m_pending.remove(instanceId) > 0) {
        emit updatesChanged(instanceId);
    }
}

void UpdateChecker::check(MinecraftInstance* instance, bool force)
{
    if (!instance || !APPLICATION->settings()->get(GalaxySettings::UpdateChecks).toBool() ||
        APPLICATION->settings()->get("ModMetadataDisabled").toBool()) {
        return;
    }
    const QString id = instance->id();
    if (m_running.contains(id)) {
        return;
    }
    if (!force && m_checked.contains(id) && m_checked[id].secsTo(QDateTime::currentDateTimeUtc()) < 30 * 60) {
        return;
    }
    auto* profile = instance->getPackProfile();
    auto minecraft = profile ? profile->getComponent("net.minecraft") : nullptr;
    if (!minecraft || minecraft->getVersion().isEmpty()) {
            return;
    }

    struct Source {
        ResourceFolderModel* model;
        QList<ModPlatform::ModLoaderType> loaders;
    };
    QList<Source> sources;
    sources.append(Source{ instance->loaderModList(), profile->getModLoadersList() });
    sources.append(Source{ instance->resourcePackList(), {} });
    sources.append(Source{ instance->shaderPackList(), {} });
    if (auto* dataPacks = instance->dataPackList()) {
        sources.append(Source{ dataPacks, { ModPlatform::ModLoaderType::DataPack } });
    }

    // Large folders take a while to load (with their Modrinth metadata); checking earlier would find nothing.
    for (const auto& source : sources) {
        if (source.model && source.model->isUpdating()) {
            connect(source.model, &ResourceFolderModel::updateFinished, this,
                    [this, instance = QPointer<MinecraftInstance>(instance), force] { check(instance, force); },
                    Qt::SingleShotConnection);
            return;
        }
    }

    QList<QPointer<ResourceFolderModel>> models;
    for (const auto& source : sources) {
        if (source.model) {
            models.append(source.model);
        }
    }

    auto jobs = std::make_shared<QList<std::shared_ptr<Job>>>();
    auto sequence = makeShared<SequentialTask>(tr("Checking for updates"));
    // Modrinth, Gravity Studios, and CurseForge when it is available: each file is checked where it was installed from.
    QList<ModPlatform::ResourceProvider> providers{ ModPlatform::ResourceProvider::MODRINTH, ModPlatform::ResourceProvider::GRAVITY };
    if (APPLICATION->capabilities() & Application::SupportsFlame) {
        providers.append(ModPlatform::ResourceProvider::FLAME);
    }
    for (const auto& source : sources) {
        if (!source.model) {
            continue;
        }
        for (const auto provider : providers) {
            auto job = std::make_shared<Job>();
            job->model = source.model;
            for (auto* resource : source.model->allResources()) {
                // Files with locked updates (modpack content) are checked too, so their updates show; updating one
                // asks to unlock it first.
                if (!resource || !resource->metadata() || resource->type() == ResourceType::FOLDER ||
                    resource->metadata()->provider != provider) {
                    continue;
                }
                if (auto ptr = source.model->find(resource->internalId())) {
                    job->keepAlive.append(ptr);
                    job->resources.append(ptr.get());
                }
            }
            if (job->resources.isEmpty()) {
                continue;
            }
            job->versions = { Version(minecraft->getVersion()) };
            if (provider == ModPlatform::ResourceProvider::FLAME) {
                job->task.reset(new FlameCheckUpdate(job->resources, job->versions, source.loaders, source.model));
            } else if (provider == ModPlatform::ResourceProvider::GRAVITY) {
                // Gravity Studios' catalogue has Modrinth's shapes (self-updating projects carry no metadata, so never get here).
                job->task.reset(new ModrinthCheckUpdate(job->resources, job->versions, source.loaders, source.model, {}, &GravityAPI::get(),
                                                        ModPlatform::ResourceProvider::GRAVITY));
            } else {
                job->task.reset(new ModrinthCheckUpdate(job->resources, job->versions, source.loaders, source.model));
            }
            sequence->addTask(job->task);
            jobs->append(job);
        }
    }
    if (jobs->isEmpty()) {
        m_checked[id] = QDateTime::currentDateTimeUtc();
        identify(instance, models);
        return;
    }

    m_running.insert(id, std::make_shared<Task::Ptr>(sequence));
    connect(sequence.get(), &Task::finished, this,
            [this, id, jobs, gameVersion = minecraft->getVersion(), models, instance = QPointer<MinecraftInstance>(instance)] {
        // Release the finished task once its signal handlers have returned.
        QMetaObject::invokeMethod(this, [this, id] { m_running.remove(id); }, Qt::QueuedConnection);
        m_checked[id] = QDateTime::currentDateTimeUtc();
        auto& pending = m_pending[id];
        pending.clear();
        for (const auto& job : *jobs) {
            // Forget earlier results for these files, then record the new ones.
            for (auto* resource : job->resources) {
                m_latest.remove(keyFor(resource->fileinfo()));
                m_upgrades.remove(keyFor(resource->fileinfo()));
            }
            for (const auto& update : job->task->getUpdates()) {
                for (auto* resource : job->resources) {
                    const auto meta = resource->metadata();
                    if (meta && (meta->hash == update.oldHash || meta->name == update.name)) {
                        const auto key = keyFor(resource->fileinfo());
                        m_latest.insert(key, update.newVersion);
                        // A file made for other Minecraft versions only (its metadata says which): the newer version
                        // (found for the profile's) is an upgrade. Without that list, it counts as an update.
                        const bool upgrade = !meta->mcVersions.isEmpty() && !meta->mcVersions.contains(gameVersion);
                        if (upgrade) {
                            m_upgrades.insert(key);
                        }
                        // Without a version in the metadata, the version the file declares itself.
                        QString installed = meta->versionNumber;
                        if (const auto* mod = dynamic_cast<const Mod*>(resource); installed.isEmpty() && mod) {
                            installed = mod->details().version;
                        }
                        pending.append({ key, PendingUpdate{ job->model, resource->internalId(), update.name, installed, update.newVersion,
                                                             update.changelog, resource->lockUpdate(), resource->enabled(),
                                                             upgrade, upgrade ? meta->mcVersions : QStringList(), update.download } });
                        break;
                    }
                }
            }
            if (job->model && job->model->rowCount() > 0) {
                // Let open list views recolor their rows.
                emit job->model->dataChanged(job->model->index(0, 0),
                                             job->model->index(job->model->rowCount() - 1, job->model->columnCount() - 1));
            }
        }
        emit updatesChanged(id);
        findUpgrades(id, gameVersion);
        // Then the files installed by hand (once each): identified, they are checked like the rest.
        QMetaObject::invokeMethod(this, [this, instance, models] { identify(instance, models); }, Qt::QueuedConnection);
    });
    sequence->start();
}

void UpdateChecker::identify(MinecraftInstance* instance, const QList<QPointer<ResourceFolderModel>>& models)
{
    if (!instance || m_running.contains(instance->id()) || APPLICATION->settings()->get("ModMetadataDisabled").toBool()) {
        return;
    }
    struct Lookup {
        QList<Resource::Ptr> keepAlive;
        QList<std::pair<QPointer<ResourceFolderModel>, std::shared_ptr<QList<Resource*>>>> missing;  // per folder
        QHash<ResourceFolderModel*, std::shared_ptr<QList<Resource*>>> notOnModrinth;
    };
    auto lookup = std::make_shared<Lookup>();
    for (const auto& model : models) {
        if (!model) {
            continue;
        }
        auto list = std::make_shared<QList<Resource*>>();
        for (auto* resource : model->allResources()) {
            if (!resource || resource->metadata() || resource->type() == ResourceType::FOLDER) {
                continue;
            }
            const auto key = keyFor(resource->fileinfo());
            if (m_identifyTried.contains(key)) {
                continue;
            }
            m_identifyTried.insert(key);
            if (auto ptr = model->find(resource->internalId())) {
                lookup->keepAlive.append(ptr);
                list->append(ptr.get());
            }
        }
        if (!list->isEmpty()) {
            lookup->missing.append({ model, list });
        }
    }
    if (lookup->missing.isEmpty()) {
        return;
    }

    const QString id = instance->id();
    const bool flame = APPLICATION->capabilities() & Application::SupportsFlame;
    auto sequence = makeShared<SequentialTask>(tr("Identifying files"));
    for (const auto& [model, list] : lookup->missing) {
        auto task = makeShared<EnsureMetadataTask>(*list, model->indexDir(), ModPlatform::ResourceProvider::MODRINTH);
        if (task->getHashingTask()) {
            sequence->addTask(task->getHashingTask());  // the task sends the hashes this computes
        }
        if (flame) {
            auto failed = std::make_shared<QList<Resource*>>();
            lookup->notOnModrinth.insert(model.data(), failed);
            connect(task.get(), &EnsureMetadataTask::metadataFailed, this, [failed](Resource* resource) { failed->append(resource); });
        }
        sequence->addTask(task);
    }
    auto holder = std::make_shared<std::vector<Task::Ptr>>();
    holder->push_back(sequence);
    m_running.insert(id, holder);
    auto again = [this, id, instance = QPointer<MinecraftInstance>(instance)] {
        QMetaObject::invokeMethod(
            this,
            [this, id, instance] {
                m_running.remove(id);
                check(instance, true);
            },
            Qt::QueuedConnection);
    };
    connect(sequence.get(), &Task::finished, this, [this, lookup, holder, again] {
        // What Modrinth does not know, CurseForge may.
        auto flameSequence = makeShared<SequentialTask>(tr("Identifying files on CurseForge"));
        int queued = 0;
        for (auto it = lookup->notOnModrinth.begin(); it != lookup->notOnModrinth.end(); ++it) {
            if (it.key() && !it.value()->isEmpty()) {
                auto task = makeShared<EnsureMetadataTask>(*it.value(), it.key()->indexDir(), ModPlatform::ResourceProvider::FLAME);
                if (task->getHashingTask()) {
                    flameSequence->addTask(task->getHashingTask());
                }
                flameSequence->addTask(task);
                queued++;
            }
        }
        if (queued == 0) {
            again();
            return;
        }
        holder->push_back(flameSequence);
        connect(flameSequence.get(), &Task::finished, this, [lookup, again] { again(); });
        flameSequence->start();
    });
    sequence->start();
}

void UpdateChecker::findUpgrades(const QString& instanceId, const QString& gameVersion)
{
    // Modpack imports often record no Minecraft versions for their files: Modrinth knows them from the file's hash.
    QHash<QString, QStringList> keysByHash;  // sha512 -> file keys
    for (const auto& [key, update] : m_pending.value(instanceId)) {
        if (update.upgrade || !update.model) {
            continue;
        }
        const auto resource = update.model->find(update.internalId);
        const auto meta = resource ? resource->metadata() : nullptr;
        if (meta && meta->mcVersions.isEmpty() && meta->provider == ModPlatform::ResourceProvider::MODRINTH && meta->hashFormat == "sha512" &&
            !meta->hash.isEmpty()) {
            keysByHash[meta->hash].append(key);
        }
    }
    if (keysByHash.isEmpty()) {
        return;
    }
    auto [task, response] = ModrinthAPI::currentVersions(keysByHash.keys(), "sha512");
    auto keep = std::make_shared<Task::Ptr>(task);
    connect(task.get(), &Task::finished, this, [this, keep, response, keysByHash, instanceId, gameVersion] {
        QMetaObject::invokeMethod(this, [keep] { keep->reset(); }, Qt::QueuedConnection);
        if (!(*keep)->wasSuccessful()) {
            return;
        }
        auto doc = Json::requireDocument(*response, "UpdateChecker");
        if (!doc) {
            return;
        }
        const auto versions = doc.value().object();
        QSet<QString> upgraded;  // file keys
        QHash<QString, QStringList> madeFor;
        for (auto it = keysByHash.begin(); it != keysByHash.end(); ++it) {
            const auto version = versions.value(it.key()).toObject();
            QStringList games;
            for (const auto& game : version.value("game_versions").toArray()) {
                games << game.toString();
            }
            if (!games.isEmpty() && !games.contains(gameVersion)) {
                for (const auto& key : it.value()) {
                    upgraded.insert(key);
                    madeFor.insert(key, games);
                }
            }
        }
        if (upgraded.isEmpty()) {
            return;
        }
        QSet<ResourceFolderModel*> models;
        for (auto& [key, update] : m_pending[instanceId]) {
            if (upgraded.contains(key)) {
                update.upgrade = true;
                update.oldMinecraft = madeFor.value(key);
                m_upgrades.insert(key);
                if (update.model) {
                    models.insert(update.model.data());
                }
            }
        }
        for (auto* model : models) {
            if (model->rowCount() > 0) {
                emit model->dataChanged(model->index(0, 0), model->index(model->rowCount() - 1, model->columnCount() - 1));
            }
        }
        emit updatesChanged(instanceId);
    });
    task->start();
}

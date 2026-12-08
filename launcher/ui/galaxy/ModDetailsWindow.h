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

#include "CelestialBody.h"
#include "net/NetJob.h"

class GalaxyModal;
class MinecraftInstance;
class ProjectDescriptionPage;

namespace ModPlatform {
struct IndexedPack;
}

/**
 * A mod's (or pack's, or shader's) details in a window over the main window: the project's description from its
 * source platform, the same view as Discover's, beside what is installed (version, file, size, status) and what can
 * be done with it. Without source metadata, the description the file itself declares.
 */
class ModDetailsWindow : public QWidget {
    Q_OBJECT
   public:
    /** Opens the details of @p body; false when there is no main window to open over (the caller shows a dialog). */
    static bool open(MinecraftInstance* instance, const CelestialBody& body);

   private:
    ModDetailsWindow(GalaxyModal* modal, MinecraftInstance* instance, const CelestialBody& body);

    QWidget* buildFacts();
    void loadDescription();
    void showDescription(const ModPlatform::IndexedPack& pack);
    void showLocalDescription(const QString& note);
    /** Closes this window, then runs @p action (it may change or remove the body). */
    void closeThen(const std::function<void()>& action);

    GalaxyModal* m_modal = nullptr;
    QPointer<MinecraftInstance> m_instance;
    CelestialBody m_body;
    ProjectDescriptionPage* m_description = nullptr;
    NetJob::Ptr m_job;
};

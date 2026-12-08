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

#include "minecraft/auth/MinecraftAccount.h"

class GalaxyModal;
class GalaxyNav;
class QHBoxLayout;
class QVBoxLayout;
class QScrollArea;
class SkinManageDialog;

/**
 * Galaxy's Accounts window (Settings › Accounts): the accounts on the left (their Minecraft heads), with adding
 * a Microsoft or an offline account below; on the right, the chosen account (use by default, refresh, remove) and
 * its skins: Prism's skin manager (library, preview, model, cape) embedded and restyled, applied with one button.
 * Every change goes through Prism's AccountList and its dialogs.
 */
class AccountsWindow : public QWidget {
    Q_OBJECT
   public:
    explicit AccountsWindow(QWidget* parent, const QString& accountId = QString());

    /** Shows this account (by internal ID). */
    void showAccount(const QString& accountId);

   private:
    void rebuildNav();
    void rebuildDetails();
    MinecraftAccountPtr account(const QString& accountId) const;
    void addMicrosoft();
    void addOffline();

    GalaxyNav* m_nav = nullptr;
    QScrollArea* m_navScroll = nullptr;
    QVBoxLayout* m_details = nullptr;
    QString m_current;
    QPointer<SkinManageDialog> m_skins;
};

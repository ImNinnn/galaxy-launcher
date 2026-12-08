// SPDX-License-Identifier: GPL-3.0-only
/*
 *  Prism Launcher - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "AboutDialog.h"
#include <QIcon>
#include "Application.h"
#include "BuildConfig.h"
#include "Markdown.h"
#include "StringUtils.h"
#include "ui_AboutDialog.h"
#include "ui/galaxy/GalaxyLook.h"
#include "ui/galaxy/GalaxyModal.h"

#include <algorithm>

#include <net/NetJob.h>

namespace {
QString getCreditsHtml()
{
    QFile dataFile(":/documents/credits.html");
    if (!dataFile.open(QIODevice::ReadOnly)) {
        qWarning() << "Failed to open file" << dataFile.fileName() << "for reading:" << dataFile.errorString();
        return {};
    }
    QString fileContent = QString::fromUtf8(dataFile.readAll());
    dataFile.close();

    // Galaxy Launcher: its own developers first, then Prism Launcher's under their own name.
    return fileContent.arg(QObject::tr("%1 Developers").arg(BuildConfig.LAUNCHER_DISPLAYNAME),
                           QObject::tr("AI disclosure: much of Galaxy Launcher's code and documentation was written by Claude, "
                                       "an AI model made by Anthropic, under ImNinnn's direction and review."),
                           QObject::tr("Prism Launcher Developers"), QObject::tr("MultiMC Developers"), QObject::tr("With special thanks to"));
}

QString getLicenseHtml()
{
    QFile dataFile(":/documents/COPYING.md");
    if (dataFile.open(QIODevice::ReadOnly)) {
        QString output = markdownToHTML(dataFile.readAll());
        dataFile.close();
        return output;
    } else {
        qWarning() << "Failed to open file" << dataFile.fileName() << "for reading:" << dataFile.errorString();
        return QString();
    }
}

}  // namespace

AboutDialog::AboutDialog(QWidget* parent) : QDialog(parent), ui(new Ui::AboutDialog)
{
    ui->setupUi(this);

    // Galaxy: a window of its own, in the look of Galaxy's windows (rounded cards, pill tabs).
    setAttribute(Qt::WA_StyledBackground, true);
    ui->title->setObjectName("galaxyModalTitle");
    ui->versionLabel->setObjectName("galaxyModalSubtitle");
    GalaxyLook::onChange(this, [this] {
        const bool orbit = GalaxyLook::orbit();
        setStyleSheet(GalaxyModal::styleSheet("#AboutDialog") +
                      QStringLiteral("#AboutDialog { background-color: %1; border: none; border-radius: 0px; }"
                                     "#AboutDialog QTabWidget::tab-bar { alignment: center; }"
                                     "#AboutDialog QTextBrowser, #AboutDialog QTextEdit { padding: 10px; }")
                          .arg(orbit ? "#1C1C20" : "#130F2A"));
    });
    GalaxyModal::markUntitledGroups(this);
    resize(std::max(width(), 640), std::max(height(), 620));

    // Galaxy Launcher's own page: its name and logo whatever the theme (Orbit only changes the look).
    QString launcherName = BuildConfig.LAUNCHER_DISPLAYNAME;

    setWindowTitle(tr("About %1").arg(launcherName));

    QString chtml = getCreditsHtml();
    ui->creditsText->setHtml(StringUtils::htmlListPatch(chtml));

    QString lhtml = getLicenseHtml();
    ui->licenseText->setHtml(StringUtils::htmlListPatch(lhtml));

    ui->urlLabel->setOpenExternalLinks(true);

    ui->icon->setPixmap(QIcon(":/" + BuildConfig.LAUNCHER_SVGFILENAME).pixmap(64));
    ui->title->setText(launcherName);

    // Galaxy Launcher: its own version, and the Prism Launcher version it is built on.
    // Prism Launcher's development branch of 13 October 2026 (after 11.0; its version number there, 12.0.0, is not a
    // release).
    ui->versionLabel->setText(tr("%1 (built on Prism Launcher's development version of October 13, 2026)").arg(BuildConfig.GALAXY_VERSION));

    if (!BuildConfig.BUILD_PLATFORM.isEmpty())
        ui->platformLabel->setText(tr("Platform") + ": " + BuildConfig.BUILD_PLATFORM);
    else
        ui->platformLabel->setVisible(false);

    if (!BuildConfig.GIT_COMMIT.isEmpty())
        ui->commitLabel->setText(tr("Commit: %1").arg(BuildConfig.GIT_COMMIT));
    else
        ui->commitLabel->setVisible(false);

    if (!BuildConfig.BUILD_DATE.isEmpty())
        ui->buildDateLabel->setText(tr("Build date: %1").arg(BuildConfig.BUILD_DATE));
    else
        ui->buildDateLabel->setVisible(false);

    if (!BuildConfig.VERSION_CHANNEL.isEmpty())
        ui->channelLabel->setText(tr("Channel") + ": " + BuildConfig.VERSION_CHANNEL);
    else
        ui->channelLabel->setVisible(false);

    // Galaxy Launcher's repository, and Prism Launcher's.
    const QString galaxyGit = QStringLiteral("https://github.com/%1").arg(BuildConfig.GALAXY_RELEASES_REPO);
    ui->urlLabel->setText(QStringLiteral("<html><head/><body><p><a href=\"%1\">%1</a><br/>%3 <a href=\"%2\">%2</a></p></body></html>")
                              .arg(galaxyGit, BuildConfig.LAUNCHER_GIT, tr("Built on")));

    ui->copyLabel->setText(BuildConfig.LAUNCHER_COPYRIGHT);

    connect(ui->closeButton, &QPushButton::clicked, this, &AboutDialog::close);

    connect(ui->aboutQt, &QPushButton::clicked, APPLICATION, &QApplication::aboutQt);
}

AboutDialog::~AboutDialog()
{
    delete ui;
}

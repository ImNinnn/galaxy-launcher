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

#include "ModDetailsWindow.h"

#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QUrl>
#include <QVBoxLayout>

#include "Application.h"
#include "DesktopServices.h"
#include "Markdown.h"
#include "StringUtils.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/mod/Mod.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "modplatform/ModIndex.h"
#include "modplatform/flame/FlameAPI.h"
#include "modplatform/gravity/GravityAPI.h"
#include "modplatform/modrinth/ModrinthAPI.h"
#include "settings/SettingsObject.h"
#include "ui/galaxy/GalaxyModal.h"
#include "ui/galaxy/ModCategories.h"
#include "ui/galaxy/ProjectActions.h"
#include "ui/widgets/ProjectDescriptionPage.h"

namespace {

const ResourceAPI* apiFor(int source)
{
    switch (static_cast<ModPlatform::ResourceProvider>(source)) {
        case ModPlatform::ResourceProvider::MODRINTH:
            return &ModrinthAPI::get();
        case ModPlatform::ResourceProvider::FLAME:
            return &FlameAPI::get();
        case ModPlatform::ResourceProvider::GRAVITY:
            return &GravityAPI::get();
    }
    return nullptr;
}

/** The installed file's own icon (mods only), if it has one. */
QIcon bodyIcon(const CelestialBody& body)
{
    auto* model = body.model.data();
    if (!model || body.kind != CelestialBody::Kind::Mod) {
        return {};
    }
    for (int row = 0; row < model->size(); row++) {
        if (model->at(row).internalId() == body.internalId) {
            if (const auto* mod = dynamic_cast<const Mod*>(&model->at(row))) {
                const auto pixmap = mod->icon(QSize(40, 40), Qt::KeepAspectRatio);
                return pixmap.isNull() ? QIcon() : QIcon(pixmap);
            }
        }
    }
    return {};
}

}  // namespace

bool ModDetailsWindow::open(MinecraftInstance* instance, const CelestialBody& body)
{
    auto* window = GalaxyModal::mainWindow();
    if (!window || !window->isVisible()) {
        return false;
    }
    auto* modal = new GalaxyModal(window, body.name, GalaxyModal::mainWindowTopInset());
    modal->setMaximumCardSize(QSize(1100, 760));
    new ModDetailsWindow(modal, instance, body);
    connect(modal, &GalaxyModal::closeRequested, modal, &GalaxyModal::dismiss);
    modal->open();
    return true;
}

ModDetailsWindow::ModDetailsWindow(GalaxyModal* modal, MinecraftInstance* instance, const CelestialBody& body)
    : QWidget(modal->body()), m_modal(modal), m_instance(instance), m_body(body)
{
    QStringList subtitle{ CelestialBody::kindName(body.kind) };
    if (!body.version.isEmpty()) {
        subtitle << body.version;
    }
    subtitle << (body.hasMetadata ? body.provider : tr("Local file"));
    if (!body.enabled) {
        subtitle << tr("Disabled");
    }
    modal->setSubtitle(subtitle.join(QStringLiteral(" · ")));
    modal->setIcon(bodyIcon(body));

    auto* layout = new QHBoxLayout(modal->body());
    layout->setContentsMargins(24, 16, 20, 18);
    layout->setSpacing(18);

    // Left: the project's description, as Discover shows it.
    m_description = new ProjectDescriptionPage(this);
    m_description->setObjectName("galaxyModDescription");
    m_description->setOpenExternalLinks(false);
    m_description->setOpenLinks(false);
    m_description->setMetaEntry(QStringLiteral("GalaxyDetails"));
    connect(m_description, &QTextBrowser::anchorClicked, this, [](const QUrl& url) { DesktopServices::openUrl(url); });
    layout->addWidget(m_description, 1);

    // Right: what is installed, and what can be done with it.
    auto* facts = buildFacts();
    facts->setFixedWidth(320);
    layout->addWidget(facts);

    loadDescription();
}

QWidget* ModDetailsWindow::buildFacts()
{
    auto* scroll = new QScrollArea(this);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* column = new QWidget(scroll);
    scroll->setWidget(column);
    auto* layout = new QVBoxLayout(column);
    layout->setContentsMargins(0, 0, 4, 0);
    layout->setSpacing(12);

    auto* box = new QGroupBox(tr("Installed"), column);
    auto* form = new QFormLayout(box);
    form->setLabelAlignment(Qt::AlignLeft);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    auto add = [box, form](const QString& label, const QString& value) {
        if (value.isEmpty()) {
            return;
        }
        auto* field = new QLabel(value, box);
        field->setWordWrap(true);
        field->setTextFormat(Qt::PlainText);
        field->setTextInteractionFlags(Qt::TextSelectableByMouse);
        auto* name = new QLabel(label, box);
        name->setObjectName("galaxyModalSubtitle");
        form->addRow(name, field);
    };
    const auto& body = m_body;
    if (body.kind == CelestialBody::Kind::BaseGame) {
        add(tr("Minecraft"), body.version);
        add(tr("Mod loader"), body.description.isEmpty() ? tr("None (vanilla)") : body.description);
        add(tr("Game folder"), body.filePath);
    } else {
        add(tr("Version"), body.version.isEmpty() ? tr("Unknown") : body.version);
        add(tr("Authors"), body.authors.join(", "));
        if (body.kind == CelestialBody::Kind::Mod) {
            add(tr("Category"), ModCategories::kindName(body.modKind));
        }
        add(tr("Source"), body.hasMetadata ? body.provider : tr("Local file (no source platform metadata)"));
        add(tr("File"), body.fileName);
        add(tr("Size"), body.bytes >= 0 ? StringUtils::humanReadableFileSize(static_cast<double>(body.bytes), true) : tr("Unknown"));
        add(tr("Status"), body.enabled ? tr("Enabled") : tr("Disabled"));
        if (body.upgradeAvailable) {
            add(tr("Upgrade"), tr("%1 is available, made for this Minecraft version").arg(body.latestVersion));
        } else if (body.updateAvailable) {
            add(tr("Update"), tr("%1 is available").arg(body.latestVersion));
        }
        add(tr("Problems"), body.issues.join('\n'));
    }
    layout->addWidget(box);

    auto* actions = new QGroupBox(tr("Actions"), column);
    auto* buttons = new QVBoxLayout(actions);
    buttons->setSpacing(6);
    auto addButton = [actions, buttons](const QString& text, bool primary = false) {
        auto* button = new QPushButton(text, actions);
        button->setCursor(Qt::PointingHandCursor);
        if (primary) {
            button->setDefault(true);
        }
        buttons->addWidget(button);
        return button;
    };
    auto* parent = GalaxyModal::mainWindow();
    if (body.updateAvailable && body.kind != CelestialBody::Kind::BaseGame) {
        connect(addButton((body.upgradeAvailable ? tr("Upgrade to %1…") : tr("Update to %1…")).arg(body.latestVersion), true), &QPushButton::clicked, this, [this, parent] {
            closeThen([parent, instance = m_instance, body = m_body] { ProjectActions::update(parent, instance, body); });
        });
    }
    if (!body.projectUrl.isEmpty()) {
        connect(addButton(tr("Open on %1").arg(body.provider)), &QPushButton::clicked, this,
                [url = body.projectUrl] { DesktopServices::openUrl(QUrl(url)); });
    } else if (!body.homepage.isEmpty()) {
        connect(addButton(tr("Open the declared homepage")), &QPushButton::clicked, this,
                [url = body.homepage] { DesktopServices::openUrl(QUrl(url)); });
    }
    if (body.kind == CelestialBody::Kind::BaseGame) {
        connect(addButton(tr("Edit versions…")), &QPushButton::clicked, this, [this] {
            closeThen([instance = m_instance] {
                if (instance) {
                    APPLICATION->showInstanceWindow(instance, "version");
                }
            });
        });
    } else {
        auto* change = addButton(tr("Change version…"));
        change->setEnabled(body.hasMetadata && !APPLICATION->settings()->get("ModMetadataDisabled").toBool());
        connect(change, &QPushButton::clicked, this, [this, parent] {
            closeThen([parent, instance = m_instance, body = m_body] { ProjectActions::changeVersion(parent, instance, body); });
        });
        connect(addButton(body.enabled ? tr("Disable") : tr("Enable")), &QPushButton::clicked, this, [this, parent] {
            closeThen([parent, instance = m_instance, body = m_body] { ProjectActions::toggleEnabled(parent, instance, body); });
        });
    }
    connect(addButton(tr("Show in folder")), &QPushButton::clicked, this, [body] {
        DesktopServices::openPath(body.kind == CelestialBody::Kind::BaseGame ? body.filePath : QFileInfo(body.filePath).absolutePath(), true);
    });
    if (body.kind != CelestialBody::Kind::BaseGame) {
        auto* remove = addButton(tr("Delete…"));
        remove->setProperty("danger", true);
        connect(remove, &QPushButton::clicked, this, [this, parent] {
            closeThen([parent, instance = m_instance, body = m_body] { ProjectActions::remove(parent, instance, body); });
        });
    }
    layout->addWidget(actions);
    layout->addStretch(1);
    return scroll;
}

void ModDetailsWindow::closeThen(const std::function<void()>& action)
{
    m_modal->dismiss();
    QMetaObject::invokeMethod(APPLICATION, action, Qt::QueuedConnection);
}

void ModDetailsWindow::loadDescription()
{
    const auto* api = apiFor(m_body.source);
    if (m_body.kind == CelestialBody::Kind::BaseGame) {
        showLocalDescription(QString());
        return;
    }
    if (!api || m_body.projectId.isEmpty()) {
        showLocalDescription(tr("This file has no source platform metadata: this is the description it declares itself."));
        return;
    }
    m_description->setHtml(QStringLiteral("<p>%1</p>").arg(tr("Loading the description from %1…").arg(m_body.provider.toHtmlEscaped())));
    auto [job, response] = api->getProjectTask(m_body.projectId, true, false);
    m_job = job;
    QPointer<ModDetailsWindow> self(this);
    connect(job.get(), &NetJob::succeeded, this, [self, response] {
        if (self) {
            self->showDescription(*response);
        }
    });
    connect(job.get(), &NetJob::failed, this, [self](const QString& reason) {
        if (self) {
            self->showLocalDescription(tr("Couldn't load the description from %1 (%2). This is the description the file declares.")
                                           .arg(self->m_body.provider, reason));
        }
    });
    job->start();
}

void ModDetailsWindow::showDescription(const ModPlatform::IndexedPack& pack)
{
    // The same text as Discover's description (ResourcePage::updateUi).
    QString text = pack.websiteUrl.isEmpty() ? pack.name.toHtmlEscaped()
                                             : QStringLiteral("<a href=\"%1\">%2</a>").arg(pack.websiteUrl, pack.name.toHtmlEscaped());
    if (!pack.authors.empty()) {
        QStringList authors;
        for (const auto& author : pack.authors) {
            authors << (author.url.isEmpty() ? author.name : QStringLiteral("<a href=\"%1\">%2</a>").arg(author.url, author.name));
        }
        text += "<br>" + tr(" by ") + authors.join(", ");
    }
    if (pack.extraDataLoaded) {
        const auto& extra = pack.extraData;
        if (extra.status == "archived") {
            text += "<br><br>" + tr("<b>This project has been archived. It will not receive any further updates unless the author decides "
                                    "to unarchive the project.</b>");
        }
        if (!extra.donate.isEmpty()) {
            QStringList donates;
            for (const auto& donate : extra.donate) {
                donates << QStringLiteral("<a href=\"%1\">%2</a>").arg(donate.url, donate.platform);
            }
            text += "<br><br>" + tr("Donate information: ") + donates.join(", ");
        }
        const std::pair<QString, QString> links[] = {
            { tr("Issues"), extra.issuesUrl }, { tr("Wiki"), extra.wikiUrl }, { tr("Source code"), extra.sourceUrl }, { tr("Discord"), extra.discordUrl }
        };
        QString external;
        for (const auto& [label, url] : links) {
            if (!url.isEmpty()) {
                external += QStringLiteral("- %1: <a href=\"%2\">%2</a><br>").arg(label, url);
            }
        }
        if (!external.isEmpty()) {
            text += "<br><br>" + tr("External links:") + "<br>" + external;
        }
    }
    text += "<hr>";
    m_description->flush();
    m_description->setHtml(StringUtils::htmlListPatch(text + (pack.extraData.body.isEmpty() ? pack.description.toHtmlEscaped()
                                                                                            : markdownToHTML(pack.extraData.body))));
}

void ModDetailsWindow::showLocalDescription(const QString& note)
{
    QString text = QStringLiteral("<b>%1</b>").arg(m_body.name.toHtmlEscaped());
    if (!m_body.authors.isEmpty()) {
        text += "<br>" + tr(" by ") + m_body.authors.join(", ").toHtmlEscaped();
    }
    if (!note.isEmpty()) {
        text += QStringLiteral("<br><br><i>%1</i>").arg(note.toHtmlEscaped());
    }
    text += "<hr>";
    if (m_body.kind == CelestialBody::Kind::BaseGame) {
        text += tr("Minecraft %1, the profile's game. Mods orbit it; resource packs and shaders are installed alongside.")
                    .arg(m_body.version.toHtmlEscaped());
    } else {
        text += m_body.description.isEmpty() ? tr("No description.") : m_body.description.toHtmlEscaped().replace('\n', "<br>");
    }
    m_description->flush();
    m_description->setHtml(text);
}

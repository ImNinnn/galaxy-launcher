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

#include "GalaxySearchBar.h"

#include "UpdatesDialog.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLinearGradient>
#include <QPainter>
#include <QPushButton>
#include <QResizeEvent>
#include <QStyleOptionToolButton>
#include <QStylePainter>
#include <QToolButton>
#include "GalaxyLook.h"

namespace {

QColor updateRed()
{
    return GalaxyLook::orbit() ? QColor(0xFF, 0x6E, 0x6E) : QColor(0xF8, 0x51, 0x49);
}

QColor upgradeGreen()
{
    return GalaxyLook::orbit() ? GalaxyLook::Orbit::Green : QColor(0x3F, 0xB9, 0x50);
}

/** The icon's shape, filled with a brush. */
QPixmap tinted(const QPixmap& source, const QBrush& brush)
{
    QPixmap out(source.size());
    out.setDevicePixelRatio(source.devicePixelRatio());
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.drawPixmap(0, 0, source);
    p.setCompositionMode(QPainter::CompositionMode_SourceIn);
    p.fillRect(QRectF(QPointF(0, 0), source.deviceIndependentSize()), brush);
    return out;
}

/**
 * The updates button: its label in colored parts (red updates, green upgrades) and its icon red, green, or red to green
 * when there are both. The plain text stays set, so the size and the accessible text are the usual ones.
 */
class UpdatesButton : public QToolButton {
   public:
    using QToolButton::QToolButton;

    struct Part {
        QString text;
        QColor color;
    };
    void setParts(const QList<Part>& parts, bool updates, bool upgrades)
    {
        m_parts = parts;
        m_hasUpdates = updates;
        m_hasUpgrades = upgrades;
        QString plain;
        for (const auto& part : parts) {
            plain += part.text;
        }
        setText(plain);
        update();
    }

   protected:
    void paintEvent(QPaintEvent*) override
    {
        QStylePainter p(this);
        QStyleOptionToolButton option;
        initStyleOption(&option);
        option.text.clear();
        option.icon = QIcon();
        p.drawComplexControl(QStyle::CC_ToolButton, option);

        const QFontMetrics metrics(font());
        int textWidth = 0;
        for (const auto& part : m_parts) {
            textWidth += metrics.horizontalAdvance(part.text);
        }
        const QSize size = iconSize();
        const int gap = m_parts.isEmpty() ? 0 : 4;
        int x = (width() - (size.width() + gap + textWidth)) / 2;
        const QRect iconRect(QPoint(x, (height() - size.height()) / 2), size);
        QPixmap pixmap = icon().pixmap(size, devicePixelRatioF(), isEnabled() ? QIcon::Normal : QIcon::Disabled);
        if (m_hasUpdates && m_hasUpgrades) {
            QLinearGradient gradient(0, 0, pixmap.deviceIndependentSize().width(), 0);
            gradient.setColorAt(0.15, updateRed());
            gradient.setColorAt(0.85, upgradeGreen());
            pixmap = tinted(pixmap, gradient);
        } else if (m_hasUpgrades) {
            pixmap = tinted(pixmap, upgradeGreen());
        }
        p.drawPixmap(iconRect, pixmap);
        x += size.width() + gap;
        for (const auto& part : m_parts) {
            const int w = metrics.horizontalAdvance(part.text);
            p.setPen(part.color);
            p.drawText(QRect(x, 0, w + 1, height()), Qt::AlignLeft | Qt::AlignVCenter, part.text);
            x += w;
        }
    }

   private:
    QList<Part> m_parts;
    bool m_hasUpdates = false;
    bool m_hasUpgrades = false;
};

}  // namespace

GalaxySearchBar::GalaxySearchBar(QWidget* parent) : QWidget(parent)
{
    setObjectName("galaxySearchBar");
    setAttribute(Qt::WA_StyledBackground);

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(12, 8, 12, 8);
    layout->setSpacing(8);

    m_edit = new QLineEdit(this);
    m_edit->setObjectName("galaxySearchEdit");
    m_edit->setClearButtonEnabled(true);
    m_edit->setAccessibleName(tr("Search installed content"));
    m_edit->setToolTip(tr("Highlights matching installed content. Enter jumps to the next match."));

    m_matches = new QLabel(this);
    m_matches->setObjectName("galaxyHint");
    m_matches->setMinimumWidth(80);

    m_add = new QPushButton(tr("Add content"), this);
    m_add->setObjectName("galaxyPrimaryButton");
    m_add->setIcon(QIcon::fromTheme("new"));
    m_add->setToolTip(tr("Browse Modrinth and CurseForge and install mods, resource packs, shaders and data packs"));
    m_add->setAccessibleName(tr("Add content"));

    m_updates = new UpdatesButton(this);
    m_updates->setObjectName("galaxyUpdatesButton");
    m_updates->setIcon(UpdatesDialog::icon());
    m_updates->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    GalaxyLook::bindIcon(m_add, "plus", Qt::white);
    GalaxyLook::bindIcon(m_updates, "update", GalaxyLook::Orbit::Red);
    GalaxyLook::onChange(m_updates, [this] {
        m_updates->setStyleSheet(QStringLiteral("QToolButton#galaxyUpdatesButton { color: %1; font-weight: 600; }")
                                     .arg(updateRed().name()));
        setUpdateCount(m_updateCount, m_upgradeCount);  // the colors of the label's parts
        if (m_viewToggle) {
            setListView(m_list);
        }
    });
    m_updates->hide();

    m_viewToggle = new QToolButton(this);
    m_viewToggle->setObjectName("galaxyViewToggle");
    m_viewToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);

    layout->addWidget(m_edit, 1);
    layout->addWidget(m_matches);
    layout->addWidget(m_updates);
    layout->addStretch();
    layout->addWidget(m_add);
    layout->addSpacing(8);
    layout->addWidget(m_viewToggle);

    connect(m_edit, &QLineEdit::textChanged, this, &GalaxySearchBar::filterChanged);
    connect(m_edit, &QLineEdit::returnPressed, this, &GalaxySearchBar::nextMatchRequested);
    connect(m_add, &QPushButton::clicked, this, &GalaxySearchBar::addContentRequested);
    connect(m_viewToggle, &QToolButton::clicked, this, &GalaxySearchBar::viewToggleRequested);
    connect(m_updates, &QToolButton::clicked, this, &GalaxySearchBar::updatesRequested);

    setMatchCount(-1);
    updatePlaceholder();
    setListView(false);
}

void GalaxySearchBar::setMatchCount(int matches)
{
    if (matches < 0 || m_edit->text().trimmed().isEmpty()) {
        m_matches->clear();
        return;
    }
    m_matches->setText(matches == 0 ? tr("No matches") : tr("%n match(es)", "", matches));
}

void GalaxySearchBar::setUpdateCount(int updates, int upgrades)
{
    m_updateCount = updates;
    m_upgradeCount = upgrades;
    m_updates->setVisible(updates + upgrades > 0);
    const QString updatesText = updates == 1 ? tr("1 update") : tr("%1 updates").arg(updates);
    const QString upgradesText = upgrades == 1 ? tr("1 upgrade") : tr("%1 upgrades").arg(upgrades);
    const QString separator = tr(" & ");
    QList<UpdatesButton::Part> parts;
    if (updates > 0) {
        parts.append({ updatesText, updateRed() });
    }
    if (updates > 0 && upgrades > 0) {
        parts.append({ separator, GalaxyLook::orbit() ? GalaxyLook::Orbit::Muted : QColor(200, 196, 220) });
    }
    if (upgrades > 0) {
        parts.append({ upgradesText, upgradeGreen() });
    }
    QString label;
    for (const auto& part : parts) {
        label += part.text;
    }
    static_cast<UpdatesButton*>(m_updates)->setParts(m_compact ? QList<UpdatesButton::Part>() : parts, updates > 0, upgrades > 0);
    QString tooltip = tr("%1 available in this profile: review and install them").arg(label);
    if (upgrades > 0) {
        tooltip += '\n' + tr("Upgrades replace files left over from an older Minecraft version with their version for this one.");
    }
    m_updates->setToolTip(tooltip);
    m_updates->setAccessibleName(tr("%1 available").arg(label));
}

void GalaxySearchBar::setScope(bool insideSystem)
{
    m_insideSystem = insideSystem;
    updatePlaceholder();
}

void GalaxySearchBar::updatePlaceholder()
{
    if (m_compact) {
        m_edit->setPlaceholderText(tr("Search installed content…"));
    } else if (m_insideSystem) {
        m_edit->setPlaceholderText(tr("Search this profile's mods, packs and shaders…"));
    } else {
        m_edit->setPlaceholderText(tr("Search profiles and installed mods, packs and shaders…"));
    }
}

void GalaxySearchBar::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    const bool compact = event->size().width() < 820;
    if (compact == m_compact) {
        return;
    }
    m_compact = compact;
    // Narrow windows keep the search field usable; the buttons keep their tooltips and accessible names.
    m_add->setText(compact ? QString() : tr("Add content"));
    setUpdateCount(m_updateCount, m_upgradeCount);
    updatePlaceholder();
    setListView(m_list);
}

void GalaxySearchBar::setListView(bool list)
{
    m_list = list;
    // Label the destination, with text, so the button does not rely on its icon.
    m_viewToggle->setToolButtonStyle(m_compact ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    m_viewToggle->setAccessibleName(list ? tr("Galaxy view") : tr("List view"));
    m_viewToggle->setText(list ? tr("Galaxy view") : tr("List view"));
    m_viewToggle->setIcon(GalaxyLook::icon(QIcon::fromTheme(list ? "viewfolder" : "notes"), list ? "orbit" : "list"));
    m_viewToggle->setToolTip(list ? tr("Switch to the interactive galaxy") : tr("Switch to a conventional list of profiles and content"));
    // The list view has its own per-page filters.
    m_edit->setVisible(!list);
    m_matches->setVisible(!list);
}

void GalaxySearchBar::focusSearch()
{
    m_edit->setFocus(Qt::ShortcutFocusReason);
    m_edit->selectAll();
}

QString GalaxySearchBar::text() const
{
    return m_edit->text();
}

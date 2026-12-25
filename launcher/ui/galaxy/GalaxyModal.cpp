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

#include "GalaxyModal.h"

#include <QApplication>
#include <QButtonGroup>
#include <QDialog>
#include <QEvent>
#include <QFrame>
#include <QGroupBox>
#include <QStyle>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QShortcut>
#include <QToolButton>
#include <QVBoxLayout>
#include <QFile>
#include <QVariantAnimation>

#include <algorithm>

#include "Application.h"
#include "settings/SettingsObject.h"
#include "ui/galaxy/GalaxyLook.h"
#include "ui/galaxy/GalaxySettings.h"
#include "ui/pages/BasePage.h"
#include "ui/widgets/PageContainer.h"

namespace {

QPointer<QWidget> s_mainWindow;
std::function<int()> s_topInset;

bool reducedMotion()
{
    return APPLICATION->settings()->get(GalaxySettings::ReducedMotion).toBool();
}

/** The colors of the card for the current look. */
struct Colors {
    QString card, border, raised, raisedBorder, input, inputBorder, focus, button, buttonHover, buttonBorder, text, muted, faint, accent,
        accentText, hover, radius, smallRadius, switchPrefix, headingFont;
};

Colors colors()
{
    if (GalaxyLook::orbit()) {
        return { .card = "#1C1C20",
                 .border = "#0A0A0C",
                 .raised = "#23232A",
                 .raisedBorder = "#0A0A0C",
                 .input = "#141416",
                 .inputBorder = "#2E2E35",
                 .focus = "#FF2626",
                 .button = "#34343C",
                 .buttonHover = "#45454F",
                 .buttonBorder = "#0A0A0C",
                 .text = "#ECECEF",
                 .muted = "#A3A3AD",
                 .faint = "#6F6F7A",
                 .accent = "#C21E1E",
                 .accentText = "#FFFFFF",
                 .hover = "#2B2B31",
                 .radius = "0px",
                 .smallRadius = "0px",
                 .switchPrefix = "orbit-",
                 .headingFont = "font-family: 'Silkscreen'; font-size: 16px; font-weight: normal;" };
    }
    return { .card = "#130F2A",
             .border = "#2C2358",
             .raised = "#1A1538",
             .raisedBorder = "#2A2152",
             .input = "#0F0C22",
             .inputBorder = "#2E2557",
             .focus = "#7C4DFF",
             .button = "#251D4D",
             .buttonHover = "#30265F",
             .buttonBorder = "#3A2E6B",
             .text = "#ECE9FF",
             .muted = "#B8B2D9",
             .faint = "#8A84AE",
             .accent = "#7C4DFF",
             .accentText = "#FFFFFF",
             .hover = "rgba(124, 77, 255, 0.16)",
             .radius = "12px",
             .smallRadius = "8px",
             .switchPrefix = "",
             .headingFont = "font-size: 15px; font-weight: 600;" };
}

}  // namespace

QString GalaxyModal::styleSheet(const QString& scope)
{
    const auto c = colors();
    QString css = QStringLiteral(R"(
#galaxyModalCard { background-color: @card; border: @cardBorder; border-radius: @bigRadius; }
#galaxyModalCard QLabel#galaxyModalTitle { color: @text; @titleFont background: transparent; }
#galaxyModalCard QToolButton#galaxyModalClose { background-color: @button; border: 1px solid @buttonBorder; border-radius: @closeRadius;
    min-width: 30px; max-width: 30px; min-height: 30px; max-height: 30px; }
#galaxyModalCard QToolButton#galaxyModalClose:hover { background-color: @buttonHover; }
#galaxyModalCard QFrame#galaxyModalRule { background-color: @border; max-height: 1px; min-height: 1px; border: none; }
#galaxyModalCard QWidget#galaxyNav { background: transparent; }
#galaxyModalCard QLabel#galaxyNavHeading { color: @faint; font-size: 11px; font-weight: 700; letter-spacing: 1px; padding: 12px 10px 4px 10px; background: transparent; }
#galaxyModalCard QToolButton#galaxyNavEntry { color: @muted; background: transparent; border: none; border-radius: @smallRadius;
    padding: 7px 10px; text-align: left; font-size: 14px; }
#galaxyModalCard QToolButton#galaxyNavEntry:hover { background-color: @hover; color: @text; }
#galaxyModalCard QToolButton#galaxyNavEntry:checked { background-color: @accent; color: @accentText; font-weight: 600; }
#galaxyModalCard QLabel#galaxyModalSubtitle { color: @muted; font-size: 13px; background: transparent; }
#galaxyModalCard QPushButton#galaxyModalAction { background-color: @accent; color: @accentText; border: none; border-radius: @pillRadius; padding: 7px 18px; font-weight: 600; font-size: 14px; }
#galaxyModalCard QPushButton#galaxyModalAction:hover { background-color: @focus; }
#galaxyModalCard QPushButton#galaxyModalAction[stop="true"] { background-color: #D23A5A; }
#galaxyModalCard QPushButton#galaxySourcePill { background: transparent; border: 1px solid @inputBorder; border-radius: @pillRadius; padding: 5px 14px; color: @muted; }
#galaxyModalCard QPushButton#galaxySourcePill:hover { background-color: @hover; color: @text; }
#galaxyModalCard QPushButton#galaxySourcePill:checked { background-color: @accent; border-color: @accent; color: @accentText; }
#galaxyModalCard QLabel#galaxyNavFooter { color: @faint; font-size: 12px; padding: 8px 10px; background: transparent; }

#galaxyModalCard QWidget { color: @text; }
#galaxyModalCard QScrollArea, #galaxyModalCard QScrollArea > QWidget > QWidget, #galaxyModalCard QStackedWidget, #galaxyModalCard QTabWidget > QWidget { background: transparent; }
#galaxyModalCard QGroupBox { background-color: @raised; border: 1px solid @raisedBorder; border-radius: @radius; margin-top: 34px; padding: 12px 12px 10px 12px; @headingFont }
#galaxyModalCard QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left; left: 2px; top: 4px; padding: 0 0 8px 0; color: @text; }
#galaxyModalCard QGroupBox[galaxyUntitled="true"] { margin-top: 10px; }
#galaxyModalCard QGroupBox QGroupBox { background: transparent; border: none; margin-top: 26px; padding: 0px; font-size: 13px; font-weight: 600; }
#galaxyModalCard QGroupBox QGroupBox::title { top: 2px; padding: 0 0 4px 0; color: @muted; }
#galaxyModalCard QGroupBox QGroupBox[galaxyUntitled="true"] { margin-top: 0px; }
#galaxyModalCard QGroupBox::indicator { width: 36px; height: 20px; border: none; background: transparent; image: url(:/galaxy/@switchswitch-off.svg); }
#galaxyModalCard QGroupBox::indicator:checked { image: url(:/galaxy/@switchswitch-on.svg); }
#galaxyModalCard QCheckBox { spacing: 10px; padding: 3px 0; background: transparent; }
#galaxyModalCard QCheckBox::indicator { width: 36px; height: 20px; border: none; background: transparent; image: url(:/galaxy/@switchswitch-off.svg); }
#galaxyModalCard QCheckBox::indicator:checked { image: url(:/galaxy/@switchswitch-on.svg); }
#galaxyModalCard QCheckBox::indicator:disabled { image: url(:/galaxy/@switchswitch-off-disabled.svg); }
#galaxyModalCard QCheckBox::indicator:checked:disabled { image: url(:/galaxy/@switchswitch-on-disabled.svg); }
#galaxyModalCard QRadioButton { spacing: 8px; padding: 3px 0; background: transparent; }
#galaxyModalCard QLabel { background: transparent; }
#galaxyModalCard QLineEdit, #galaxyModalCard QSpinBox, #galaxyModalCard QDoubleSpinBox, #galaxyModalCard QComboBox, #galaxyModalCard QPlainTextEdit,
#galaxyModalCard QTextEdit, #galaxyModalCard QKeySequenceEdit {
    background-color: @input; border: 1px solid @inputBorder; border-radius: @smallRadius; padding: 5px 9px; min-height: 20px;
    selection-background-color: @accent; }
#galaxyModalCard QLineEdit:focus, #galaxyModalCard QSpinBox:focus, #galaxyModalCard QDoubleSpinBox:focus, #galaxyModalCard QComboBox:focus,
#galaxyModalCard QPlainTextEdit:focus, #galaxyModalCard QTextEdit:focus { border-color: @focus; }
#galaxyModalCard QLineEdit:disabled, #galaxyModalCard QSpinBox:disabled, #galaxyModalCard QComboBox:disabled { color: @faint; }
#galaxyModalCard QComboBox::drop-down { border: none; width: 24px; }
#galaxyModalCard QComboBox::down-arrow { image: url(:/galaxy/chevron-down.svg); width: 12px; height: 12px; }
#galaxyModalCard QSpinBox::up-button, #galaxyModalCard QSpinBox::down-button, #galaxyModalCard QDoubleSpinBox::up-button,
#galaxyModalCard QDoubleSpinBox::down-button { width: 0px; border: none; }
#galaxyModalCard QPushButton { background-color: @button; border: 1px solid @buttonBorder; border-radius: @smallRadius; padding: 6px 14px; min-height: 18px; }
#galaxyModalCard QPushButton:hover { background-color: @buttonHover; }
#galaxyModalCard QPushButton:pressed, #galaxyModalCard QPushButton:checked { background-color: @accent; color: @accentText; border-color: @accent; }
#galaxyModalCard QPushButton:disabled { color: @faint; }
#galaxyModalCard QPushButton[danger="true"] { color: #FF8A9B; }
#galaxyModalCard QPushButton[danger="true"]:hover { background-color: #5A1F35; color: #FFFFFF; }
#galaxyModalCard QPushButton:default { background-color: @accent; color: @accentText; border-color: @accent; }
#galaxyModalCard QToolButton { border-radius: @smallRadius; }
#galaxyModalCard QListView, #galaxyModalCard QTreeView, #galaxyModalCard QTableView, #galaxyModalCard QListWidget, #galaxyModalCard QTreeWidget {
    background-color: @input; border: 1px solid @inputBorder; border-radius: @radius; padding: 4px; alternate-background-color: @raised; }
#galaxyModalCard QHeaderView::section { background-color: @raised; color: @muted; border: none; border-bottom: 1px solid @inputBorder; padding: 6px 8px; font-weight: 600; }
#galaxyModalCard QTabWidget::pane { border: none; top: 0px; }
#galaxyModalCard QTabBar::tab { background: transparent; color: @muted; border: none; border-radius: @smallRadius; padding: 6px 14px; margin: 0 4px 8px 0; }
#galaxyModalCard QTabBar::tab:hover { background-color: @hover; color: @text; }
#galaxyModalCard QTabBar::tab:selected { background-color: @accent; color: @accentText; font-weight: 600; }
#galaxyModalCard QSlider::groove:horizontal { height: 6px; background: @input; border: 1px solid @inputBorder; border-radius: 3px; }
#galaxyModalCard QSlider::sub-page:horizontal { background: @accent; border-radius: 3px; }
#galaxyModalCard QSlider::handle:horizontal { width: 16px; height: 16px; margin: -6px 0; border-radius: @handleRadius; background: @text; }
#galaxyModalCard QToolBar { background: transparent; border: none; spacing: 4px; }
#galaxyModalCard QToolBar QToolButton { color: @muted; background: transparent; border: 1px solid transparent; border-radius: @smallRadius; padding: 5px 10px; }
#galaxyModalCard QToolBar QToolButton:hover { background-color: @hover; color: @text; border-color: @inputBorder; }
#galaxyModalCard QToolBar QToolButton:pressed { background-color: @accent; color: @accentText; }
#galaxyModalCard QToolBar QToolButton:disabled { color: @faint; }
)");
    const bool orbit = GalaxyLook::orbit();
    css.replace("@cardBorder", orbit ? QStringLiteral("2px solid #0A0A0C") : QStringLiteral("1px solid #2C2358"));
    css.replace("@bigRadius", orbit ? QStringLiteral("0px") : QStringLiteral("18px"));
    css.replace("@pillRadius", orbit ? QStringLiteral("0px") : QStringLiteral("16px"));
    css.replace("@closeRadius", orbit ? QStringLiteral("0px") : QStringLiteral("15px"));
    css.replace("@handleRadius", orbit ? QStringLiteral("0px") : QStringLiteral("8px"));
    css.replace("@titleFont", orbit ? QStringLiteral("font-family: 'Silkscreen'; font-size: 24px;") : QStringLiteral("font-size: 21px; font-weight: 700;"));
    css.replace("@headingFont", c.headingFont);
    css.replace("@switch", c.switchPrefix);
    css.replace("@card", c.card);
    css.replace("@raisedBorder", c.raisedBorder);
    css.replace("@raised", c.raised);
    css.replace("@inputBorder", c.inputBorder);
    css.replace("@input", c.input);
    css.replace("@focus", c.focus);
    css.replace("@buttonHover", c.buttonHover);
    css.replace("@buttonBorder", c.buttonBorder);
    css.replace("@button", c.button);
    css.replace("@border", c.border);
    css.replace("@text", c.text);
    css.replace("@muted", c.muted);
    css.replace("@faint", c.faint);
    css.replace("@accentText", c.accentText);
    css.replace("@accent", c.accent);
    css.replace("@hover", c.hover);
    css.replace("@smallRadius", c.smallRadius);
    css.replace("@radius", c.radius);
    css.replace("#galaxyModalCard", scope);
    return css;
}

double GalaxyModal::residentMiB()
{
    QFile status(QStringLiteral("/proc/self/status"));
    if (!status.open(QIODevice::ReadOnly)) {
        return 0;
    }
    for (const auto& line : status.readAll().split('\n')) {
        if (line.startsWith("VmRSS:")) {
            return line.mid(6).trimmed().split(' ').value(0).toDouble() / 1024;
        }
    }
    return 0;
}

void GalaxyModal::markUntitledGroups(QWidget* root)
{
    // Prism's pages use untitled group boxes as plain frames: they get no room for a heading.
    for (auto* box : root->findChildren<QGroupBox*>()) {
        const bool untitled = box->title().isEmpty();
        if (box->property("galaxyUntitled").toBool() != untitled) {
            box->setProperty("galaxyUntitled", untitled);
            box->style()->unpolish(box);
            box->style()->polish(box);
        }
    }
}

void GalaxyModal::setMainWindow(QWidget* window, std::function<int()> topInset)
{
    s_mainWindow = window;
    s_topInset = std::move(topInset);
}

QWidget* GalaxyModal::mainWindow()
{
    return s_mainWindow;
}

int GalaxyModal::mainWindowTopInset()
{
    return s_topInset ? s_topInset() : 0;
}

bool GalaxyModal::host(QDialog* dialog, const QString& title, const QSize& maxCard)
{
    auto* window = s_mainWindow.data();
    if (!dialog || !window || !window->isVisible() || QApplication::activeModalWidget()) {
        return false;
    }
    // Over the whole window, top bar included: the caller may wait for the dialog (exec()), so nothing else in the
    // main window should be usable meanwhile.
    auto* modal = new GalaxyModal(window, title.isEmpty() ? dialog->windowTitle() : title, 0);
    const QSize before = dialog->size();
    auto* layout = new QVBoxLayout(modal->body());
    layout->setContentsMargins(20, 12, 20, 16);
    QPointer<QWidget> owner = dialog->parentWidget();
    const auto flags = dialog->windowFlags();
    dialog->setParent(modal->body(), Qt::Widget);
    layout->addWidget(dialog);
    // Measured in the card's style (larger fields and buttons than the plain theme), then the card fits it.
    dialog->ensurePolished();
    if (dialog->layout()) {
        dialog->layout()->invalidate();
        dialog->layout()->activate();
    }
    const QSize wanted = before.expandedTo(dialog->sizeHint()).expandedTo(dialog->minimumSizeHint()).expandedTo(dialog->minimumSize());
    modal->setMaximumCardSize(maxCard.isValid() ? maxCard
                                                : QSize(std::clamp(wanted.width() + 56, 480, 1180), std::clamp(wanted.height() + 120, 260, 860)));
    QPointer<QDialog> guarded(dialog);
    connect(modal, &GalaxyModal::closeRequested, dialog, &QDialog::reject);
    connect(dialog, &QDialog::finished, modal, [modal, guarded, owner, flags] {
        if (guarded && guarded->parentWidget() == modal->body()) {
            // Give it back hidden: the caller may still read it, keep it (and show it again), or delete it.
            guarded->hide();
            modal->body()->layout()->removeWidget(guarded);
            guarded->setParent(owner, flags);
        }
        modal->dismiss();
    });
    connect(dialog, &QObject::destroyed, modal, &GalaxyModal::dismiss);
    modal->open();
    return true;
}

GalaxyModal::GalaxyModal(QWidget* window, const QString& title, int topInset) : QWidget(window), m_topInset(topInset)
{
    m_createdTimer.start();
    setObjectName("galaxyModal");
    setAttribute(Qt::WA_DeleteOnClose, false);
    setFocusPolicy(Qt::StrongFocus);

    m_card = new QFrame(this);
    m_card->setObjectName("galaxyModalCard");
    m_card->setAttribute(Qt::WA_StyledBackground, true);
    auto* layout = new QVBoxLayout(m_card);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto* header = new QHBoxLayout;
    m_header = header;
    header->setContentsMargins(24, 16, 18, 14);
    header->setSpacing(12);
    m_icon = new QLabel(m_card);
    m_icon->setFixedSize(40, 40);
    m_icon->hide();
    header->addWidget(m_icon);
    auto* titles = new QVBoxLayout;
    titles->setSpacing(0);
    m_title = new QLabel(title, m_card);
    m_title->setObjectName("galaxyModalTitle");
    titles->addWidget(m_title);
    m_subtitle = new QLabel(m_card);
    m_subtitle->setObjectName("galaxyModalSubtitle");
    m_subtitle->hide();
    titles->addWidget(m_subtitle);
    header->addLayout(titles, 1);
    auto* close = new QToolButton(m_card);
    close->setObjectName("galaxyModalClose");
    close->setToolTip(tr("Close (Esc)"));
    close->setAccessibleName(tr("Close"));
    close->setCursor(Qt::PointingHandCursor);
    m_close = close;
    header->addWidget(close, 0, Qt::AlignVCenter);
    layout->addLayout(header);

    auto* rule = new QFrame(m_card);
    rule->setObjectName("galaxyModalRule");
    layout->addWidget(rule);

    m_body = new QWidget(m_card);
    m_body->setObjectName("galaxyModalBody");
    layout->addWidget(m_body, 1);

    connect(close, &QToolButton::clicked, this, &GalaxyModal::closeRequested);
    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, this, &GalaxyModal::closeRequested);

    m_fadeAnimation = new QVariantAnimation(this);
    m_fadeAnimation->setDuration(160);
    m_fadeAnimation->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_fadeAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        m_fade = value.toReal();
        // The card rises a little as it appears.
        place();
        update();
    });

    applyLook();
    connect(GalaxyLook::notifier(), &GalaxyLook::Notifier::changed, this, [this] {
        if (isVisible()) {
            applyLook();
        } else {
            m_lookOutdated = true;  // a kept, hidden window restyles (or is rebuilt by its owner) when it opens again
        }
    });
    window->installEventFilter(this);
    m_card->installEventFilter(this);
    hide();
}

void GalaxyModal::applyLook()
{
    m_card->setStyleSheet(styleSheet());
    if (GalaxyLook::orbit()) {
        static_cast<QToolButton*>(m_close)->setIcon(GalaxyLook::pixelIcon("close"));
    } else {
        // A plain drawn cross: Prism's status icon is a colored circle.
        QPixmap cross(32, 32);
        cross.fill(Qt::transparent);
        QPainter p(&cross);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(QPen(QColor(0xEC, 0xE9, 0xFF), 2.6, Qt::SolidLine, Qt::RoundCap));
        p.drawLine(QPointF(10, 10), QPointF(22, 22));
        p.drawLine(QPointF(22, 10), QPointF(10, 22));
        p.end();
        static_cast<QToolButton*>(m_close)->setIcon(QIcon(cross));
    }
    static_cast<QToolButton*>(m_close)->setIconSize(QSize(16, 16));
}

void GalaxyModal::setTitle(const QString& title)
{
    m_title->setText(title);
}

void GalaxyModal::setSubtitle(const QString& subtitle)
{
    m_subtitle->setText(subtitle);
    m_subtitle->setVisible(!subtitle.isEmpty());
}

void GalaxyModal::setIcon(const QIcon& icon)
{
    m_icon->setPixmap(icon.pixmap(QSize(40, 40), devicePixelRatioF()));
    m_icon->setVisible(!icon.isNull());
}

void GalaxyModal::addHeaderWidget(QWidget* widget)
{
    widget->setParent(m_card);
    m_header->insertWidget(m_header->count() - 1, widget, 0, Qt::AlignVCenter);
}

void GalaxyModal::setMaximumCardSize(const QSize& size)
{
    m_maxCard = size;
    place();
}

void GalaxyModal::setTopInset(int inset)
{
    m_topInset = inset;
    place();
}

void GalaxyModal::open()
{
    m_openTimer.start();
    m_waitingFirstFrame = true;
    if (m_lookOutdated) {
        m_lookOutdated = false;
        applyLook();
    }
    markUntitledGroups(m_card);
    place();
    show();
    raise();
    setFocus(Qt::OtherFocusReason);
    if (reducedMotion()) {
        m_fade = 1;
        place();
    } else {
        m_fadeAnimation->stop();
        m_fadeAnimation->setStartValue(0.0);
        m_fadeAnimation->setEndValue(1.0);
        m_fadeAnimation->start();
    }
}

void GalaxyModal::dismiss()
{
    hide();
    if (parentWidget()) {
        parentWidget()->removeEventFilter(this);
    }
    deleteLater();
}

void GalaxyModal::conceal()
{
    m_fadeAnimation->stop();
    m_waitingFirstFrame = false;
    hide();
}

void GalaxyModal::place()
{
    auto* window = parentWidget();
    if (!window) {
        return;
    }
    setGeometry(0, m_topInset, window->width(), std::max(0, window->height() - m_topInset));
    const int margin = width() < 900 ? 12 : 32;
    const QSize card(std::min(m_maxCard.width(), width() - 2 * margin), std::min(m_maxCard.height(), height() - 2 * margin));
    const int rise = qRound((1 - m_fade) * 14);
    m_card->setGeometry((width() - card.width()) / 2, (height() - card.height()) / 2 + rise, card.width(), card.height());
}

bool GalaxyModal::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == parentWidget() && event->type() == QEvent::Resize) {
        place();
    }
    if (watched == m_card && event->type() == QEvent::Paint && m_waitingFirstFrame) {
        m_waitingFirstFrame = false;
        static const bool report = qEnvironmentVariableIsSet("GALAXY_DEV_SNAPSHOTS");
        if (report) {
            qInfo().noquote() << QStringLiteral("Galaxy: window \"%1\" first frame %2 ms after open (%3 ms after creation), memory %4 MiB")
                                     .arg(m_title->text())
                                     .arg(m_openTimer.elapsed())
                                     .arg(m_createdTimer.elapsed())
                                     .arg(residentMiB(), 0, 'f', 1);
        }
    }
    return QWidget::eventFilter(watched, event);
}

void GalaxyModal::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
}

void GalaxyModal::paintEvent(QPaintEvent*)
{
    QPainter p(this);
    QColor dim = GalaxyLook::orbit() ? QColor(0, 0, 0) : QColor(6, 4, 18);
    dim.setAlphaF(0.62 * m_fade);
    p.fillRect(rect(), dim);
}

void GalaxyModal::mousePressEvent(QMouseEvent* event)
{
    if (!m_card->geometry().contains(event->position().toPoint())) {
        emit closeRequested();
        return;
    }
    QWidget::mousePressEvent(event);
}

GalaxyNav::GalaxyNav(QWidget* parent) : QWidget(parent)
{
    setObjectName("galaxyNav");
    m_layout = new QVBoxLayout(this);
    m_layout->setContentsMargins(12, 4, 12, 12);
    m_layout->setSpacing(2);
    m_group = new QButtonGroup(this);
    m_group->setExclusive(true);
}

void GalaxyNav::addSection(const QString& heading)
{
    auto* label = new QLabel(heading.toUpper(), this);
    label->setObjectName("galaxyNavHeading");
    m_layout->addWidget(label);
}

void GalaxyNav::addEntry(const QString& id, const QIcon& icon, const QString& text)
{
    auto* button = new QToolButton(this);
    button->setObjectName("galaxyNavEntry");
    button->setText(QStringLiteral("  ") + text);  // room between the icon and the text
    button->setIcon(icon);
    button->setIconSize(QSize(18, 18));
    button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    button->setCheckable(true);
    button->setCursor(Qt::PointingHandCursor);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    button->setMinimumWidth(190);
    m_group->addButton(button);
    m_entries.insert(id, button);
    m_layout->addWidget(button);
    connect(button, &QToolButton::clicked, this, [this, id] {
        m_current = id;
        emit activated(id);
    });
}

void GalaxyNav::addStretch()
{
    m_layout->addStretch(1);
}

void GalaxyNav::addFooter(QWidget* widget)
{
    widget->setParent(this);
    m_layout->addWidget(widget);
}

void GalaxyNav::setCurrent(const QString& id)
{
    if (auto* button = m_entries.value(id)) {
        button->setChecked(true);
        m_current = id;
    }
}

namespace GalaxyPages {

GalaxyNav* attach(GalaxyModal* modal, PageContainer* container, const QList<Section>& sections, QWidget* footer, QWidget* content)
{
    auto* body = modal->body();
    auto* layout = new QHBoxLayout(body);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto* navScroll = new QScrollArea(body);
    navScroll->setFrameShape(QFrame::NoFrame);
    navScroll->setWidgetResizable(true);
    navScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    navScroll->setFixedWidth(232);
    auto* nav = new GalaxyNav(navScroll);
    navScroll->setWidget(nav);
    layout->addWidget(navScroll);

    auto* divider = new QFrame(body);
    divider->setObjectName("galaxyModalRule");
    divider->setFixedWidth(1);
    divider->setStyleSheet(QStringLiteral("max-height: 16777215px;"));
    layout->addWidget(divider);

    auto* holder = new QWidget(body);
    auto* contentLayout = new QVBoxLayout(holder);
    contentLayout->setContentsMargins(20, 8, 16, 12);
    contentLayout->addWidget(content ? content : container);
    layout->addWidget(holder, 1);
    container->hidePageList();
    container->hideHeader();
    GalaxyModal::markUntitledGroups(container);

    QHash<QString, BasePage*> pages;
    for (auto* page : container->getPages()) {
        if (page->shouldDisplay()) {
            pages.insert(page->id(), page);
        }
    }
    QStringList placed;
    auto addSection = [&](const QString& heading, const QStringList& ids) {
        bool any = false;
        for (const auto& id : ids) {
            if (auto* page = pages.value(id)) {
                if (!any) {
                    nav->addSection(heading);
                    any = true;
                }
                nav->addEntry(id, page->icon(), page->displayName());
                placed << id;
            }
        }
    };
    for (const auto& section : sections) {
        addSection(section.heading, section.pages);
    }
    QStringList rest;
    for (auto* page : container->getPages()) {
        if (pages.contains(page->id()) && !placed.contains(page->id())) {
            rest << page->id();
        }
    }
    addSection(QObject::tr("More"), rest);
    nav->addStretch();
    if (footer) {
        nav->addFooter(footer);
    }

    QObject::connect(nav, &GalaxyNav::activated, container, [container](const QString& id) { container->selectPage(id); });
    QObject::connect(container, &PageContainer::selectedPageChanged, nav, [nav](BasePage*, BasePage* selected) {
        if (selected) {
            nav->setCurrent(selected->id());
        }
    });
    if (auto* selected = container->selectedPage()) {
        nav->setCurrent(selected->id());
    }
    return nav;
}

}  // namespace GalaxyPages

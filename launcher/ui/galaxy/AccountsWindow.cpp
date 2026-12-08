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

#include "AccountsWindow.h"

#include <algorithm>

#include <QDialogButtonBox>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

#include "Application.h"
#include "minecraft/auth/AccountList.h"
#include "ui/dialogs/ChooseOfflineNameDialog.h"
#include "ui/dialogs/CustomMessageBox.h"
#include "ui/dialogs/MSALoginDialog.h"
#include "ui/dialogs/skins/SkinManageDialog.h"
#include "ui/galaxy/GalaxyModal.h"
#include "ui/galaxy/MicrosoftLoginSetup.h"
#include "ui/galaxy/Notifications.h"

namespace {

QString stateText(const MinecraftAccountPtr& account)
{
    if (account->accountType() == AccountType::Offline) {
        return QObject::tr("Offline account");
    }
    switch (account->accountState()) {
        case AccountState::Online:
            return QObject::tr("Microsoft account · signed in");
        case AccountState::Working:
            return QObject::tr("Microsoft account · signing in…");
        case AccountState::Errored:
            return QObject::tr("Microsoft account · the last sign-in failed (Refresh tries again)");
        case AccountState::Expired:
            return QObject::tr("Microsoft account · expired: sign in again with Refresh");
        case AccountState::Gone:
            return QObject::tr("Microsoft account · no longer exists");
        case AccountState::Disabled:
            return QObject::tr("Microsoft account · disabled");
        default:
            return QObject::tr("Microsoft account");
    }
}

QIcon faceIcon(const MinecraftAccountPtr& account)
{
    const auto face = account->getFace(32, 32);
    return face.isNull() ? QIcon::fromTheme("noaccount") : QIcon(face);
}

}  // namespace

AccountsWindow::AccountsWindow(QWidget* parent, const QString& accountId) : QWidget(parent)
{
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_navScroll = new QScrollArea(this);
    m_navScroll->setFrameShape(QFrame::NoFrame);
    m_navScroll->setWidgetResizable(true);
    m_navScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_navScroll->setFixedWidth(240);
    layout->addWidget(m_navScroll);

    auto* divider = new QFrame(this);
    divider->setObjectName("galaxyModalRule");
    divider->setFixedWidth(1);
    divider->setStyleSheet(QStringLiteral("max-height: 16777215px;"));
    layout->addWidget(divider);

    auto* details = new QWidget(this);
    m_details = new QVBoxLayout(details);
    m_details->setContentsMargins(24, 16, 24, 18);
    m_details->setSpacing(14);
    layout->addWidget(details, 1);

    auto* accounts = APPLICATION->accounts();
    m_current = accountId;
    if (m_current.isEmpty()) {
        if (auto def = accounts->defaultAccount()) {
            m_current = def->internalId();
        } else if (accounts->count() > 0) {
            m_current = accounts->at(0)->internalId();
        }
    }
    // Names, heads and states change while signing in: the list and the details follow.
    auto refresh = [this] {
        if (!account(m_current) && APPLICATION->accounts()->count() > 0) {
            m_current = APPLICATION->accounts()->at(0)->internalId();
        }
        rebuildNav();
        rebuildDetails();
    };
    connect(accounts, &AccountList::listChanged, this, refresh);
    connect(accounts, &AccountList::defaultAccountChanged, this, refresh);
    connect(accounts, &AccountList::listActivityChanged, this, [this] { rebuildNav(); });
    rebuildNav();
    rebuildDetails();
}

MinecraftAccountPtr AccountsWindow::account(const QString& accountId) const
{
    auto* accounts = APPLICATION->accounts();
    for (int i = 0; i < accounts->count(); i++) {
        if (accounts->at(i)->internalId() == accountId) {
            return accounts->at(i);
        }
    }
    return nullptr;
}

void AccountsWindow::rebuildNav()
{
    auto* nav = new GalaxyNav;
    auto* accounts = APPLICATION->accounts();
    const auto def = accounts->defaultAccount();
    if (accounts->count() > 0) {
        nav->addSection(tr("Your accounts"));
    }
    for (int i = 0; i < accounts->count(); i++) {
        const auto acc = accounts->at(i);
        auto name = acc->profileName().isEmpty() ? tr("(no Minecraft profile)") : acc->profileName();
        if (def && def->internalId() == acc->internalId()) {
            name += QStringLiteral("  ★");
        }
        nav->addEntry(acc->internalId(), faceIcon(acc), name);
    }
    nav->addSection(tr("Add an account"));
    nav->addEntry("add-microsoft", QIcon::fromTheme("accounts"), tr("Microsoft account"));
    nav->addEntry("add-offline", QIcon::fromTheme("noaccount"), tr("Offline account"));
    nav->addStretch();
    nav->setCurrent(m_current);
    connect(nav, &GalaxyNav::activated, this, [this, nav](const QString& id) {
        if (id == "add-microsoft") {
            nav->setCurrent(m_current);
            addMicrosoft();
        } else if (id == "add-offline") {
            nav->setCurrent(m_current);
            addOffline();
        } else {
            showAccount(id);
        }
    });
    m_navScroll->setWidget(nav);  // deletes the previous list
    m_nav = nav;
}

void AccountsWindow::showAccount(const QString& accountId)
{
    if (accountId == m_current) {
        return;
    }
    m_current = accountId;
    if (m_nav) {
        m_nav->setCurrent(m_current);
    }
    rebuildDetails();
}

void AccountsWindow::rebuildDetails()
{
    while (auto* item = m_details->takeAt(0)) {
        if (auto* widget = item->widget()) {
            widget->deleteLater();
        }
        delete item;
    }
    const auto acc = account(m_current);
    if (!acc) {
        auto* empty = new QLabel(tr("<b>No account yet.</b><br>Add a Microsoft account that owns Minecraft to play online and change "
                                    "your skin; offline accounts play without signing in."),
                                 this);
        empty->setWordWrap(true);
        m_details->addWidget(empty);
        m_details->addStretch(1);
        return;
    }
    auto* accounts = APPLICATION->accounts();
    const bool busy = acc->isActive();
    const bool online = acc->accountType() != AccountType::Offline;

    // Header: the head, the name, the state, and what can be done with it.
    auto* header = new QWidget(this);
    auto* headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(0, 0, 0, 0);
    headerLayout->setSpacing(14);
    auto* face = new QLabel(header);
    face->setPixmap(acc->getFace(56, 56));
    face->setFixedSize(56, 56);
    headerLayout->addWidget(face);
    auto* names = new QVBoxLayout;
    names->setSpacing(2);
    auto* name = new QLabel(acc->profileName().isEmpty() ? tr("(no Minecraft profile)") : acc->profileName(), header);
    name->setStyleSheet(QStringLiteral("font-size: 19px; font-weight: 700;"));
    names->addWidget(name);
    auto* state = new QLabel(stateText(acc), header);
    state->setObjectName("galaxyModalSubtitle");
    state->setWordWrap(true);
    names->addWidget(state);
    // The actions go under the name: beside it there is not enough room once Settings' navigation is on the left.
    auto* actionsRow = new QHBoxLayout;
    actionsRow->setContentsMargins(0, 6, 0, 0);
    actionsRow->setSpacing(6);
    names->addLayout(actionsRow);
    headerLayout->addLayout(names, 1);

    const auto def = accounts->defaultAccount();
    const bool isDefault = def && def->internalId() == acc->internalId();
    auto* makeDefault = new QPushButton(isDefault ? tr("Default account") : tr("Use by default"), header);
    makeDefault->setEnabled(!isDefault && !busy);
    makeDefault->setToolTip(tr("Profiles launch with the default account unless they choose another"));
    connect(makeDefault, &QPushButton::clicked, this, [acc] { APPLICATION->accounts()->setDefaultAccount(acc); });
    actionsRow->addWidget(makeDefault);
    if (online) {
        auto* refresh = new QPushButton(tr("Refresh"), header);
        refresh->setEnabled(!busy);
        refresh->setToolTip(tr("Sign in again to check the account"));
        connect(refresh, &QPushButton::clicked, this, [acc] { APPLICATION->accounts()->requestRefresh(acc->internalId()); });
        actionsRow->addWidget(refresh);
    }
    auto* remove = new QPushButton(tr("Remove"), header);
    remove->setEnabled(!busy);
    connect(remove, &QPushButton::clicked, this, [this, acc] {
        const auto answer = CustomMessageBox::selectable(this, tr("Remove account?"),
                                                         tr("Remove %1 from Galaxy Launcher? You can add it again later.").arg(acc->profileName()),
                                                         QMessageBox::Question, QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
                                ->exec();
        if (answer != QMessageBox::Yes) {
            return;
        }
        auto* list = APPLICATION->accounts();
        for (int i = 0; i < list->count(); i++) {
            if (list->at(i)->internalId() == acc->internalId()) {
                list->removeAccount(list->index(i, 0));
                break;
            }
        }
    });
    actionsRow->addWidget(remove);
    actionsRow->addStretch(1);
    m_details->addWidget(header);

    // Skins.
    auto* skinBox = new QGroupBox(tr("Skin"), this);
    auto* skinLayout = new QVBoxLayout(skinBox);
    skinLayout->setContentsMargins(10, 10, 10, 10);
    if (!online) {
        auto* note = new QLabel(tr("Skins belong to Microsoft accounts: an offline account plays with Minecraft's default skins."), skinBox);
        note->setWordWrap(true);
        note->setObjectName("galaxyModalSubtitle");
        skinLayout->addWidget(note);
        m_details->addWidget(skinBox);
        m_details->addStretch(1);
        return;
    }
    if (busy) {
        auto* note = new QLabel(tr("Signing in… the skins show once the account is ready."), skinBox);
        note->setObjectName("galaxyModalSubtitle");
        skinLayout->addWidget(note);
        m_details->addWidget(skinBox);
        m_details->addStretch(1);
        return;
    }
    // Prism's skin manager, embedded: its library, preview, model and cape; "Apply skin" uploads the selection.
    auto* skins = new SkinManageDialog(skinBox, acc);
    skins->setWindowFlags(Qt::Widget);
    skins->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    skins->setMinimumSize(0, 0);
    if (auto* buttons = skins->findChild<QDialogButtonBox*>()) {
        if (auto* ok = buttons->button(QDialogButtonBox::Ok)) {
            ok->setText(tr("Apply skin"));
            ok->setDefault(true);
        }
        if (auto* cancel = buttons->button(QDialogButtonBox::Cancel)) {
            cancel->hide();
        }
    }
    // Clearer wording for the skin library's buttons, and larger skins.
    const std::pair<const char*, QString> labels[] = { { "openDirBtn", tr("Open folder") },   { "resetBtn", tr("Reset to default") },
                                                       { "urlBtn", tr("From link") },         { "userBtn", tr("From player") },
                                                       { "fileBtn", tr("From file…") } };
    for (const auto& [object, text] : labels) {
        if (auto* button = skins->findChild<QPushButton*>(object)) {
            button->setText(text);
        }
    }
    if (auto* line = skins->findChild<QLineEdit*>("urlLine")) {
        line->setPlaceholderText(tr("Skin link or player name"));
        line->setMinimumWidth(200);
    }
    // Prism puts all seven controls in one row, too wide for this window: the library's buttons and "Apply skin" on
    // one row, importing from a link or a player on a second.
    if (auto* row = skins->findChild<QHBoxLayout*>("buttonsHLayout")) {
        auto* parentLayout = qobject_cast<QBoxLayout*>(row->parent());
        auto take = [skins](const char* name) { return skins->findChild<QWidget*>(name); };
        QWidget* first[] = { take("openDirBtn"), take("resetBtn"), take("fileBtn") };
        QWidget* second[] = { take("urlLine"), take("urlBtn"), take("userBtn") };
        auto* buttonBox = skins->findChild<QDialogButtonBox*>("buttonBox");
        if (parentLayout && buttonBox && std::all_of(std::begin(first), std::end(first), [](QWidget* w) { return w; }) &&
            std::all_of(std::begin(second), std::end(second), [](QWidget* w) { return w; })) {
            while (auto* item = row->takeAt(0)) {
                delete item;  // the widgets stay; only the layout items go
            }
            for (auto* widget : first) {
                row->addWidget(widget);
            }
            row->addStretch(1);
            row->addWidget(buttonBox);
            auto* importRow = new QHBoxLayout;
            importRow->setSpacing(6);
            importRow->addWidget(second[0], 1);
            importRow->addWidget(second[1]);
            importRow->addWidget(second[2]);
            parentLayout->insertLayout(parentLayout->indexOf(row) + 1, importRow);
        }
    }
    if (auto* library = skins->findChild<QListView*>("listView")) {
        library->setIconSize(QSize(72, 72));
        library->setGridSize(QSize(112, 112));
        library->setSpacing(6);
    }
    connect(skins, &QDialog::finished, this, [this, acc](int result) {
        if (result == QDialog::Accepted) {
            Notifications::instance()->post(Notifications::Kind::Success, tr("Skin changed"),
                                            tr("%1 wears the new skin in game.").arg(acc->profileName()));
        }
        // The dialog hid itself: a fresh one shows the account as it is now.
        QTimer::singleShot(0, this, [this] { rebuildDetails(); });
    });
    skinLayout->addWidget(skins);
    skins->show();
    m_skins = skins;
    m_details->addWidget(skinBox, 1);
}

void AccountsWindow::addMicrosoft()
{
    if (!MicrosoftLoginSetup::ensureClientId(this)) {
        return;
    }
    auto* accounts = APPLICATION->accounts();
    if (auto acc = MSALoginDialog::newAccount(this)) {
        accounts->addAccount(acc);
        if (accounts->count() == 1) {
            accounts->setDefaultAccount(acc);
        }
        m_current = acc->internalId();
        rebuildNav();
        rebuildDetails();
    }
}

void AccountsWindow::addOffline()
{
    auto* accounts = APPLICATION->accounts();
    if (!accounts->anyAccountIsValid()) {
        QMessageBox::warning(this, tr("Offline account"),
                             tr("Add a Microsoft account that owns Minecraft first: offline accounts are for players who own the game."));
        return;
    }
    ChooseOfflineNameDialog dialog(tr("The name the offline account plays with:"), this);
    GalaxyModal::host(&dialog);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    if (const auto acc = MinecraftAccount::createOffline(dialog.getUsername())) {
        acc->login()->start();  // finishes at once
        accounts->addAccount(acc);
        if (accounts->count() == 1) {
            accounts->setDefaultAccount(acc);
        }
        m_current = acc->internalId();
        rebuildNav();
        rebuildDetails();
    }
}

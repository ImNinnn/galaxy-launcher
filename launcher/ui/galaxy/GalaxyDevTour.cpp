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

#include "GalaxyDevTour.h"

#include <QAbstractButton>
#include <QApplication>
#include <QCryptographicHash>
#include <QListView>
#include <QDir>
#include <QElapsedTimer>
#include <QTreeWidget>
#include <QFile>
#include <QFrame>
#include <QLineF>
#include <QListView>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QNetworkReply>
#include <QPushButton>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTimer>
#include <QTreeView>
#include <QUrlQuery>

#include <functional>
#include <memory>

#include "Application.h"
#include "meta/Index.h"
#include "ui/widgets/CheckComboBox.h"
#include "meta/VersionList.h"
#include "BuildConfig.h"
#include "DiscoverWindow.h"
#include "GalaxySettings.h"
#include "GalaxySidebar.h"
#include "GalaxyView.h"
#include "ui/dialogs/MSALoginDialog.h"
#include "MicrosoftLoginSetup.h"
#include "Notifications.h"
#include "ProfileOrganizer.h"
#include "ProjectActions.h"
#include "GalaxyLook.h"
#include "GalaxyTopBar.h"
#include "UpdateChecker.h"
#include "minecraft/mod/ModFolderModel.h"
#include "minecraft/mod/ShaderPackFolderModel.h"
#include "minecraft/PackProfile.h"
#include <QLabel>
#include "InstanceList.h"
#include "launch/LaunchTask.h"
#include "launch/LogModel.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/auth/AccountData.h"
#include "minecraft/auth/steps/MSAStep.h"
#include "settings/SettingsObject.h"
#include "ui/themes/ThemeManager.h"
#include "ui/MainWindow.h"
#include <QComboBox>
#include "ui/galaxy/GalaxyModal.h"
#include "ui/galaxy/GalaxySearchBar.h"
#include "ui/galaxy/VersionUpgrade.h"
#include "ui/galaxy/SystemContent.h"
#include "ui/InstanceWindow.h"
#include "ui/galaxy/NewProfileWindow.h"
#include "ui/galaxy/AccountsWindow.h"
#include "ui/pages/instance/ExternalResourcesPage.h"
#include "ui/dialogs/AboutDialog.h"
#include "ui/dialogs/ChooseOfflineNameDialog.h"
#include "ui/dialogs/ProgressDialog.h"
#include "ui/dialogs/ResourceDownloadDialog.h"
#include "ui/pages/modplatform/ResourceModel.h"
#include "ui/pages/modplatform/ResourcePage.h"

namespace {

struct Step {
    int delay;
    std::function<void()> action;
    QString shot;
};

void click(QWidget* widget, QPointF at)
{
    QMouseEvent press(QEvent::MouseButtonPress, at, widget->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent release(QEvent::MouseButtonRelease, at, widget->mapToGlobal(at), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(widget, &press);
    QApplication::sendEvent(widget, &release);
}

/** Captures the dialog or menu that the action opens (they block), then dismisses it. */
void captureBlocking(const QString& file, const std::function<void()>& open)
{
    // Windows over the main window do not block: wait for the capture, so the next one cannot pick this window.
    auto done = std::make_shared<bool>(false);
    QTimer::singleShot(900, qApp, [file, done] {
        *done = true;
        QWidget* shown = QApplication::activePopupWidget();
        if (!shown) {
            shown = QApplication::activeModalWidget();
        }
        if (!shown) {
            // A window over the main window (GalaxyModal, including Prism dialogs it hosts): the whole main window,
            // then close the topmost one (the last created).
            if (auto* main = GalaxyModal::mainWindow()) {
                GalaxyModal* top = nullptr;
                for (auto* modal : main->findChildren<GalaxyModal*>()) {
                    if (modal->isVisible()) {
                        top = modal;
                    }
                }
                if (top) {
                    main->grab().save(file);
                    emit top->closeRequested();
                    return;
                }
            }
            qWarning() << "Developer tour: nothing opened for" << file;
            return;
        }
        shown->grab().save(file);
        if (auto* dialog = qobject_cast<QDialog*>(shown)) {
            dialog->reject();
        } else {
            shown->close();
        }
    });
    open();
    QElapsedTimer waited;
    waited.start();
    while (!*done && waited.elapsed() < 5000) {
        QApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    QApplication::processEvents();
}

void hover(QWidget* widget, QPointF at)
{
    if (at.isNull()) {
        return;
    }
    QMouseEvent move(QEvent::MouseMove, at, widget->mapToGlobal(at), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(widget, &move);
}

/**
 * Answers the prompts of a launch without an account the way a user wanting the demo would. Every prompt is saved as a
 * screenshot first, so the run documents what the user would have seen.
 */
void answerPrompts(const QString& directory, int* counter)
{
    auto* modal = QApplication::activeModalWidget();
    if (!modal || qobject_cast<ProgressDialog*>(modal)) {
        return;  // progress dialogs belong to the launch itself
    }
    modal->grab().save(QDir(directory).filePath(QStringLiteral("prompt-%1.png").arg(++*counter, 2, 10, QChar('0'))));
    if (auto* box = qobject_cast<QMessageBox*>(modal)) {
        qInfo() << "Launch test: prompt" << box->windowTitle() << "-" << box->text().left(120);
        if (box->windowTitle().contains("Kill", Qt::CaseInsensitive)) {
            box->button(QMessageBox::Yes)->click();  // the test asked to stop the game
            return;
        }
        for (auto* button : box->buttons()) {
            if (button->text().contains("Demo", Qt::CaseInsensitive)) {
                button->click();
                return;
            }
        }
        if (auto* no = box->button(QMessageBox::No)) {
            no->click();  // "No Accounts": do not open the account manager, continue as demo
            return;
        }
        box->accept();
        return;
    }
    if (auto* name = qobject_cast<ChooseOfflineNameDialog*>(modal)) {
        qInfo() << "Launch test: accepting the default player name";
        name->accept();
        return;
    }
    if (auto* dialog = qobject_cast<QDialog*>(modal)) {
        qInfo() << "Launch test: closing unexpected dialog" << dialog->windowTitle();
        dialog->reject();
    }
}

void runLaunchTest(MainWindow* window, GalaxyView* galaxy, const QString& directory, const QString& target)
{
    auto* instance = APPLICATION->instances()->getInstanceById(target);
    if (!instance) {
        qWarning() << "Launch test: no profile" << target;
        window->close();
        return;
    }
    auto prompts = std::make_shared<int>(0);
    auto responder = new QTimer(window);
    QObject::connect(responder, &QTimer::timeout, window, [directory, prompts] { answerPrompts(directory, prompts.get()); });
    responder->start(700);

    // The real path: a click on the sun, or (GALAXY_DEV_LAUNCH_VIA=blackhole) on the black hole, set to launch the profile.
    if (qEnvironmentVariable("GALAXY_DEV_LAUNCH_VIA") == "blackhole") {
        galaxy->showGalaxy(false);
        const auto previous = APPLICATION->settings()->get(GalaxySettings::BlackHoleProfile);
        APPLICATION->settings()->set(GalaxySettings::BlackHoleProfile, instance->id());
        QTimer::singleShot(1200, window, [window, galaxy, directory, instance, previous] {
            qInfo() << "Launch test: clicking the black hole to launch" << instance->name();
            click(galaxy, galaxy->blackHoleScreenPosition());
            APPLICATION->settings()->set(GalaxySettings::BlackHoleProfile, previous);
            for (int i = 1; i <= 3; i++) {
                QTimer::singleShot(i * 200, window, [window, directory, i] {
                    window->grab().save(QDir(directory).filePath(QStringLiteral("15a-beam-%1.png").arg(i)));
                });
            }
        });
    } else {
        qInfo() << "Launch test: clicking the sun of" << instance->name();
        click(galaxy, galaxy->sunScreenPosition());
    }
    QTimer::singleShot(450, window, [window, directory] { window->grab().save(QDir(directory).filePath("15-launch-clicked.png")); });
    // The moment the nebula forms: project names must stay hidden while the sparkles appear.
    QObject::connect(
        instance, &BaseInstance::runningStatusChanged, window,
        [window, directory](bool running) {
            for (int i = 1; running && i <= 4; i++) {
                QTimer::singleShot(i * 250, window, [window, directory, i] {
                    window->grab().save(QDir(directory).filePath(QStringLiteral("16a-nebula-forming-%1.png").arg(i)));
                });
            }
        },
        Qt::SingleShotConnection);

    auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    auto gameStarted = std::make_shared<bool>(false);
    auto preparing = std::make_shared<bool>(false);
    auto gameLog = [instance]() {
        QStringList lines;
        if (auto* task = instance->getLaunchTask()) {
            auto log = task->getLogModel();
            for (int row = 0; row < log->rowCount(); row++) {
                lines << log->data(log->index(row), Qt::DisplayRole).toString();
            }
        }
        return lines;
    };
    auto poll = new QTimer(window);
    QObject::connect(poll, &QTimer::timeout, window, [=] {
        // Prism reports "running" from the start of launch preparation; the game itself has started once
        // Prism logs its process ID.
        if (!*gameStarted && gameLog().filter("Minecraft process ID").size() > 0) {
            *gameStarted = true;
            qInfo() << "Launch test: game process started after" << clock->elapsed() / 1000.0 << "s of preparation";
            clock->restart();
            window->grab().save(QDir(directory).filePath("16-running.png"));
            QTimer::singleShot(2500, window, [window, galaxy, directory] {
                window->grab().save(QDir(directory).filePath("16b-nebula.png"));
                // Every sparkle can be picked, even where it overlaps the sun.
                int sparkles = 0;
                int picked = 0;
                int overSun = 0;
                const QPointF sun = galaxy->sunScreenPosition();
                for (const auto& body : galaxy->currentBodies()) {
                    const QPointF at = galaxy->bodyScreenPosition(body.key);
                    if (at.isNull()) {
                        continue;
                    }
                    sparkles++;
                    if (const auto key = galaxy->bodyKeyAt(at); key == body.key) {
                        picked++;
                    } else {
                        qInfo() << "Nebula hit test:" << body.key << "at" << at << "picks" << (key.isEmpty() ? QStringLiteral("nothing") : key);
                    }
                    overSun += QLineF(at, sun).length() < 30 ? 1 : 0;
                }
                if (sparkles == 0) {
                    qInfo() << "Nebula hit test: skipped (the profile is not entered, so there are no sparkles to pick)";
                    return;
                }
                qInfo() << "Nebula hit test:" << picked << "of" << sparkles << "sparkles pick themselves," << overSun << "near the sun"
                        << (picked == sparkles ? "PASSED" : "FAILED");
                // Searching in the nebula turns the matching sparkle back into its body; clearing the search undoes it.
                const auto bodies = galaxy->currentBodies();
                const auto first = bodies.first();
                galaxy->setFilter(first.name);
                QTimer::singleShot(1000, window, [window, galaxy, directory, key = first.key] {
                    window->grab().save(QDir(directory).filePath("16c-nebula-search.png"));
                    const qreal shown = galaxy->bodyReveal(key);
                    galaxy->setFilter(QString());
                    QTimer::singleShot(1000, window, [window, galaxy, directory, key, shown] {
                        window->grab().save(QDir(directory).filePath("16d-nebula-search-cleared.png"));
                        const qreal back = galaxy->bodyReveal(key);
                        qInfo() << "Nebula search test: revealed" << shown << "then" << back
                                << (shown > 0.99 && back < 0.01 ? "PASSED" : "FAILED");
                    });
                });
            });
        }
        const bool running = instance->isRunning();
        *preparing = *preparing || running;
        // Not started: preparation ended without a game process, or nothing happened for 25 s.
        const bool timedOut = !*gameStarted && (clock->elapsed() > 1200000 || (!running && (*preparing || clock->elapsed() > 25000)));
        const bool ranLongEnough = *gameStarted && clock->elapsed() > 60000;
        const bool exitedEarly = *gameStarted && !running;
        if (!timedOut && !ranLongEnough && !exitedEarly) {
            return;
        }
        poll->stop();
        const auto lines = gameLog();
        qInfo() << "Launch test: evidence from the game log:";
        static const QStringList markers{ "Backend library", "OpenGL", "Created:", "Sound engine", "fps", "Exception", "Error", "Crash" };
        int shown = 0;
        for (const auto& line : lines) {
            if (shown < 15 && std::any_of(markers.begin(), markers.end(), [&line](const QString& m) { return line.contains(m); })) {
                qInfo().noquote() << "  |" << line.left(200);
                shown++;
            }
        }
        qInfo() << "Launch test: last game log lines:";
        for (int row = std::max<qsizetype>(0, lines.size() - 12); row < lines.size(); row++) {
            qInfo().noquote() << "  |" << lines[row].left(200);
        }
        if (timedOut) {
            qWarning() << "Launch test: FAILED, the game process never started";
            int n = 0;
            for (auto* top : QApplication::topLevelWidgets()) {
                if (top->isVisible() && top != window) {
                    qInfo() << "Launch test: window shown to the user:" << top->windowTitle();
                    top->grab().save(QDir(directory).filePath(QStringLiteral("failure-window-%1.png").arg(++n)));
                }
            }
        } else if (exitedEarly) {
            qWarning() << "Launch test: FAILED, the game exited after" << clock->elapsed() / 1000.0 << "s (see log above)";
        } else {
            qInfo() << "Launch test: PASSED, the game ran for" << clock->elapsed() / 1000.0 << "s; stopping it";
            const bool killed = APPLICATION->kill(instance);
            qInfo() << "Launch test: kill requested:" << killed;
        }
        auto finish = new QTimer(window);
        auto waited = std::make_shared<int>(0);
        // GALAXY_DEV_EXPECT_RELAUNCH=1: the game quits to be started again (Orbit's restart, "--relaunch"): wait for
        // Galaxy to start it again and for that game to end, prompts still answered, before finishing.
        const bool expectRelaunch = qEnvironmentVariableIntValue("GALAXY_DEV_EXPECT_RELAUNCH") == 1 && exitedEarly;
        auto relaunchPhase = std::make_shared<int>(expectRelaunch ? 0 : 2);
        auto relaunchWait = std::make_shared<int>(0);
        QObject::connect(finish, &QTimer::timeout, window, [=] {
            if (*relaunchPhase == 0) {
                if (instance->isRunning()) {
                    *relaunchPhase = 1;
                    qInfo() << "Launch test: launched again after the game asked, after" << *relaunchWait / 2.0 << "s PASSED";
                } else if (++*relaunchWait > 1200) {
                    *relaunchPhase = 2;
                    qWarning() << "Launch test: FAILED, the game was not launched again";
                }
                return;
            }
            if (*relaunchPhase == 1) {
                if (instance->isRunning() && ++*relaunchWait < 2400) {
                    return;
                }
                *relaunchPhase = 2;
                qInfo() << "Launch test: the game launched again has exited";
            }
            if (instance->isRunning() && ++*waited < 40) {
                return;
            }
            finish->stop();
            responder->stop();
            qInfo() << "Launch test: instance running after stop:" << instance->isRunning();
            window->grab().save(QDir(directory).filePath("17a-reforming.png"));
            window->grab().save(QDir(directory).filePath("17-after-game.png"));
            if (auto* modal = QApplication::activeModalWidget()) {
                qInfo() << "Launch test: open dialog after the game:" << modal->windowTitle();
                modal->grab().save(QDir(directory).filePath("18-dialog-after-game.png"));
            }
            for (auto* top : QApplication::topLevelWidgets()) {
                if (top->isVisible() && top != window) {
                    qInfo() << "Launch test: window open after the game:" << top->windowTitle();
                }
            }
            // Launched again right away, while the nebula re-forms: it must turn around smoothly (it jumped and drew
            // trails). Only the animation is replayed here; the game is not started again.
            QTimer::singleShot(400, window, [window, galaxy, directory, target = instance->id()] {
                auto last = std::make_shared<QHash<QString, QPointF>>();
                auto jump = std::make_shared<qreal>(0);
                auto sample = [galaxy, last, jump] {
                    for (const auto& body : galaxy->currentBodies()) {
                        const QPointF at = galaxy->bodyScreenPosition(body.key);
                        if (!at.isNull() && last->contains(body.key)) {
                            *jump = std::max(*jump, QLineF(last->value(body.key), at).length());
                        }
                        last->insert(body.key, at);
                    }
                };
                sample();
                galaxy->playLaunchAnimation(target);
                for (int k = 1; k <= 30; k++) {
                    QTimer::singleShot(k * 33, window, [window, galaxy, directory, sample, jump, k] {
                        galaxy->repaint();
                        sample();
                        if (k == 15) {
                            window->grab().save(QDir(directory).filePath("17c-relaunched-while-reforming.png"));
                        }
                        if (k == 30) {
                            qInfo() << "Relaunch test: largest move of a body between frames" << *jump << "px"
                                    << (*jump < 40 ? "PASSED" : "FAILED");
                            // Prism opens the instance console after a killed game; close everything so the launcher exits.
                            QTimer::singleShot(1500, window, [window, directory] {
                                window->grab().save(QDir(directory).filePath("17b-reformed.png"));
                                QApplication::closeAllWindows();
                            });
                        }
                    });
                }
            });
        });
        finish->start(500);
    });
    poll->start(500);
}

}  // namespace

namespace {
/** A task that pretends to download for a second, for the progress window test. */
class DemoTask : public Task {
   protected:
    void executeTask() override
    {
        setStatus(QStringLiteral("Downloading example files"));
        setProgress(10, 100);
        QTimer::singleShot(400, this, [this] { setProgress(60, 100); });
        QTimer::singleShot(1000, this, [this] { emitSucceeded(); });
    }
};

/** Prism's progress window shows as a notification: no window opens, the call still waits and reports success. */
void runProgressWindowTest(MainWindow* window, const QString& directory)
{
    DemoTask task;
    auto seen = std::make_shared<bool>(false);
    QTimer::singleShot(500, window, [window, directory, seen] {
        window->grab().save(QDir(directory).filePath("20a-progress-notification.png"));
        const auto active = Notifications::instance()->active();
        const bool notification = std::any_of(active.begin(), active.end(), [](const Notifications::Notification& n) {
            return n.kind == Notifications::Kind::Progress && n.title == QStringLiteral("Downloading example files");
        });
        *seen = notification && !QApplication::activeModalWidget();
    });
    ProgressDialog dialog(window);
    const int result = dialog.execWithTask(&task);
    qInfo() << "Progress window test: notification instead of a window" << *seen << "result accepted" << (result == QDialog::Accepted)
            << (*seen && result == QDialog::Accepted ? "PASSED" : "FAILED");
}

/**
 * Drags (through the sidebar model's own drop handling) a profile without a category within its section and then onto
 * the first category header, checks the order and the category, and puts everything back. Needs a category.
 */
void runSidebarDropTest(QWidget* sidebar)
{
    auto* list = sidebar->findChild<QListView*>("galaxyProfileList");
    auto* model = list ? list->model() : nullptr;
    if (!model) {
        return;
    }
    auto isHeader = [model](int row) { return model->index(row, 0).data(GalaxySidebar::CategoryHeaderRole).toBool(); };
    QList<int> loose;
    int header = -1;
    for (int r = 0; r < model->rowCount(); r++) {
        if (isHeader(r)) {
            header = header < 0 ? r : header;
        } else if (header < 0) {
            loose << r;
        }
    }
    if (header < 0 || loose.size() < 3) {
        qInfo() << "Sidebar drop test: skipped (needs a category and three profiles without one before it)";
        return;
    }
    // The view must accept drops between rows, not only onto headers.
    const bool betweenRows = model->flags(QModelIndex()).testFlag(Qt::ItemIsDropEnabled);
    auto* organizer = ProfileOrganizer::instance();
    const auto orderBefore = organizer->order();
    const auto topBefore = organizer->topOrder();
    const QString first = model->index(loose[0], 0).data(InstanceList::InstanceIDRole).toString();
    const QString second = model->index(loose[1], 0).data(InstanceList::InstanceIDRole).toString();
    const QString category = model->index(header, 0).data(Qt::DisplayRole).toString();

    // Reorder: the first profile between the second and the third.
    std::unique_ptr<QMimeData> data(model->mimeData({ model->index(loose[0], 0) }));
    model->dropMimeData(data.get(), Qt::MoveAction, loose[2], 0, {});
    const bool reordered = organizer->order().indexOf(first) > organizer->order().indexOf(second);
    // Into a category: onto its header.
    model->dropMimeData(data.get(), Qt::MoveAction, -1, -1, model->index(header, 0));
    const bool moved = APPLICATION->instances()->getInstanceGroup(first) == category;
    // Out again, below everything (after the last category).
    model->dropMimeData(data.get(), Qt::MoveAction, model->rowCount(), 0, {});
    const bool outside = APPLICATION->instances()->getInstanceGroup(first).isEmpty() &&
                         organizer->topOrder().last() == ProfileOrganizer::profileToken(first);
    // A whole category to the top.
    QApplication::processEvents();  // the model rebuilds after a drop
    int headerNow = -1;
    for (int r = 0; r < model->rowCount() && headerNow < 0; r++) {
        if (isHeader(r) && model->index(r, 0).data(Qt::DisplayRole).toString() == category) {
            headerNow = r;
        }
    }
    std::unique_ptr<QMimeData> categoryData(model->mimeData({ model->index(headerNow, 0) }));
    model->dropMimeData(categoryData.get(), Qt::MoveAction, 0, 0, {});
    const bool categoryFirst = organizer->topOrder().value(0) == ProfileOrganizer::categoryToken(category);

    organizer->moveToCategory({ first }, QString());
    organizer->setOrder(orderBefore);
    organizer->setTopOrder(topBefore);
    const bool passed = betweenRows && reordered && moved && outside && categoryFirst;
    qInfo() << "Sidebar drop test: between rows" << betweenRows << "reordered" << reordered << "into" << category << moved << "out" << outside
            << "category moved" << categoryFirst << (passed ? "PASSED" : "FAILED");
}

/**
 * GALAXY_DEV_LOGIN_TEST=1: starts a real Microsoft sign-in, reads the URL the browser would open, then plays
 * Microsoft's part by sending "access denied" to the launcher's local redirect page. No browser, no account.
 */
void runLoginTest(QObject* context)
{
    auto data = std::make_shared<AccountData>();
    auto step = makeShared<MSAStep>(data.get(), false);
    auto checks = std::make_shared<QStringList>();
    QObject::connect(step.get(), &MSAStep::authorizeWithBrowser, context, [context, checks](const QUrl& url) {
        const QUrlQuery query(url);
        const QUrl redirect(query.queryItemValue("redirect_uri", QUrl::FullyDecoded));
        const auto clientId = query.queryItemValue("client_id");
        qInfo() << "Login test: client" << clientId << "redirect" << redirect.toString() << "override"
                << APPLICATION->settings()->get("MSAClientIDOverride").toString() << "built in" << BuildConfig.MSA_CLIENT_ID;
        if (clientId != APPLICATION->getMSAClientID() || clientId.isEmpty()) {
            *checks << "client ID";
        }
        // The built-in application is registered for localhost; an override uses Prism Launcher's 127.0.0.1.
        const QString host = clientId == BuildConfig.MSA_CLIENT_ID ? "localhost" : "127.0.0.1";
        if (redirect.scheme() != "http" || redirect.host() != host || redirect.port() <= 0) {
            *checks << "redirect URI";
        }
        QUrl back(redirect);
        QUrlQuery result;
        result.addQueryItem("error", "access_denied");
        result.addQueryItem("error_description", "Login test");
        result.addQueryItem("state", query.queryItemValue("state"));
        back.setQuery(result);
        auto* reply = APPLICATION->network()->get(QNetworkRequest(back));
        QObject::connect(reply, &QNetworkReply::finished, context, [reply, checks] {
            reply->deleteLater();
            if (!reply->readAll().contains("Galaxy Launcher sign-in")) {
                *checks << "local page (" + reply->errorString() + ")";
            }
        });
    });
    QObject::connect(step.get(), &AuthStep::finished, context, [step, data, checks](AccountTaskState state, QString message) {
        // A refused sign-in must end the flow as a failure, after the page was served.
        QTimer::singleShot(500, [state, message, checks] {
            const bool failed = state == AccountTaskState::STATE_FAILED_HARD;
            qInfo() << "Login test: the flow ended with" << message << (checks->isEmpty() && failed ? "PASSED" : "FAILED")
                    << *checks;
        });
    });
    step->perform();
}

/**
 * GALAXY_DEV_LOGIN_TEST=2: opens the sign-in dialog, checks the device code is polled while it is open, then closes
 * it and checks the polling stops. No browser, no account.
 */
void runLoginDialogTest(QObject* context)
{
    auto polls = std::make_shared<int>(0);
    QObject::connect(APPLICATION->network(), &QNetworkAccessManager::finished, context, [polls](QNetworkReply* reply) {
        if (reply->url().path().endsWith("/oauth2/v2.0/token")) {
            ++*polls;
        }
    });
    QTimer::singleShot(0, context, [] { MSALoginDialog::newAccount(nullptr); });
    QTimer::singleShot(20000, context, [context, polls] {
        const int whileOpen = *polls;
        for (auto* widget : QApplication::topLevelWidgets()) {
            if (auto* dialog = qobject_cast<MSALoginDialog*>(widget)) {
                dialog->reject();
            }
        }
        QTimer::singleShot(15000, context, [polls, whileOpen] {
            const int afterClose = *polls - whileOpen;
            qInfo() << "Login dialog test: polled" << whileOpen << "times while open," << afterClose << "after closing"
                    << (whileOpen > 0 && afterClose == 0 ? "PASSED" : "FAILED");
        });
    });
}
}  // namespace

namespace {

/** Discover's browser, while it is open. */
ResourceDownload::ResourceDownloadDialog* discoverBrowser(MainWindow* window)
{
    for (auto* dialog : window->findChildren<ResourceDownload::ResourceDownloadDialog*>()) {
        if (dialog->isVisible()) {
            return dialog;
        }
    }
    return nullptr;
}

/** Shows one of Discover's sources and searches it. */
ResourceDownload::ResourcePage* searchSource(MainWindow* window, const QString& source, const QString& text)
{
    auto* browser = discoverBrowser(window);
    if (!browser || !browser->selectPage(source)) {
        return nullptr;
    }
    auto* page = browser->selectedPage();
    page->setSearchTerm(text);
    QMetaObject::invokeMethod(page, "triggerSearch");
    return page;
}

ModPlatform::IndexedPack::Ptr firstResult(ResourceDownload::ResourcePage* page)
{
    auto* model = page ? page->getModel() : nullptr;
    if (!model || model->rowCount({}) == 0) {
        return nullptr;
    }
    return model->data(model->index(0, 0), Qt::UserRole).value<ModPlatform::IndexedPack::Ptr>();
}

/** The project with this slug in the current source's results (after a search). */
ModPlatform::IndexedPack::Ptr resultWithSlug(MainWindow* window, const QString& slug, QModelIndex* where = nullptr)
{
    auto* browser = discoverBrowser(window);
    auto* model = browser ? browser->selectedPage()->getModel() : nullptr;
    for (int row = 0; model && row < model->rowCount({}); row++) {
        auto pack = model->data(model->index(row, 0), Qt::UserRole).value<ModPlatform::IndexedPack::Ptr>();
        if (pack && pack->slug == slug) {
            if (where) {
                *where = model->index(row, 0);
            }
            return pack;
        }
    }
    return nullptr;
}

/** Accepts Discover's review step while it runs, saving a picture of it once. */
QTimer* acceptReviews(MainWindow* window, const QString& file)
{
    auto* reviewer = new QTimer(window);
    QObject::connect(reviewer, &QTimer::timeout, window, [file] {
        if (auto* review = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            review && QString(review->metaObject()->className()) == "ReviewMessageBox") {
            review->grab().save(file);
            review->accept();
        }
    });
    reviewer->start(500);
    return reviewer;
}

/**
 * Picks @p slug in Discover's Gravity Studios source for @p category, selects its versions (the second newest, so more
 * than one version must be offered), installs it through the review step and calls @p done with the version.
 */
void installFromGravity(MainWindow* window,
                        MinecraftInstance* instance,
                        ProjectActions::Category category,
                        const QString& search,
                        const QString& slug,
                        const QString& directory,
                        const std::function<void(bool, ModPlatform::IndexedVersion)>& done)
{
    QTimer::singleShot(500, window, [window, instance, category] { ProjectActions::openDownloadDialog(window, instance, category); });
    QTimer::singleShot(3500, window, [window, search] { searchSource(window, "gravity", search); });
    QTimer::singleShot(7500, window, [window, slug] {
        QModelIndex where;
        if (resultWithSlug(window, slug, &where); where.isValid()) {
            discoverBrowser(window)->selectedPage()->findChild<QListView*>("packView")->setCurrentIndex(where);  // loads its versions
        }
    });
    QTimer::singleShot(11500, window, [window, slug, directory, done] {
        auto pack = resultWithSlug(window, slug);
        if (!pack || pack->versions.size() < 2) {
            qWarning() << "Gravity install test:" << slug << "offers" << (pack ? pack->versions.size() : 0) << "versions, want at least 2";
            done(false, {});
            return;
        }
        auto version = pack->versions.at(1);
        qInfo() << "Gravity install test: selecting" << slug << version.versionNumber << "of" << pack->versions.size() << "versions";
        discoverBrowser(window)->addResource(pack, version);
        window->grab().save(QDir(directory).filePath(QStringLiteral("40-gravity-%1.png").arg(slug)));
        auto* reviewer = acceptReviews(window, QDir(directory).filePath(QStringLiteral("41-gravity-%1-review.png").arg(slug)));
        QMetaObject::invokeMethod(discoverBrowser(window), "confirm", Qt::QueuedConnection);
        QTimer::singleShot(2000, reviewer, &QTimer::stop);
        done(true, version);
    });
}

/**
 * Opens Discover's mods for a profile, searches @p search, selects the first result and reports what its version list
 * offers. Waits (processing events) while it loads.
 */
void probeVersionList(MainWindow* window, MinecraftInstance* instance, const QString& search, const QString& label, const QString& shot)
{
    auto wait = [](const std::function<bool()>& done, int ms) {
        QElapsedTimer timer;
        timer.start();
        while (!done() && timer.elapsed() < ms) {
            QApplication::processEvents(QEventLoop::AllEvents, 50);
        }
        return done();
    };
    ProjectActions::openDownloadDialog(window, instance, ProjectActions::Category::Mods, search);
    // The tour runs in a nested event loop, which holds back deleteLater: the launcher's main loop does not, and a load
    // nobody kept was gone at once there (the empty version filters). Do the deletes now, as the main loop would.
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    wait([window] { return discoverBrowser(window) != nullptr; }, 10000);
    auto* browser = discoverBrowser(window);
    auto* page = browser ? browser->selectedPage() : nullptr;
    if (!page) {
        qInfo() << "Discover version list test:" << label << "no Discover FAILED";
        return;
    }
    // As a user would: the filter's Minecraft versions arrive first (a new search follows them), then a project is picked.
    wait([] { return APPLICATION->metadataIndex()->get("net.minecraft")->isLoaded(); }, 30000);
    QElapsedTimer researched;
    researched.start();
    wait([&researched] { return researched.elapsed() > 1500; }, 2000);
    page->setSearchTerm(search);
    QMetaObject::invokeMethod(page, "triggerSearch");
    wait([page] { return page->getModel() && page->getModel()->rowCount({}) > 0; }, 20000);
    auto* view = page->findChild<QListView*>("packView");
    auto* box = page->findChild<QComboBox*>("versionSelectionBox");
    auto* button = page->findChild<QPushButton*>("resourceSelectionButton");
    if (!view || !box || !page->getModel() || page->getModel()->rowCount({}) == 0) {
        qInfo() << "Discover version list test:" << label << "no results, view" << (view != nullptr) << "box" << (box != nullptr) << "FAILED";
        return;
    }
    const auto first = view->model()->index(0, 0);
    view->setCurrentIndex(first);
    wait([box] { return box->count() > 0; }, 20000);
    QElapsedTimer settle;
    settle.start();
    wait([&settle] { return settle.elapsed() > 500; }, 1000);
    QStringList items;
    for (int i = 0; i < std::min(box->count(), 4); i++) {
        items << box->itemText(i);
    }
    auto pack = first.data(Qt::UserRole).value<ModPlatform::IndexedPack::Ptr>();
    if (!shot.isEmpty()) {
        window->grab().save(shot);
    }
    const bool passed = box->count() > 0 && box->itemData(0).toInt() >= 0;
    qInfo() << "Discover version list test:" << label << "selected" << (pack ? pack->name : QString()) << "versions loaded"
             << (pack ? pack->versionsLoaded : false) << "of" << (pack ? pack->versions.size() : 0) << "box" << box->count() << items
             << "button" << (button ? button->text() : QString()) << (passed ? "PASSED" : "FAILED");
    // The filter's Minecraft versions, for every source.
    for (const auto& source : { QStringLiteral("modrinth"), QStringLiteral("curseforge"), QStringLiteral("gravity") }) {
        if (!browser->selectPage(source)) {
            continue;
        }
        auto* sourcePage = browser->selectedPage();
        QElapsedTimer filterWait;
        filterWait.start();
        wait([&filterWait] { return filterWait.elapsed() > 1500; }, 2000);
        QStringList combos;
        for (auto* combo : sourcePage->findChildren<QComboBox*>()) {
            if (combo->objectName() == "versions" || combo->objectName() == "version") {
                combos << QStringLiteral("%1: %2 rows, model %3, current \"%4\", visible %5")
                              .arg(combo->objectName())
                              .arg(combo->count())
                              .arg(combo->model() ? combo->model()->rowCount() : -1)
                              .arg(combo->currentText())
                              .arg(combo->isVisibleTo(sourcePage));
            }
        }
        // Open the filters and the visible version list, as a click would.
        for (auto* button : sourcePage->findChildren<QPushButton*>("resourceFilterButton")) {
            if (button->isVisible() && !button->isChecked()) {
                button->click();
            }
        }
        QElapsedTimer openWait;
        openWait.start();
        wait([&openWait] { return openWait.elapsed() > 500; }, 1000);
        bool filled = false;
        bool opened = false;
        QString shown;
        for (auto* combo : sourcePage->findChildren<QComboBox*>()) {
            if ((combo->objectName() != "versions" && combo->objectName() != "version") || !combo->isVisible()) {
                continue;
            }
            filled = combo->count() > 1;
            combo->showPopup();
            QElapsedTimer popupWait;
            popupWait.start();
            wait([&popupWait] { return popupWait.elapsed() > 400; }, 800);
            opened = combo->view()->isVisible();
            if (auto* checks = qobject_cast<CheckComboBox*>(combo)) {
                shown = checks->checkedItems().join(", ");
            } else {
                shown = combo->currentText();
            }
            if (!shot.isEmpty()) {
                window->grab().save(QString(shot).replace(".png", "-filter-" + source + ".png"));
            }
            combo->hidePopup();
            QComboBox* plain = combo;
            plain->QComboBox::hidePopup();
        }
        combos << QStringLiteral("popup opened %1, showing \"%2\"").arg(opened).arg(shown);
        filled = filled && opened && !shown.isEmpty() && shown != "All Versions";
        qInfo() << "Discover version filter test:" << label << source << combos << (filled ? "PASSED" : "FAILED");
    }
    browser->close();
    wait([window] { return discoverBrowser(window) == nullptr; }, 3000);
}

QString hashOf(const QString& path, QCryptographicHash::Algorithm algorithm)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromLatin1(QCryptographicHash::hash(file.readAll(), algorithm).toHex()) : QString();
}

/** Waits (up to 90 s) until @p ready, then runs @p then. */
void waitFor(MainWindow* window, const std::function<bool()>& ready, const std::function<void()>& then)
{
    auto clock = std::make_shared<QElapsedTimer>();
    clock->start();
    auto* poll = new QTimer(window);
    QObject::connect(poll, &QTimer::timeout, window, [poll, clock, ready, then] {
        if (!ready() && clock->elapsed() < 90000) {
            return;
        }
        poll->stop();
        poll->deleteLater();
        then();
    });
    poll->start(1000);
}

/**
 * GALAXY_DEV_GRAVITY_PROFILE=<id> (a Fabric profile for Minecraft 26.x; GALAXY_GRAVITY_API_URL may point at a local
 * catalogue with its samples): installs from Discover's Gravity Studios source the way a user does.
 * 1. Orbit (self-updating), an older version: the file matches its SHA-512, Fabric API comes from Modrinth, and no update
 *    metadata is written.
 * 2. The sample shader pack, its older version: metadata is written ([update.gravity]) and the update check offers
 *    the newer one.
 */
void runGravityInstallTest(MainWindow* window, const QString& directory, const QString& profileId)
{
    auto* instance = APPLICATION->instances()->getInstanceById(profileId);
    if (!instance) {
        qWarning() << "Gravity install test: FAILED, no profile" << profileId;
        QTimer::singleShot(200, window, &QWidget::close);
        return;
    }
    QTimer::singleShot(1000, window, [window, instance, directory] {
        installFromGravity(window, instance, ProjectActions::Category::Mods, "orbit", "orbit", directory,
                           [window, instance, directory](bool started, const ModPlatform::IndexedVersion& orbitVersion) {
            if (!started) {
                qWarning() << "Gravity install test: Orbit FAILED";
                window->close();
                return;
            }
            const QDir mods(instance->modsRoot());
            const QString orbitFile = orbitVersion.fileName;
            waitFor(window, [mods, orbitFile] { return mods.exists(orbitFile) && !mods.entryList({ "fabric-api*.jar" }).isEmpty(); },
                    [window, instance, directory, mods, orbitVersion] {
                const bool fileOk = hashOf(mods.filePath(orbitVersion.fileName), QCryptographicHash::Sha512) == orbitVersion.hash;
                const bool fabricApi = !mods.entryList({ "fabric-api*.jar" }).isEmpty();
                const QDir index(instance->loaderModList()->indexDir());
                bool orbitMetadata = false;
                for (const auto& file : index.entryList({ "*.pw.toml" })) {
                    QFile toml(index.filePath(file));
                    orbitMetadata = orbitMetadata || (toml.open(QIODevice::ReadOnly) && toml.readAll().contains("[update.gravity]"));
                }
                qInfo() << "Gravity install test: Orbit" << orbitVersion.versionNumber << "file matches" << fileOk << "Fabric API" << fabricApi
                        << "no update metadata" << !orbitMetadata << (fileOk && fabricApi && !orbitMetadata ? "PASSED" : "FAILED");

                installFromGravity(window, instance, ProjectActions::Category::ShaderPacks, "sample", "sample-shader", directory,
                                   [window, instance, directory](bool started, const ModPlatform::IndexedVersion& shaderVersion) {
                    if (!started) {
                        qWarning() << "Gravity install test: shader pack FAILED";
                        window->close();
                        return;
                    }
                    auto* shaders = instance->shaderPackList();
                    const QString shaderFile = shaderVersion.fileName;
                    waitFor(window, [shaders, shaderFile] { return shaders->dir().exists(shaderFile); },
                            [window, instance, directory, shaders, shaderVersion] {
                        const QDir index(shaders->indexDir());
                        bool metadata = false;
                        for (const auto& file : index.entryList({ "*.pw.toml" })) {
                            QFile toml(index.filePath(file));
                            metadata = metadata || (toml.open(QIODevice::ReadOnly) && toml.readAll().contains("[update.gravity]"));
                        }
                        // Galaxy's update check (the red markers) finds the newer version on Gravity.
                        QTimer::singleShot(4000, window, [window, instance] { UpdateChecker::instance()->check(instance, true); });
                        QTimer::singleShot(16000, window, [window, instance, directory, metadata, shaderVersion] {
                            QString offered;
                            for (const auto& update : UpdateChecker::instance()->updatesFor(instance->id())) {
                                offered += update.name + ' ' + update.oldVersion + " -> " + update.newVersion + "; ";
                            }
                            window->grab().save(QDir(directory).filePath("42-gravity-installed.png"));
                            const bool updateFound = offered.contains("1.1.0");
                            qInfo() << "Gravity install test: shader" << shaderVersion.versionNumber << "metadata" << metadata << "updates:" << offered
                                    << (metadata && updateFound ? "PASSED" : "FAILED");
                            QTimer::singleShot(500, window, &QWidget::close);
                        });
                    });
                });
            });
        });
    });
}

}  // namespace

void GalaxyDevTour::start(MainWindow* window, const QString& directory)
{
    QDir().mkpath(directory);
    if (qEnvironmentVariableIntValue("GALAXY_DEV_LOGIN_TEST") == 1) {
        runLoginTest(window);
    } else if (qEnvironmentVariableIntValue("GALAXY_DEV_LOGIN_TEST") == 2) {
        runLoginDialogTest(window);
    }
    if (const auto size = qEnvironmentVariable("GALAXY_DEV_WINDOW_SIZE").split('x'); size.size() == 2) {
        window->resize(size[0].toInt(), size[1].toInt());
    }
    if (const auto gravityProfile = qEnvironmentVariable("GALAXY_DEV_GRAVITY_PROFILE"); !gravityProfile.isEmpty()) {
        runGravityInstallTest(window, directory, gravityProfile);
        return;
    }
    auto* galaxy = window->m_galaxy;
    auto bodyKey = [galaxy](CelestialBody::Kind kind) {
        for (const auto& body : galaxy->currentBodies()) {
            if (body.kind == kind) {
                return body.key;
            }
        }
        return QString();
    };
    const auto firstId = APPLICATION->instances()->count() > 0 ? APPLICATION->instances()->at(0)->id() : QString();
    QString target = qEnvironmentVariable("GALAXY_DEV_PROFILE");
    if (target.isEmpty()) {
        target = firstId;  // dev.sh passes the variable even when it is unset
    }
    const bool launchTest = qEnvironmentVariableIntValue("GALAXY_DEV_LAUNCH") == 1;

    // GALAXY_DEV_THEME=orbit: the whole tour with another theme, switched at runtime like Settings › Appearance does.
    const auto startTheme = APPLICATION->settings()->get("ApplicationTheme").toString();
    auto applyTheme = [](const QString& id) {
        APPLICATION->settings()->set("ApplicationTheme", id);
        APPLICATION->themeManager()->applyCurrentlySelectedTheme();
    };
    // GALAXY_DEV_CURSEFORGE_KEY: a CurseForge key entered as in Settings › APIs (none is built in).
    if (const auto key = qEnvironmentVariable("GALAXY_DEV_CURSEFORGE_KEY"); !key.isEmpty()) {
        APPLICATION->settings()->set("FlameKeyOverride", key);
        APPLICATION->globalSettingsClosed();
    }
    if (const auto theme = qEnvironmentVariable("GALAXY_DEV_THEME"); !theme.isEmpty()) {
        applyTheme(theme);
    }
    // After a switch, everything the user sees must follow: the look, the chrome, the names and the menus' style.
    auto checkLook = [window](const QString& expected) {
        const bool orbit = expected == QLatin1String("orbit");
        const auto* brand = window->findChild<QLabel*>("galaxyBrand");
        const auto* topBar = window->findChild<GalaxyTopBar*>();
        const bool lookOk = GalaxyLook::orbit() == orbit;
        const bool nameOk = brand && brand->text() == BuildConfig.LAUNCHER_DISPLAYNAME;
        const bool titleOk = window->windowTitle().contains(GalaxyLook::launcherName());
        const bool chromeOk = topBar && topBar->styleSheet().contains("Silkscreen") == orbit;
        const bool styleOk = qApp->styleSheet().contains("#FF2626") == orbit;
        const bool savedOk = APPLICATION->settings()->get("ApplicationTheme").toString() == expected;
        qInfo() << "Theme switch test:" << expected << "look" << lookOk << "name" << nameOk << "title" << titleOk << "chrome" << chromeOk
                << "style" << styleOk << "saved" << savedOk
                << (lookOk && nameOk && titleOk && chromeOk && styleOk && savedOk ? "PASSED" : "FAILED");
    };
    const QString otherTheme = GalaxyLook::orbit() ? QStringLiteral("galaxy") : QStringLiteral("orbit");
    const QString tourTheme = GalaxyLook::orbit() ? QStringLiteral("orbit") : QStringLiteral("galaxy");

    auto before = std::make_shared<QHash<QString, QPointF>>();
    auto steps = std::make_shared<QList<Step>>(QList<Step>{
        // GALAXY_DEV_EARLY_DISCOVER=1: Discover first, before anything else loaded the Minecraft versions.
        { 200,
          [window] {
              const auto early = qEnvironmentVariable("GALAXY_DEV_EARLY_DISCOVER");
              if (early.isEmpty() || early == "0") {
                  return;
              }
              qInfo() << "Early Discover: Minecraft versions loaded before:" << APPLICATION->metadataIndex()->get("net.minecraft")->isLoaded();
              // "1": the test data's Fabric profile; anything else names the profile.
              const auto profile = early == "1" ? QStringLiteral("fabric-adventure") : early;
              if (auto* instance = dynamic_cast<MinecraftInstance*>(APPLICATION->instances()->getInstanceById(profile))) {
                  probeVersionList(window, instance, "sodium", "early", QString());
              }
          },
          QString() },
        { 0, [] {}, "01-galaxy" },
        { 1500,
          [galaxy, target, before] {
              hover(galaxy, galaxy->systemScreenPosition(target));
              before->clear();
              for (int i = 0; i < APPLICATION->instances()->count(); i++) {
                  const auto id = APPLICATION->instances()->at(i)->id();
                  before->insert(id, galaxy->systemScreenPosition(id));
              }
          },
          QString() },
        { 300,
          [galaxy, target, before] {
              // Only the hovered profile stays still; the rest of the galaxy keeps turning.
              qreal hovered = 0;
              qreal others = 0;
              for (auto it = before->constBegin(); it != before->constEnd(); ++it) {
                  const qreal moved = QLineF(it.value(), galaxy->systemScreenPosition(it.key())).length();
                  if (it.key() == target) {
                      hovered = moved;
                  } else {
                      others = std::max(others, moved);
                  }
              }
              qInfo() << "Hover test: hovered profile moved" << hovered << "px, others up to" << others << "px"
                      << (hovered < 0.5 && others > 1.0 ? "PASSED" : "FAILED");
          },
          "02-galaxy-hover" },
        { 100, [galaxy, target] { click(galaxy, galaxy->systemScreenPosition(target)); }, QString() },
        { 450, [] {}, "03-entering" },
        { 1400, [] {}, "04-system" },
        { 0,
          [galaxy] {
              // Rough paint cost of the current system at full quality.
              QElapsedTimer timer;
              timer.start();
              for (int i = 0; i < 30; i++) {
                  galaxy->repaint();
              }
              qInfo() << "Galaxy paint:" << timer.elapsed() / 30.0 << "ms per frame at" << galaxy->size();
          },
          QString() },
        { 3600,
          [galaxy, target] {
              // A project added: every planet gets a new orbit and must glide there (it used to jerk). A file sorting
              // first appears in the mods folder; the planets' speed on screen is measured while they move.
              auto* instance = dynamic_cast<MinecraftInstance*>(APPLICATION->instances()->getInstanceById(target));
              if (!instance) {
                  return;
              }
              const QString path = QDir(instance->gameRoot() + "/mods").filePath("aaa-galaxy-tour-test.jar");
              QFile file(path);
              if (!file.open(QIODevice::WriteOnly)) {
                  return;
              }
              file.write(QByteArray(1536 * 1024, 'x'));
              file.close();
              QStringList keys;
              for (const auto& body : galaxy->currentBodies()) {
                  if (body.kind == CelestialBody::Kind::Mod) {
                      keys << body.key;
                  }
              }
              if (keys.isEmpty()) {
                  QFile::remove(path);
                  qInfo() << "Relayout smoothness test: skipped (the profile has no mods)";
                  return;
              }
              // Smooth means no sudden change of speed: the largest change of a planet's velocity from one frame to the
              // next (a planet that jumps into motion changes it by thousands of pixels per second at once).
              auto last = std::make_shared<QHash<QString, QPointF>>();
              auto velocity = std::make_shared<QHash<QString, QPointF>>();
              auto jolt = std::make_shared<qreal>(0);
              auto clock = std::make_shared<QElapsedTimer>();
              clock->start();
              auto previous = std::make_shared<qint64>(0);
              for (int k = 1; k <= 90; k++) {
                  QTimer::singleShot(k * 33, galaxy, [galaxy, keys, last, velocity, jolt, clock, previous, path, k] {
                      const qint64 at = clock->elapsed();
                      const qreal dt = std::max<qint64>(1, at - *previous) / 1000.0;
                      *previous = at;
                      for (const auto& key : keys) {
                          const QPointF now = galaxy->bodyScreenPosition(key);
                          if (!now.isNull() && last->contains(key)) {
                              const QPointF v = (now - last->value(key)) / dt;
                              if (velocity->contains(key)) {
                                  *jolt = std::max(*jolt, QLineF(velocity->value(key), v).length());
                              }
                              velocity->insert(key, v);
                          }
                          last->insert(key, now);
                      }
                      if (k == 90) {
                          QFile::remove(path);
                          qInfo() << "Relayout smoothness test: largest change of a planet's speed between frames" << *jolt
                                  << "px/s after a project was added" << (*jolt < 1500 ? "PASSED" : "FAILED");
                      }
                  });
              }
          },
          QString() },
        { 100,
          [window, galaxy] {
              // Focus another window, then come back: animations must resume.
              auto* other = new QWidget();
              other->setAttribute(Qt::WA_DeleteOnClose);
              other->resize(200, 100);
              other->show();
              other->activateWindow();
              QTimer::singleShot(1500, window, [window, galaxy, other] {
                  qInfo() << "Refocus test: another window active, launcher active:" << window->isActiveWindow()
                          << "animating:" << galaxy->isAnimating();
                  other->close();
                  window->activateWindow();
                  QTimer::singleShot(1500, window, [window, galaxy] {
                      qInfo() << "Refocus test: back in the launcher, active:" << window->isActiveWindow()
                              << "animating:" << galaxy->isAnimating() << (galaxy->isAnimating() ? "PASSED" : "FAILED");
                  });
              });
          },
          QString() },
        { 3200, [] {}, QString() },
        { 200, [galaxy, bodyKey] { hover(galaxy, galaxy->bodyScreenPosition(bodyKey(CelestialBody::Kind::Mod))); }, "05-planet-hover" },
        { 200, [galaxy, bodyKey] { hover(galaxy, galaxy->bodyScreenPosition(bodyKey(CelestialBody::Kind::ResourcePack))); },
          "06-moon-hover" },
        { 200, [galaxy, bodyKey] { hover(galaxy, galaxy->bodyScreenPosition(bodyKey(CelestialBody::Kind::ShaderPack))); },
          "07-ring-hover" },
        { 200, [galaxy] { hover(galaxy, galaxy->sunScreenPosition()); }, "08-sun-hover" },
        { 4500,
          [galaxy, bodyKey] {
              // A hovered planet stops; once the cursor leaves it catches up until it is back in its place.
              const auto key = bodyKey(CelestialBody::Kind::Mod);
              if (key.isEmpty()) {
                  qInfo() << "Catch-up test: skipped (the profile has no mods)";
                  return;
              }
              hover(galaxy, galaxy->bodyScreenPosition(key));
              QTimer::singleShot(1500, galaxy, [galaxy, key] {
                  const qreal behind = galaxy->bodyLag(key);
                  hover(galaxy, QPointF(5, 5));
                  QTimer::singleShot(2800, galaxy, [galaxy, key, behind] {
                      const qreal after = galaxy->bodyLag(key);
                      qInfo() << "Catch-up test: behind" << behind << "s while hovered," << after << "s after leaving"
                              << (behind > 0.5 && after < 0.01 ? "PASSED" : "FAILED");
                  });
              });
          },
          QString() },
        // Switching systems from the sidebar: a direct flight to the other system, never out to the whole galaxy.
        { 250,
          [galaxy, target] {
              hover(galaxy, QPointF(5, 5));
              for (int i = 0; i < APPLICATION->instances()->count(); i++) {
                  if (APPLICATION->instances()->at(i)->id() != target) {
                      galaxy->enterSystem(APPLICATION->instances()->at(i)->id());
                      break;
                  }
              }
              auto closest = std::make_shared<qreal>(1e9);
              auto inSystem = std::make_shared<bool>(true);
              const qreal start = galaxy->zoomOverGalaxy();
              for (int k = 1; k <= 15; k++) {
                  QTimer::singleShot(k * 100, galaxy, [galaxy, closest, inSystem, start, k] {
                      *closest = std::min(*closest, galaxy->zoomOverGalaxy() / start);
                      *inSystem = *inSystem && !galaxy->currentSystemId().isEmpty();
                      if (k == 15) {
                          // At the systems' scale all the way: at most a slight zoom out, never towards the galaxy view.
                          qInfo() << "Switch flight test: zoom never below" << *closest << "of the system's, always in a system" << *inSystem
                                  << (*closest > 0.6 && *inSystem ? "PASSED" : "FAILED");
                      }
                  });
              }
          },
          "08a-switch-leaving" },
        { 550, [] {}, "08b-switch-galaxy" },
        { 1300, [] {}, "08c-switch-entered" },
        { 1600, [galaxy, target] { galaxy->enterSystem(target); }, QString() },
        { 100,
          [window, galaxy, directory, target] {
              auto* instance = APPLICATION->instances()->getInstanceById(target);
              for (const auto& body : galaxy->currentBodies()) {
                  if (body.kind == CelestialBody::Kind::Mod) {
                      const QPoint at = galaxy->mapToGlobal(galaxy->bodyScreenPosition(body.key)).toPoint();
                      captureBlocking(QDir(directory).filePath("20-planet-menu.png"),
                                      [window, instance, body, at] { ProjectActions::showContextMenu(window, instance, body, at); });
                      captureBlocking(QDir(directory).filePath("21-details.png"),
                                      [window, instance, body] { ProjectActions::showDetails(window, instance, body); });
                      break;
                  }
              }
              const QPoint sun = galaxy->mapToGlobal(galaxy->sunScreenPosition()).toPoint();
              captureBlocking(QDir(directory).filePath("22-profile-menu.png"), [window, target, sun] { window->showProfileMenu(target, sun); });
              captureBlocking(QDir(directory).filePath("23-sun-color.png"), [window] { window->pickSunColor(); });
              // Settings are a page of the main window now.
              auto settingsShot = [window, directory](const QString& page, const QString& file) {
                  APPLICATION->ShowGlobalSettings(window, page);
                  QApplication::processEvents();
                  window->grab().save(QDir(directory).filePath(file));
                  const bool embedded = window->m_settingsPanel && window->m_settingsPanel->isVisible() && window->m_settingsPanel->parentWidget() == window;
                  const bool closed = window->closeSettingsPanel() && !window->panelShown();
                  qInfo() << "Settings page test:" << page << "embedded" << embedded << "closed" << closed
                          << (embedded && closed ? "PASSED" : "FAILED");
              };
              settingsShot("galaxy-settings", "24-galaxy-settings.png");
              captureBlocking(QDir(directory).filePath("25-microsoft-setup.png"), [window] { MicrosoftLoginSetup::ensureClientId(window); });
              captureBlocking(QDir(directory).filePath("28-help-menu.png"), [window] {
                  if (auto* help = window->findChild<QMenu*>("helpMenu")) {
                      help->exec(window->mapToGlobal(QPoint(300, 60)));
                  }
              });
              captureBlocking(QDir(directory).filePath("29-about-credits.png"), [window] {
                  AboutDialog about(window);
                  if (auto* tabs = about.findChild<QTabWidget*>()) {
                      for (int i = 0; i < tabs->count(); i++) {
                          if (tabs->tabText(i).contains("Credits")) {
                              tabs->setCurrentIndex(i);
                          }
                      }
                  }
                  about.exec();
              });
              settingsShot("apis", "30-services-settings.png");
              // Shown when GitHub has a newer release (GALAXY_DEV_FAKE_VERSION pretends this one is old).
              if (window->m_launcherUpdateButton && window->m_launcherUpdateButton->isVisible()) {
                  window->grab().save(QDir(directory).filePath("34-launcher-update-button.png"));
                  captureBlocking(QDir(directory).filePath("35-launcher-update.png"), [window] { window->m_launcherUpdateAction->trigger(); });
              }
              settingsShot("launcher-settings", "31-general-settings.png");
              settingsShot("appearance-settings", "31b-appearance-settings.png");

              // The profile window (with its logs) is a page of the main window too.
              if (auto* instance = APPLICATION->instances()->getInstanceById(target)) {
                  APPLICATION->showInstanceWindow(instance, "console");
                  QApplication::processEvents();
                  window->grab().save(QDir(directory).filePath("36-profile-window.png"));
                  const bool embedded = window->shownInstanceWindow() && window->m_instanceModal->isVisible();
                  const bool closed = window->leavePanels() && !window->panelShown();
                  qInfo() << "Profile window test: embedded" << embedded << "closed" << closed << (embedded && closed ? "PASSED" : "FAILED");
                  // Closed, it is kept: opening the same profile again reuses it at once, showing what changed meanwhile.
                  auto* kept = window->m_keptProfile.data();
                  const auto notes = instance->notes();
                  instance->setNotes(QStringLiteral("Changed while the window was hidden"));
                  QElapsedTimer reopenTimer;
                  reopenTimer.start();
                  APPLICATION->showInstanceWindow(instance);
                  QApplication::processEvents();
                  const auto reopenMs = reopenTimer.elapsed();
                  const bool reused = kept && window->shownInstanceWindow() == kept && kept->isVisible();
                  const bool reclosed = window->leavePanels() && !window->panelShown();
                  const bool notesKept = instance->notes() == QStringLiteral("Changed while the window was hidden");
                  instance->setNotes(notes);
                  const bool keptPassed = reused && reclosed && notesKept && reopenMs < 150;
                  qInfo() << "Kept profile window test: reopened in" << reopenMs << "ms, reused" << reused << "closed" << reclosed
                          << "notes changed meanwhile kept" << notesKept << (keptPassed ? "PASSED" : "FAILED");
              }

              // Accounts: Galaxy's own window (with skins), in Settings › Accounts.
              {
                  window->showAccounts();
                  QApplication::processEvents();
                  window->grab().save(QDir(directory).filePath("36d-accounts.png"));
                  auto* accounts = window->findChild<AccountsWindow*>();
                  const bool inSettings = accounts && accounts->isVisible() && window->m_settingsPanel && window->m_settingsPanel->isAncestorOf(accounts);
                  qInfo() << "Accounts window test: in settings" << inSettings << (inSettings ? "PASSED" : "FAILED");
                  window->leavePanels();
                  QApplication::processEvents();
              }

              // New profile: Galaxy's own window over the main window; Fabric gets its recommended version.
              {
                  window->showNewProfile(QString(), "create");
                  auto* newProfile = window->findChild<NewProfileWindow*>();
                  auto waitFor = [](const std::function<bool()>& done) {
                      QElapsedTimer timer;
                      timer.start();
                      while (!done() && timer.elapsed() < 15000) {
                          QApplication::processEvents(QEventLoop::AllEvents, 50);
                      }
                  };
                  auto* minecraft = newProfile ? newProfile->findChild<QComboBox*>("galaxyNewMinecraft") : nullptr;
                  waitFor([minecraft] { return !minecraft || minecraft->count() > 0; });
                  QPushButton* fabric = nullptr;
                  if (newProfile) {
                      for (auto* button : newProfile->findChildren<QPushButton*>("galaxyLoaderChoice")) {
                          if (button->text() == "Fabric") {
                              fabric = button;
                          }
                      }
                  }
                  if (fabric) {
                      fabric->click();
                  }
                  auto* loaderVersion = newProfile ? newProfile->findChild<QComboBox*>("galaxyNewLoaderVersion") : nullptr;
                  waitFor([loaderVersion] { return !loaderVersion || loaderVersion->count() > 0; });
                  QApplication::processEvents();
                  window->grab().save(QDir(directory).filePath("36b-new-profile.png"));
                  auto* create = newProfile ? newProfile->findChild<QPushButton*>("galaxyNewCreate") : nullptr;
                  const bool versions = minecraft && minecraft->count() > 0;
                  const bool loaders = loaderVersion && loaderVersion->count() > 0;
                  const bool ready = create && create->isEnabled();
                  qInfo() << "New profile test: Minecraft versions" << (minecraft ? minecraft->count() : 0) << "Fabric versions"
                          << (loaderVersion ? loaderVersion->count() : 0) << "ready" << ready << (versions && loaders && ready ? "PASSED" : "FAILED");
                  if (newProfile) {
                      newProfile->showPage("import");
                      QApplication::processEvents();
                      window->grab().save(QDir(directory).filePath("36c-new-profile-import.png"));
                      // The modpack browsers are pages of the same window, not a window of their own.
                      newProfile->showPage("modrinth");
                      auto* modpacks = newProfile->findChild<QDialog*>();
                      QElapsedTimer loading;  // let the browser load its first results
                      loading.start();
                      waitFor([&loading] { return loading.elapsed() > 4000; });
                      window->grab().save(QDir(directory).filePath("36e-new-profile-modrinth.png"));
                      const bool embedded = modpacks && modpacks->isVisible() && !modpacks->isWindow();
                      qInfo() << "Modpack browser test: embedded" << embedded << (embedded ? "PASSED" : "FAILED");
                      emit newProfile->finished();
                      QApplication::processEvents();
                  }
              }
          },
          QString() },
        { 6000, [window] { window->openDiscover(); }, QString() },
        { 100,
          [window, directory] {
              // Discover is a window over the main window, like settings.
              auto* discover = window->findChild<QWidget*>("galaxyDiscoverWindow");
              qInfo() << "Discover window test:" << (discover && discover->isVisible() && !discover->isWindow() ? "PASSED" : "FAILED");
              window->grab().save(QDir(directory).filePath("26-discover-mods.png"));

              // Opening settings closes Discover; the settings button again closes settings; Add content toggles Discover.
              window->on_actionSettings_triggered();
              QApplication::processEvents();
              const bool discoverClosed = !DiscoverWindow::isOpenBeside();
              const bool settingsShown = window->panelShown();
              window->on_actionSettings_triggered();
              const bool settingsToggled = !window->panelShown();
              window->openDiscover();
              QApplication::processEvents();
              const bool discoverOpened = DiscoverWindow::isOpenBeside();
              window->openDiscover();
              QApplication::processEvents();
              const bool discoverToggled = !DiscoverWindow::isOpenBeside();
              const bool passed = discoverClosed && settingsShown && settingsToggled && discoverOpened && discoverToggled;
              qInfo() << "Panel toggle test: Discover closed by settings" << discoverClosed << "settings toggled" << settingsShown << settingsToggled
                      << "Discover toggled" << discoverOpened << discoverToggled << (passed ? "PASSED" : "FAILED");

              // Windows are kept between openings (instant), and the galaxy keeps its size under them (the bottom bar stays).
              const QSize galaxySize = window->m_galaxy->size();
              QElapsedTimer openTimer;
              openTimer.start();
              window->showSettingsPanel(QString());
              QApplication::processEvents();
              const auto settingsMs = openTimer.elapsed();
              const auto* keptSettings = window->m_settingsPanel;
              const bool barKept = window->m_searchBar->isVisible() && window->m_galaxy->size() == galaxySize;
              window->closeSettingsPanel();
              window->showSettingsPanel("apis");
              const bool settingsReused = keptSettings && window->m_settingsPanel == keptSettings;
              window->closeSettingsPanel();
              window->openDiscover();
              QApplication::processEvents();
              const auto* keptDiscover = window->findChild<QWidget*>("galaxyDiscoverWindow");
              window->openDiscover();
              openTimer.restart();
              window->openDiscover();
              QApplication::processEvents();
              const auto discoverMs = openTimer.elapsed();
              const bool discoverReused = keptDiscover && window->findChild<QWidget*>("galaxyDiscoverWindow") == keptDiscover &&
                                          DiscoverWindow::isOpenBeside();
              window->openDiscover();
              QApplication::processEvents();
              // A setting changed elsewhere while Settings was hidden survives opening and closing it (the pages reload).
              const auto reducedMotion = APPLICATION->settings()->get(GalaxySettings::ReducedMotion).toBool();
              APPLICATION->settings()->set(GalaxySettings::ReducedMotion, !reducedMotion);
              window->showSettingsPanel("galaxy-settings");
              window->closeSettingsPanel();
              const bool reloaded = APPLICATION->settings()->get(GalaxySettings::ReducedMotion).toBool() == !reducedMotion;
              APPLICATION->settings()->set(GalaxySettings::ReducedMotion, reducedMotion);
              window->showSettingsPanel(QString());
              window->closeSettingsPanel();
              const bool keptPassed = barKept && settingsReused && discoverReused && reloaded && settingsMs < 150 && discoverMs < 150;
              qInfo() << "Kept windows test: Settings opened in" << settingsMs << "ms, reused" << settingsReused << "Discover reopened in"
                      << discoverMs << "ms, reused" << discoverReused << "bottom bar and galaxy size kept" << barKept << "settings reloaded" << reloaded
                      << (keptPassed ? "PASSED" : "FAILED");
          },
          QString() },
        { 6000,
          [window, target] {
              ProjectActions::openDownloadDialog(window, APPLICATION->instances()->getInstanceById(target),
                                                 ProjectActions::Category::ShaderPacks, "complementary");
          },
          QString() },
        { 100,
          [window, directory] {
              for (auto* top : window->findChildren<QWidget*>("galaxyDiscoverWindow")) {
                  if (top->isVisible()) {
                      window->grab().save(QDir(directory).filePath("27-discover-shaders.png"));
                      // The filter options, as the shader page has them (Minecraft version, shader loaders, categories).
                      for (auto* button : top->findChildren<QPushButton*>("resourceFilterButton")) {
                          if (button->isVisible()) {
                              button->click();
                              QApplication::processEvents();
                              window->grab().save(QDir(directory).filePath("27b-discover-shader-filters.png"));
                              break;
                          }
                      }
                      qInfo() << "Discover window closes:" << (top->close() ? "PASSED" : "FAILED");
                  }
              }
          },
          QString() },
        // Discover's sources: CurseForge finds the project the search names first; Gravity Studios lists Orbit.
        { 300,
          [window, target] {
              ProjectActions::openDownloadDialog(window, APPLICATION->instances()->getInstanceById(target), ProjectActions::Category::Mods,
                                                 "sodium");
          },
          QString() },
        { 3000, [window] { searchSource(window, "curseforge", "sodium"); }, QString() },
        { 6000,
          [window, directory] {
              auto* browser = discoverBrowser(window);
              auto first = browser ? firstResult(browser->selectedPage()) : nullptr;
              window->grab().save(QDir(directory).filePath("37-discover-curseforge.png"));
              if (!(APPLICATION->capabilities() & Application::SupportsFlame)) {
                  qInfo() << "CurseForge search test: skipped, no CurseForge key (set GALAXY_DEV_CURSEFORGE_KEY)";
              } else {
                  qInfo() << "CurseForge search test: first result for \"sodium\" is" << (first ? first->name : QString("nothing"))
                          << (first && first->name == "Sodium" ? "PASSED" : "FAILED");
              }
              searchSource(window, "gravity", "orbit");
          },
          QString() },
        { 4000,
          [window, directory, target] {
              auto* browser = discoverBrowser(window);
              auto first = browser ? firstResult(browser->selectedPage()) : nullptr;
              if (auto* page = browser ? browser->selectedPage() : nullptr; page && page->getModel()->rowCount({}) > 0) {
                  page->findChild<QListView*>("packView")->setCurrentIndex(page->getModel()->index(0, 0));
              }
              QApplication::processEvents();
              window->grab().save(QDir(directory).filePath("38-discover-gravity.png"));
              // Orbit has builds from Minecraft 1.20.1 to 26.x; an older profile is offered nothing (the version filter works).
              auto* profile = APPLICATION->instances()->getInstanceById(target);
              const auto minecraft = profile ? profile->getPackProfile()->getComponentVersion("net.minecraft") : QString();
              const bool orbitExpected = minecraft.startsWith("26.") || minecraft.startsWith("1.21") || minecraft == "1.20.1";
              const bool passed = orbitExpected ? (first && first->name == "Orbit" && first->provider == ModPlatform::ResourceProvider::GRAVITY)
                                                : !first;
              qInfo() << "Gravity Studios source test: Minecraft" << minecraft << "first result for \"orbit\" is"
                      << (first ? first->name : QString("nothing")) << (passed ? "PASSED" : "FAILED");
              for (auto* top : window->findChildren<QWidget*>("galaxyDiscoverWindow")) {
                  if (top->isVisible()) {
                      top->close();
                  }
              }
          },
          QString() },
        { 100,
          [galaxy, target] {
              hover(galaxy, QPointF(5, 5));
              galaxy->playLaunchAnimation(target);
          },
          QString() },
        { 550, [] {}, "09-launch-pull" },
        { 450, [] {}, "10-launch-flash" },
        { 900, [] {}, "11-launch-restored" },
        { 100, [galaxy] { galaxy->setFilter("sodium"); }, "12-filter" },
        { 100,
          [window, galaxy] {
              galaxy->setFilter(QString());
              window->setListView(true, false);
          },
          QString() },
        { 600, [] {}, "13-list-view" },
        { 100,
          [window, directory, target] {
              // The list view's right-click menu (the galaxy's) and the profile's updates.
              for (auto* page : window->findChildren<ExternalResourcesPage*>()) {
                  auto* tree = page->isVisible() ? page->findChild<QTreeView*>() : nullptr;
                  if (!tree || !tree->model() || tree->model()->rowCount() == 0) {
                      continue;
                  }
                  const auto first = tree->model()->index(0, 0);
                  tree->setCurrentIndex(first);
                  const QPoint at = tree->visualRect(first).center();
                  captureBlocking(QDir(directory).filePath("32-list-context-menu.png"), [page, at] {
                      QMetaObject::invokeMethod(page, "showContextMenu", Qt::DirectConnection, Q_ARG(QPoint, at));
                  });
                  break;
              }
              if (auto* instance = dynamic_cast<MinecraftInstance*>(APPLICATION->instances()->getInstanceById(target))) {
                  captureBlocking(QDir(directory).filePath("33-updates-dialog.png"), [window, instance] { ProjectActions::updateAll(window, instance); });
                  if (qEnvironmentVariableIntValue("GALAXY_DEV_APPLY_UPDATES") == 1) {
                      // Really install everything: accept the dialog, then list the mods folder.
                      const QDir mods(instance->gameRoot() + "/mods");
                      qInfo() << "Update test: mods before" << mods.entryList(QDir::Files);
                      QTimer::singleShot(900, window, [] {
                          if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
                              dialog->accept();
                          }
                      });
                      ProjectActions::updateAll(window, instance);
                      qInfo() << "Update test: mods after" << QDir(instance->gameRoot() + "/mods").entryList(QDir::Files);
                  }
              }
          },
          QString() },
        { 100,
          [window, galaxy, launchTest] {
              window->setListView(false, false);
              if (!launchTest) {
                  galaxy->showGalaxy();
              }
          },
          QString() },
        { 1300, [] {}, "14-back" },
        { 100, [window] { window->m_sidebar->setCollapsed(true); }, QString() },
        { 400, [] {}, "15-sidebar-collapsed" },
        { 100, [window] { window->m_sidebar->setCollapsed(false); }, QString() },
        { 300,
          [window, galaxy, directory, target] {
              captureBlocking(QDir(directory).filePath("16-new-category.png"),
                              [target] { ProfileOrganizer::instance()->createCategory(nullptr, target); });
              // The galaxy's menu on empty space (top left corner).
              captureBlocking(QDir(directory).filePath("17-galaxy-menu.png"), [galaxy] {
                  const QPointF at(6, 6);
                  QMouseEvent press(QEvent::MouseButtonPress, at, galaxy->mapToGlobal(at), Qt::RightButton, Qt::RightButton, Qt::NoModifier);
                  QMouseEvent release(QEvent::MouseButtonRelease, at, galaxy->mapToGlobal(at), Qt::RightButton, Qt::NoButton, Qt::NoModifier);
                  QApplication::sendEvent(galaxy, &press);
                  QApplication::sendEvent(galaxy, &release);
              });
              runSidebarDropTest(window->m_sidebar);
          },
          QString() },
        { 400, [] {}, "18-after-drop-test" },
        { 1500, [window, directory] { runProgressWindowTest(window, directory); }, QString() },
        { 0,
          [] {
              // What notifications look like (they are removed again right after the snapshot).
              auto* notifications = Notifications::instance();
              Notifications::Notification progress;
              progress.kind = Notifications::Kind::Progress;
              progress.title = QStringLiteral("Launching Fabric Adventure");
              progress.text = QStringLiteral("Downloading assets");
              progress.progress = 42;
              progress.actions = { { QStringLiteral("Skip"), [] {} } };
              notifications->post(progress);
              notifications->post(Notifications::Kind::Success, QStringLiteral("Installed 3 projects into Fabric Adventure"), QString());
              notifications->post(Notifications::Kind::Error, QStringLiteral("Big Modpack crashed"),
                                  QStringLiteral("Minecraft closed unexpectedly. The log shows what happened."), { { QStringLiteral("Show log"), [] {} } });
          },
          QString() },
        { 100,
          [window] {
              // Removing a profile's icon: the profile menu offers it for profiles with an icon of their own.
              for (int i = 0; i < APPLICATION->instances()->count(); i++) {
                  auto* instance = APPLICATION->instances()->at(i);
                  if (instance->iconKey() == QStringLiteral("default")) {
                      continue;
                  }
                  const auto before = instance->iconKey();
                  window->setSelectedInstanceById(instance->id());
                  QMenu menu;
                  window->populateProfileMenu(&menu);
                  QAction* remove = nullptr;
                  for (auto* action : menu.actions()) {
                      if (action->text() == QObject::tr("Remove Icon")) {
                          remove = action;
                      }
                  }
                  if (remove) {
                      remove->trigger();
                  }
                  const bool removed = instance->iconKey() == QStringLiteral("default");
                  instance->setIconKey(before);
                  qInfo() << "Remove icon test:" << instance->name() << "offered" << (remove != nullptr) << "removed" << removed
                          << (remove && removed ? "PASSED" : "FAILED");
                  break;
              }
          },
          QString() },
        { 120, [] {}, "19a-notifications-sliding-in" },
        { 500,
          [window] {
              // A card whose text and buttons change after it is shown must grow to fit them (they were cut off).
              auto* notifications = Notifications::instance();
              Notifications::Notification progress;
              progress.kind = Notifications::Kind::Progress;
              progress.title = QStringLiteral("Launching 1.8 hypixel");
              progress.text = QStringLiteral("Getting ready…");
              const int id = notifications->post(progress);
              progress.text = QStringLiteral("Encountered an error during authentication, and this line is long enough to wrap");
              progress.actions = { { QStringLiteral("Cancel"), [] {} } };
              notifications->replace(id, progress);
              QTimer::singleShot(400, window, [window, id] {
                  bool fits = true;
                  int cards = 0;
                  for (auto* card : window->findChildren<QFrame*>("galaxyNotification")) {
                      if (card->isVisible()) {
                          cards++;
                          fits = fits && card->height() >= card->heightForWidth(card->width());
                      }
                  }
                  qInfo() << "Notification size test:" << cards << "cards fit their content" << fits << (fits && cards > 0 ? "PASSED" : "FAILED");
                  Notifications::instance()->dismiss(id);
              });
          },
          "19-notifications" },
        { 120,
          [] {
              for (const auto& notification : Notifications::instance()->active()) {
                  Notifications::instance()->dismiss(notification.id);
              }
          },
          "19b-notifications-sliding-out" },
        // Switching themes while the launcher runs, there and back, inside a profile and in the galaxy.
        { 300, [applyTheme, otherTheme] { applyTheme(otherTheme); }, QString() },
        { 500, [checkLook, otherTheme] { checkLook(otherTheme); }, "20-theme-switched" },
        { 100, [galaxy, target] { galaxy->enterSystem(target); }, QString() },
        { 1500, [] {}, "20a-theme-switched-system" },
        { 200,
          [] {
              Notifications::Notification note;
              note.kind = Notifications::Kind::Success;
              note.title = QStringLiteral("Sodium updated");
              note.text = QStringLiteral("0.6.13 is installed in this profile.");
              Notifications::instance()->post(note);
          },
          QString() },
        { 600, [] {}, "20b-theme-switched-notification" },
        { 100, [galaxy] { galaxy->showGalaxy(); }, QString() },
        { 1300, [applyTheme, tourTheme] { applyTheme(tourTheme); }, QString() },
        { 500, [checkLook, tourTheme] { checkLook(tourTheme); }, "21-theme-switched-back" },
        // Back to the data's own theme, unless a launch with the tour's theme follows.
        { 0,
          [applyTheme, startTheme, launchTest, tourTheme] {
              applyTheme(launchTest ? tourTheme : (startTheme.isEmpty() ? QStringLiteral("galaxy") : startTheme));
          },
          QString() },
        // Discover's version list, first open and once kept (reopened), on 1.21.1 and on a 26.x profile.
        { 300,
          [window, directory] {
              for (const auto& [id, search] : { std::pair<QString, QString>{ "fabric-adventure", "sodium" }, { "discover-26", "sodium" } }) {
                  auto* instance = dynamic_cast<MinecraftInstance*>(APPLICATION->instances()->getInstanceById(id));
                  if (!instance) {
                      continue;
                  }
                  probeVersionList(window, instance, search, id + " first", QDir(directory).filePath("42-versions-" + id + ".png"));
                  probeVersionList(window, instance, search, id + " reopened", QDir(directory).filePath("42b-versions-" + id + ".png"));
              }
          },
          QString() },
        // Upgrades: "upgrade-test" (Minecraft 1.21.1) has Lithium for 1.21 with no Minecraft versions in its metadata (as
        // modpack imports have: an upgrade, found from Modrinth), Mod Menu for 1.21 placed by hand (no metadata: identified,
        // then an upgrade) and Sodium 0.5.11 for 1.21 and 1.21.1 (an update, red). Network: Modrinth.
        { 300,
          [window, galaxy, directory, applyTheme] {
              auto* instance = dynamic_cast<MinecraftInstance*>(APPLICATION->instances()->getInstanceById("upgrade-test"));
              if (!instance) {
                  return;
              }
              auto wait = [](const std::function<bool()>& done, int ms) {
                  QElapsedTimer timer;
                  timer.start();
                  while (!done() && timer.elapsed() < ms) {
                      QApplication::processEvents(QEventLoop::AllEvents, 50);
                  }
                  return done();
              };
              galaxy->enterSystem(instance->id());
              UpdateChecker::instance()->check(instance, true);
              wait(
                  [instance] {
                      int upgrades = 0;
                      for (const auto& update : UpdateChecker::instance()->updatesFor(instance->id())) {
                          upgrades += update.upgrade ? 1 : 0;
                      }
                      return upgrades >= 2;
                  },
                  90000);
              QElapsedTimer settle;
              settle.start();
              wait([&settle] { return settle.elapsed() > 2500; }, 3000);  // the flight in, and the bodies' new outlines
              int updates = 0;
              int upgrades = 0;
              for (const auto& update : UpdateChecker::instance()->updatesFor(instance->id())) {
                  (update.upgrade ? upgrades : updates)++;
              }
              auto* button = window->findChild<QToolButton*>("galaxyUpdatesButton");
              const auto label = button && button->isVisible() ? button->text() : QString();
              QStringList bodies;
              bool lithiumUpgrade = false;
              bool sodiumUpdate = false;
              bool modMenuUpgrade = false;
              for (const auto& body : galaxy->currentBodies()) {
                  if (body.updateAvailable) {
                      bodies << body.name + (body.upgradeAvailable ? " (upgrade)" : " (update)");
                  }
                  lithiumUpgrade |= body.name == "Lithium" && body.upgradeAvailable;
                  sodiumUpdate |= body.name == "Sodium" && body.updateAvailable && !body.upgradeAvailable;
                  modMenuUpgrade |= body.name == "Mod Menu" && body.upgradeAvailable;
              }
              window->grab().save(QDir(directory).filePath("40-upgrade-outlines.png"));
              // The other look too.
              const auto theme = APPLICATION->settings()->get("ApplicationTheme").toString();
              applyTheme(theme == "orbit" ? QStringLiteral("galaxy") : QStringLiteral("orbit"));
              QElapsedTimer restyle;
              restyle.start();
              wait([&restyle] { return restyle.elapsed() > 1500; }, 2000);
              window->grab().save(QDir(directory).filePath("40b-upgrade-outlines-other-look.png"));
              applyTheme(theme);
              captureBlocking(QDir(directory).filePath("41-upgrades-dialog.png"), [window, instance] { ProjectActions::updateAll(window, instance); });
              const bool passed =
                  updates == 1 && upgrades == 2 && label == "1 update & 2 upgrades" && lithiumUpgrade && sodiumUpdate && modMenuUpgrade;
              qInfo() << "Upgrade marking test: updates" << updates << "upgrades" << upgrades << "button" << label << "bodies" << bodies
                      << (passed ? "PASSED" : "FAILED");
          },
          QString() },
        // GALAXY_DEV_UPGRADE_TEST=<profile id>:<loader>:<Minecraft version>: moves a copy of the profile to that version and
        // loader through the window, as a user would (network: Modrinth, the downloads). Opt-in: it takes a while.
        { 500,
          [window, directory] {
              const auto spec = qEnvironmentVariable("GALAXY_DEV_UPGRADE_TEST").split(':');
              if (spec.size() != 3) {
                  return;
              }
              auto wait = [](const std::function<bool()>& done, int ms) {
                  QElapsedTimer timer;
                  timer.start();
                  while (!done() && timer.elapsed() < ms) {
                      QApplication::processEvents(QEventLoop::AllEvents, 100);
                  }
                  return done();
              };
              auto* source = APPLICATION->instances()->getInstanceById(spec[0]);
              if (!source) {
                  qInfo() << "Version upgrade test: no profile" << spec[0] << "FAILED";
                  return;
              }
              const auto before = VersionUpgrade::minecraftOf(source) + ' ' + VersionUpgrade::loaderName(VersionUpgrade::loaderOf(source));
              window->showVersionUpgrade(source);
              auto* upgrade = window->findChild<VersionUpgradeWindow*>();
              if (!upgrade) {
                  qInfo() << "Version upgrade test: no window FAILED";
                  return;
              }
              wait([upgrade] { return upgrade->m_minecraft->count() > 0; }, 60000);
              upgrade->m_minecraft->setCurrentIndex(upgrade->m_minecraft->findText(spec[2]));
              for (auto* button : upgrade->m_loaders->buttons()) {
                  if (button->text().compare(spec[1], Qt::CaseInsensitive) == 0) {
                      button->setChecked(true);
                  }
              }
              const bool loaderReady = wait([upgrade] { return upgrade->m_checkButton->isEnabled(); }, 60000);
              upgrade->m_checkButton->click();
              QElapsedTimer checkTimer;
              checkTimer.start();
              const bool checked = wait([upgrade] { return upgrade->m_upgradeButton->isEnabled(); }, 240000);
              QStringList groups;
              for (int i = 0; i < upgrade->m_results->topLevelItemCount(); i++) {
                  groups << upgrade->m_results->topLevelItem(i)->text(0);
              }
              qInfo() << "Version upgrade test: check of" << spec[0] << "for" << spec[1] << spec[2] << "took" << checkTimer.elapsed() << "ms:"
                      << upgrade->m_status->text() << groups;
              window->grab().save(QDir(directory).filePath("39-version-upgrade.png"));
              const auto copyName = upgrade->m_copyName->text();
              if (!loaderReady || !checked) {
                  qInfo() << "Version upgrade test: loader versions" << loaderReady << "check finished" << checked << "FAILED";
                  return;
              }
              upgrade->m_upgradeButton->click();
              // The task is released once it finishes: read what it did when it does.
              struct Outcome {
                  bool done = false;
                  bool succeeded = false;
                  QString error, resultId, summary;
                  QStringList warnings;
              };
              auto outcome = std::make_shared<Outcome>();
              if (auto* task = qobject_cast<VersionUpgrade::UpgradeTask*>(window->m_upgradeTask.data())) {
                  QObject::connect(task, &Task::finished, task, [task, outcome] {
                      outcome->done = true;
                      outcome->succeeded = task->wasSuccessful();
                      outcome->error = task->failReason();
                      outcome->resultId = task->resultInstanceId();
                      outcome->summary = task->summary();
                      outcome->warnings = task->warnings();
                  });
              }
              QElapsedTimer upgradeTimer;
              upgradeTimer.start();
              wait([outcome] { return outcome->done; }, 900000);
              auto* result = APPLICATION->instances()->getInstanceById(outcome->resultId);
              const bool succeeded = outcome->succeeded;
              const auto after = result ? VersionUpgrade::minecraftOf(result) + ' ' + VersionUpgrade::loaderName(VersionUpgrade::loaderOf(result))
                                        : QString();
              const bool versionOk = result && VersionUpgrade::minecraftOf(result) == spec[2] &&
                                     VersionUpgrade::loaderName(VersionUpgrade::loaderOf(result)).compare(spec[1], Qt::CaseInsensitive) == 0;
              const auto sourceAfter = VersionUpgrade::minecraftOf(source) + ' ' + VersionUpgrade::loaderName(VersionUpgrade::loaderOf(source));
              int enabled = 0;
              int disabled = 0;
              if (result) {
                  for (const auto& file : QDir(result->modsRoot()).entryInfoList(QDir::Files)) {
                      (file.fileName().endsWith(".disabled") ? disabled : enabled)++;
                  }
              }
              const bool passed = succeeded && versionOk && sourceAfter == before && result && result->name() == copyName &&
                                  !result->isManagedPack();
              qInfo() << "Version upgrade test: upgraded in" << upgradeTimer.elapsed() << "ms, succeeded" << succeeded
                      << outcome->error << "copy" << (result ? result->name() : QString()) << "is" << after
                      << "original still" << sourceAfter << "mods enabled" << enabled << "disabled" << disabled << "summary"
                      << outcome->summary << "warnings" << outcome->warnings
                      << (passed ? "PASSED" : "FAILED");
          },
          QString() },
        // The launch test clicks the profile's sun: end inside its system, as the tour did before the theme steps.
        { 1500, [galaxy, target] { galaxy->enterSystem(target); }, QString() },
    });
    auto index = std::make_shared<int>(0);
    auto runner = std::make_shared<std::function<void()>>();
    *runner = [window, galaxy, steps, index, runner, directory, target, launchTest] {
        if (*index >= steps->size()) {
            qInfo() << "Developer snapshots written to" << directory;
            if (launchTest) {
                runLaunchTest(window, galaxy, directory, target);
            } else {
                QTimer::singleShot(200, window, &QWidget::close);
            }
            return;
        }
        const auto step = steps->at((*index)++);
        if (auto* modal = QApplication::activeModalWidget()) {
            // Something the tour did not open is waiting for an answer: name it, the tour may be stuck behind it.
            qWarning() << "Developer tour: a dialog is open before step" << *index << modal->metaObject()->className() << modal->windowTitle();
        }
        step.action();
        QTimer::singleShot(std::max(step.delay, 16), window, [window, step, runner, directory] {
            if (!step.shot.isEmpty()) {
                window->grab().save(QDir(directory).filePath(step.shot + ".png"));
            }
            (*runner)();
        });
    };
    (*runner)();
}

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

#include <QElapsedTimer>
#include <QHash>
#include <QIcon>
#include <QPointer>
#include <QWidget>

#include <functional>

class QAbstractButton;
class QDialog;
class QButtonGroup;
class QFrame;
class QLabel;
class QVBoxLayout;
class QVariantAnimation;
class PageContainer;
class BasePage;

/**
 * A window inside the main window, like Modrinth's: the main window is dimmed behind a rounded card with a title
 * and a close button. Clicking outside the card, Escape and the close button emit closeRequested(); the owner
 * decides whether to close (for example after applying settings) and calls dismiss().
 *
 * The card's contents get Galaxy's form style (styleSheet()): group boxes become cards with headings, check
 * boxes become switches, fields and buttons are rounded. The Orbit look gets the same shapes in pixel art.
 */
class GalaxyModal : public QWidget {
    Q_OBJECT
   public:
    /** @param window the main window: the modal covers it below @p topInset pixels (the top bar stays usable). */
    GalaxyModal(QWidget* window, const QString& title, int topInset = 0);

    void setTitle(const QString& title);
    /** A line under the title (for example a profile's Minecraft version and loader). */
    void setSubtitle(const QString& subtitle);
    /** An icon left of the title. */
    void setIcon(const QIcon& icon);
    /** A widget in the header, left of the close button (for example a Play button). */
    void addHeaderWidget(QWidget* widget);
    /** Where the caller puts the card's contents (an empty widget with no layout). */
    QWidget* body() const { return m_body; }
    /** The card's largest size; it shrinks with the window. */
    void setMaximumCardSize(const QSize& size);
    void setTopInset(int inset);

    /** Fades in over the window and takes the keyboard focus. */
    void open();
    /** Hides the modal; it is deleted later. */
    void dismiss();
    /** Hides the modal and keeps it (with its contents) for the next open(). */
    void conceal();
    /** Whether the look (Galaxy or Orbit) changed while the modal was hidden: its contents may be rebuilt instead. */
    bool lookOutdated() const { return m_lookOutdated; }

    /** The stylesheet the card applies to everything inside it, for the current look. */
    static QString styleSheet(const QString& scope = QStringLiteral("#galaxyModalCard"));

    /** Developer tooling: the process's resident memory in MiB (Linux; 0 elsewhere). */
    static double residentMiB();

    /** Marks @p root's untitled group boxes, which the style then draws without room for a heading. */
    static void markUntitledGroups(QWidget* root);

    /** The main window that windows open over, and the height of its top bar (left visible by most of them). */
    static void setMainWindow(QWidget* window, std::function<int()> topInset);
    static QWidget* mainWindow();
    static int mainWindowTopInset();
    /**
     * Shows Prism's @p dialog inside a modal over the main window instead of as a window of its own, until it
     * finishes (it is then given back to its parent, hidden). Call before show(), open() or exec(). Closing the modal
     * rejects the dialog. @return false (nothing changes) when there is no visible main window, or a real modal
     * window is already open: the dialog then stays a window.
     */
    static bool host(QDialog* dialog, const QString& title = QString(), const QSize& maxCard = QSize());

   signals:
    void closeRequested();

   protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

   private:
    void place();
    void applyLook();

    QFrame* m_card = nullptr;
    QLabel* m_title = nullptr;
    QLabel* m_subtitle = nullptr;
    QLabel* m_icon = nullptr;
    class QHBoxLayout* m_header = nullptr;
    QAbstractButton* m_close = nullptr;
    QWidget* m_body = nullptr;
    QSize m_maxCard{ 1060, 780 };
    int m_topInset = 0;
    qreal m_fade = 1;
    QVariantAnimation* m_fadeAnimation = nullptr;
    // Developer tooling (GALAXY_DEV_SNAPSHOTS): how long a window took from its creation, and from open(), to its first frame.
    QElapsedTimer m_createdTimer;
    QElapsedTimer m_openTimer;
    bool m_waitingFirstFrame = false;
    bool m_lookOutdated = false;
};

/**
 * The card's navigation: sections with a small uppercase heading, each listing pages with an icon. One entry is
 * current (highlighted).
 */
class GalaxyNav : public QWidget {
    Q_OBJECT
   public:
    explicit GalaxyNav(QWidget* parent = nullptr);

    void addSection(const QString& heading);
    void addEntry(const QString& id, const QIcon& icon, const QString& text);
    void addStretch();
    /** A widget at the bottom of the list (for example the version, like Modrinth's). */
    void addFooter(QWidget* widget);
    void setCurrent(const QString& id);
    QString current() const { return m_current; }
    bool contains(const QString& id) const { return m_entries.contains(id); }

   signals:
    void activated(const QString& id);

   private:
    QVBoxLayout* m_layout = nullptr;
    QButtonGroup* m_group = nullptr;
    QHash<QString, QAbstractButton*> m_entries;
    QString m_current;
};

namespace GalaxyPages {

/** A section of a page container's navigation: a heading and the IDs of its pages, in order. */
struct Section {
    QString heading;
    QStringList pages;
};

/**
 * Puts Prism's @p container (its pages, saving and help) into @p modal's body with a GalaxyNav in place of its own
 * page list. Pages not named in @p sections go into a last section. @p content is what the card shows beside the
 * navigation: the container itself by default, or a widget that holds it (a profile window). @return the navigation.
 */
GalaxyNav* attach(GalaxyModal* modal, PageContainer* container, const QList<Section>& sections, QWidget* footer = nullptr,
                  QWidget* content = nullptr);

}  // namespace GalaxyPages

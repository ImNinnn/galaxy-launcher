# Galaxy Launcher architecture

Galaxy Launcher is Prism Launcher (12.0.0-dev, `develop` branch) with a different main window. All instance
management, authentication, downloads, version resolution and launching are Prism's unchanged code. This document
describes what was added and how it connects to Prism.

## Foundation (inspected in Phase 1)

| Area | Prism component used |
| --- | --- |
| Language / UI | C++23, Qt 6 Widgets (QPainter), CMake + Ninja |
| Profiles | `InstanceList` (model of `MinecraftInstance`), `InstanceProxyModel` for sorting |
| Installed content | `ResourceFolderModel` subclasses per instance: `loaderModList()`, `coreModList()`, `resourcePackList()`, `texturePackList()`, `shaderPackList()`, `dataPackList()` |
| Source metadata | Packwiz-style `.index/*.pw.toml` files read into `Resource::metadata()` (provider + project ID) |
| Search / install / change version | `ResourceDownload::ResourceDownloadDialog` (Modrinth, CurseForge and Orbit pages, dependency resolution, version selection) |
| Launch | `Application::launch()` → `LaunchController` (account selection, Java, JVM args, libraries, assets) |
| Accounts / settings | `AccountList`, global settings dialog (`GenericPageProvider`) |
| Theming | `ThemeManager` + `ITheme` |

## What was added

All new code lives in `launcher/ui/galaxy/` unless noted.

| File | Responsibility |
| --- | --- |
| `GalaxyView` | The canvas: projection, camera, transitions, painting, hit testing, tooltips, keyboard focus, launch sequence. Emits intent signals only; never changes files. |
| `GalaxyLayout` | Pure geometry: size curves, orbit packing, galaxy spiral. Unit tested in `tests/GalaxyLayout_test.cpp`. |
| `SystemContent` | Live snapshot of one profile's content, read from Prism's resource models while the system is open. |
| `CelestialBody` | The snapshot record (name, file, size, enabled, source metadata, model pointer). |
| Constellations | `GalaxyView::constellationLinks()`: in a system, a dashed line from each mod to each installed mod it declares as a dependency (`CelestialBody::modId`/`dependencies`, from the mod's own metadata); hovering a planet lights its links, and its tooltip lists *Needs* and *Needed by*. Settings › Galaxy › Constellations (`GalaxyConstellations`, on by default). |
| `CelestialPainter` | Procedural drawing: shaded spheres lit from the sun, sun corona, rings, orbits, star field. |
| `ProjectActions` | Context menus and operations on installed content, delegating to Prism's models and dialogs. |
| `DiscoverWindow` | "Discover", over the main window: one navigation entry per content type, each hosting Prism's `ResourceDownloadDialog` embedded as a widget (providers as buttons, search, filters, versions, dependencies, review), plus a profile picker. |
| `ModDetailsWindow` | A body's details over the main window: the project's description from its source beside the installed file and its actions. |
| `ModCategories` | What each mod is for (library, optimization, content, quality of life), from its Modrinth categories, for the planet colors (`CelestialPainter::styleForMod`). Files are found by Prism's project ID or by SHA-1 (`ModrinthAPI::currentVersions`, then `getProjects`), in batches of up to 100, and saved to `cache/galaxy-mod-kinds.json` keyed by file name and size; unknown files are asked about again after two weeks, failures back off from 10 minutes to 6 hours. |
| `ProfileOrganizer` | The user's profile order (dragged in the sidebar), the order of the sidebar's top level (`GalaxySidebarOrder`: profiles outside categories and categories, freely mixed) and categories created before any profile is in them, stored as Galaxy settings (`GalaxyProfileOrder`, `GalaxyEmptyCategories`, JSON arrays); the *New category* dialog. The sidebar and the galaxy sort profiles with `sort()`. |
| `Notifications`, `NotificationArea` | Notifications: a list with progress, actions and timeouts (`track()` follows a task, `waitFor()` replaces a progress window), shown as cards at the top right of the main column that slide in and out (`QPropertyAnimation`; the area is masked to its cards). Ones marked `system` also go to the desktop while the launcher is not active: the notification portal in the Flatpak, `org.freedesktop.Notifications` on other Linux systems, a temporary tray icon elsewhere; never from the developer tour. |
| `UpdateChecker` | Background Modrinth update checks (Prism's `ModrinthCheckUpdate`) when a profile is opened, once its folders have loaded; includes files with locked updates (modpack content). Marks content in the galaxy and, through a hook in `ResourceFolderModel::ProxyModel`, in Prism's list pages. Keeps each update's ready download task (`updatesFor()`), valid while the file is unchanged. An update is an *upgrade* (`isUpgrade()`, `PendingUpdate::upgrade`) when the installed file's metadata lists Minecraft versions without the profile's: a leftover from an older Minecraft, replaced by its version for this one. Upgrades are green where updates are red (planet outline and badge, list rows, the updates dialog's new version), and the bottom bar's button reads "X updates & X upgrades" in both colors with a red-to-green icon (`UpdatesButton` in `GalaxySearchBar.cpp`). When that list is missing (modpack imports), the installed file's Minecraft versions come from Modrinth by its hash (`findUpgrades()`). After a check, files without metadata (installed by hand) are identified once each on Modrinth, then CurseForge (`identify()`, Prism's `EnsureMetadataTask`, which writes their metadata), and the profile is checked again. `EnsureMetadataTask` does not hash by itself: its `getHashingTask()` must run first (otherwise it sends an empty list, which Modrinth refuses with a 400). Tour: "Upgrade marking test" on `upgrade-test` (one file of each kind). |
| `LauncherUpdate` | Startup check of the GitHub releases (`BuildConfig.GALAXY_RELEASES_REPO`, previews included) against `BuildConfig.GALAXY_VERSION`; the main window shows a red arrow and `show()` explains the update. Galaxy Launcher's version is separate from the Prism Launcher version it is built on. |
| `UpdatesDialog` | Every update of a profile with changelogs; `ProjectActions::updateAll()` runs the chosen download tasks together and re-disables files that were disabled. |
| `DiscordPresence` | Discord Rich Presence over Discord's local IPC socket (handshake, `SET_ACTIVITY`, reconnects). While the playing profile has a Rich Presence mod (`isRichPresenceModFile()`, by file name), it clears its activity so the mod's shows. While a running profile has Orbit (`isOrbitModFile()`), it closes its Discord connection entirely, so Orbit's status shows, and connects again when that game stops. |
| `MicrosoftLoginSetup` | Explains how to get a Microsoft application (client) ID and stores it in Prism's `MSAClientIDOverride` setting. |
| `SunColor` | Per-profile sun colors (stored in `instance.cfg` as `GalaxySunColor`) and the color picker. |
| `GalaxySidebar`, `GalaxyTopBar`, `GalaxySearchBar` | Window chrome. Top bar buttons are bound to MainWindow's existing `QAction`s. The sidebar's `SidebarCategoryModel` lists profiles under a header per category (Prism's instance groups and their collapsed state); it keeps its own selection model in step with Prism's, and its drag and drop (`dropMimeData`) reorders profiles and moves them between categories. |
| `ProfileContentsPanel` | List view: Prism's own Mods / Resource Packs / Shader Packs / Data Packs pages for the selected profile, in a card with the profile's icon, name and version and the pages as pill buttons. |
| `GalaxySettings` | Setting keys; registered in `Application.cpp`. |
| `ui/themes/GalaxyTheme` | The default "space purple" theme (other Prism themes remain selectable). |
| `ui/themes/OrbitTheme` | The Orbit theme: Orbit Cosmetics' grey, black and red, for dialogs and pages (colors and square shapes only), plus the main window's Orbit chrome. |
| `GalaxyLook` | Which look the main window has (Galaxy, or Orbit's pixel art), set by `ThemeManager::setApplicationTheme`; its `changed()` signal makes every Galaxy widget restyle itself. Also Orbit's colors, its pixel icons (9×9 glyphs scaled by whole pixels, tinted per icon mode), the Silkscreen font and the launcher name shown to the user. |
| `OrbitPainter` | `CelestialPainter`'s objects as pixel art; `CelestialPainter` forwards to it while the Orbit look is on. |
| `ui/pages/global/GalaxyPage` | Settings > Galaxy. |

### Changes to existing Prism code (kept small)

* `ResourceFolderModel::startWatching/stopWatching` are reference counted. Before, a second watcher (e.g. the galaxy
  and an open instance window) would toggle the state and stop the other's updates. Only the first start arms the
  orphan-metadata cleanup; armed by an extra watcher it fired mid-update and deleted the new metadata.
* `ResourcePage::enablePackFilter()` + `ResourceModel::applyPackFilter()`: resource, shader and data pack pages reuse
  `ModFilterWidget` in pack mode (no loader or environment group) with their own Modrinth categories (shaders also
  list the shader loaders); the mod pages keep Prism's own filter code.
* The list view hides Prism's profile grid (the sidebar picks the profile); it stays as the selection model.
* `ExternalResourcesPage` (list view and instance window pages): `applyGalaxyActions()` trims the toolbar (no update
  checks or locks), adds *Update* and *Update All*, and right-clicking one project shows `ProjectActions`' menu.
* `BaseInstance` registers the cosmetic `GalaxySunColor` setting.
* `LocalModParseTask`: a Fabric mod's `fabric-*` dependencies (Fabric API's modules) and `fabric` count as
  `fabric-api` instead of being dropped, so constellations and "required by" reach the Fabric API jar.
* CurseForge without a key of one's own goes through Orbit Cloud (`FlameAPI::baseUrl()`:
  `BuildConfig.GALAXY_CURSEFORGE_PROXY_URL`, which adds Gravity Studios' key on the server); with a key, Galaxy asks
  CurseForge directly. CurseForge is therefore always available (`Application::SupportsFlame`). Fingerprint lookups use
  `/fingerprints/432`, the form the proxy passes on.
* `NewInstanceDialog::selectPage()` so "Import profile" opens on the import page.
* CurseForge: `CurseForgeAPI` (a subclass of Prism's `FlameAPI`, which is no longer `final`) replaces the search
  and the sortings; the CurseForge pages use it. The CurseForge export and the `curseforge://` handler stay hidden.
* Gravity Studios source: `ModPlatform::ResourceProvider::GRAVITY`, `GravityAPI` and `ui/pages/modplatform/gravity`.
  `ModrinthAPI` is no longer `final` (`baseUrl()`, `adapt()` and `loadCategoriesFor()` are its hooks) and
  `ModrinthCheckUpdate` takes an API and a provider, so both serve Gravity's Modrinth-shaped catalogue.
  `ModPlatform::Dependency` has an optional `provider`: `GetModDependenciesTask` resolves each dependency on its own
  platform (`addDependencyTasks`). `IndexedPack::selfUpdating` keeps update metadata off self-updating projects.
  Packwiz metadata reads and writes `[update.gravity]` like Modrinth's. The review step no longer crashes on a
  dependency without a "required by" entry. Resource, shader and data pack pages load their categories from their
  own source.
* `MSAStep` always signs in through the browser with a local redirect page: `QOAuthHttpServerReplyHandler` listens on
  127.0.0.1 only, advertises `http://localhost:<port>/` (the redirect URI registered for Galaxy Launcher's Entra
  application) and serves `resources/galaxy/login-callback.html`, which shows success or Microsoft's error.
* Fewer sign-in requests, so an account is not rate limited:
  * `MinecraftAccount::shouldRefresh()` reuses a token loaded from disk until it is within 12 hours of expiring.
    Such an account loads as *Online*, so restarting the launcher or starting a game makes no sign-in request.
  * The auth steps turn off `Request`'s rate-limit retry and set `NetJob::setRetryRefused(false)`: a 4xx response
    fails at once instead of being sent three times. `Request::errorString()` tells the user to wait after a 429.
  * Skin and cape changes update the account with `MinecraftAccount::refreshProfile()` (`AuthFlow::Action::Profile`:
    the profile and the skin image only) instead of a full sign-in.
  * After a refresh fails (the account is *Errored*), a launch uses the saved Minecraft token while it has more than
    10 minutes left, with a notification, instead of asking to sign in again; `shouldRefresh()` does not retry in the
    background until the token has less than an hour left (the accounts page's Refresh still does).
  * `AuthFlow::microsoftSignedIn()` lets `MSALoginDialog` stop the other flow once the browser or the code has
    signed in, so the device code is no longer polled. Closing the dialog stops both flows.
    `MSADeviceCodeStep::abort()` marks the step aborted before aborting its request; before, the aborted poll
    asked Microsoft for a new code. `GALAXY_DEV_LOGIN_TEST=2` checks that closing the dialog stops the polling.
* `ResourceFolderModel::s_updateLookup` + `ProxyModel::data()` color the names of resources with updates;
  `ResourceFolderModel::isUpdating()` lets the update check wait until a folder has loaded.
* `MainWindow` uses a frameless window: `GalaxyTopBar` has window buttons and starts a system move on drag; an
  application event filter starts system resizes near the edges (Settings › Galaxy can restore the system title bar).
* `AccountListPage` keeps *Add Microsoft* visible and runs `MicrosoftLoginSetup` when no client ID is set;
  `Application` recomputes its capabilities when settings are applied, so API keys work without a restart.
* `MainWindow`: "Change Group" is *Change Category…*, with category wording in its dialogs and in rename/delete
  (opened from a sidebar header's context menu; empty categories are renamed and deleted in `ProfileOrganizer`).
* `LaunchController`: the launch is a notification instead of progress windows (the account refresh waits in a local
  event loop; the launch task's downloads are tracked with *Skip*); the end of a game is a notification (stopped with
  the session's play time, crashed or failed with *Show log*) instead of opening the log window.
* `ProgressDialog::execWithTask()`: once the main window shows notifications, it calls `Notifications::waitFor()`
  instead of opening (same blocking call and result), so every progress window becomes a notification.
* Changing a profile's Minecraft version or loader (`VersionUpgrade.h`; profile menu › *Change Minecraft Version…*,
  `MainWindow::showVersionUpgrade()`). The window picks a target (release, loader, loader version as in New profile)
  and runs `VersionUpgrade::Check`: every folder is read again, files without metadata are identified on Modrinth then
  CurseForge (`EnsureMetadataTask`), and Prism's update checks run against the target with
  `CheckUpdateTask::setStrictLoaders()` (otherwise a mod is also checked for the loaders its installed file supports,
  so a Fabric mod would "update" to Fabric when moving to NeoForge). Each file ends up Update, Compatible, Unavailable
  or Unknown. `modLoaders()` lists what a loader runs (Quilt: Fabric mods too; NeoForge 1.20.1: Forge mods too).
  `UpgradeTask` (a notification) then copies the profile by default (`InstanceCopyTask`, worlds included), removes
  the old loader, sets the new one and Minecraft (as Prism's version page: important, Java auto-switch), unlinks the
  modpack (`ManagedPack`), checks again on the copy (its download tasks must write into its folders), installs the
  updates (disabled files stay disabled), disables mods with no version or unknown (the base
  `ResourceFolderModel::setResourceEnabled()`: the mod list's override asks about dependents in a dialog), then adds
  missing dependencies (`GetModDependenciesTask`). Packs and shaders are updated when the target has a version, never
  disabled. `GALAXY_DEV_UPGRADE_TEST=<profile>:<loader>:<version>` runs it in the tour.
* Settings, profile windows, New profile, Discover and mod details are windows inside the main window
  (`GalaxyModal`, like Modrinth's): the window below the top bar is dimmed behind a rounded card with a title, a close
  button and a sectioned navigation (`GalaxyNav`); Escape, the close button or a click outside close it.
  `GalaxyModal::styleSheet()` restyles Prism's pages inside (group boxes as cards, switches, rounded fields, toolbar
  actions as buttons; pixel art with Orbit); `markUntitledGroups()` lets untitled group boxes (Prism's plain frames)
  drop the room for a heading. `GalaxyPages::attach()` replaces a `PageContainer`'s page list with the navigation
  (`PageContainer::hideHeader()`).
  The galaxy's bottom bar (search, Add content, List view) stays under these windows, so the galaxy keeps its size.
  * Kept windows: building Settings (~200 ms) or Discover (~120 ms) froze the window on every opening. Both are now
    built once and hidden on close (`GalaxyModal::conceal()`), costing ~16 MB for Settings. Settings is built 2.5 s
    after startup (`MainWindow::prepareSettingsPanel()`); each opening calls `PageContainer::reopen()`, which reloads
    every page's settings (`BasePage::reloadSettings()`), so closing never writes back values that changed elsewhere.
    A kept Discover keeps its search for the same profile and category, and starts over after a discarded selection.
    Hidden kept windows are deleted before a theme is applied (`GalaxyLook::Notifier::aboutToChangeTheme`; Qt restyles
    hidden widgets too, ~3.5 s) and Settings also after a change of language or icons (`settingsLookKey()`); they are
    built again on their next opening.
    The profile window closed last (~300 ms to build, ~5 MB) is kept in its modal, hidden
    (`MainWindow::m_keptProfile`); `Application::showInstanceWindow()` reuses it for the same profile
    (`takeKeptProfileWindow()`, `InstanceWindow::reopen()`). To Prism it is closed (`isClosing` cleared
    `extras.window`), so launches behave as before. While kept, its pages are closed (`PageContainer::isClosed()`): the
    instance settings page does not save when global Settings opens, and a starting game does not switch it to the
    log. It is deleted when another profile window closes, its profile is removed, or a theme is applied.
    With `GALAXY_DEV_SNAPSHOTS`, each window logs its time to the first frame and the memory in use.
  * Settings (`MainWindow::showSettingsPanel()`): applied when closed. Its Accounts entry shows `AccountsWindow`
    (accounts with their heads, add Microsoft or offline, default/refresh/remove, Prism's `SkinManageDialog` embedded,
    its buttons in two rows) instead of Prism's list; the accounts menu's *Manage accounts* opens it (*Manage skins*
    is gone: it opened the same page).
  * Profile windows: `Application::showInstanceWindow()` creates the `InstanceWindow` in a hidden holder
    (`MainWindow::instanceHost()`), then `showInstancePanel()` shows it in a modal with the profile's icon, version,
    loader and Play/Stop (`InstanceWindow::hideButtonRow()`); it opens on Version.
  * New profile (`NewProfileWindow`): Minecraft version, loader in one click with its recommended version, Import;
    it hands Prism's `VanillaCreationTask` / `InstanceImportTask` to `instanceFromInstanceTask()`. The modpack
    browsers (Modrinth, CurseForge, ATLauncher, FTB, Technic, FTB app, FTB Legacy) are Prism's `NewInstanceDialog`
    embedded as a page, its page list replaced by the navigation (`NewInstanceDialog::container()`).
  * Discover (`DiscoverWindow`): the content types in the navigation, the sources as buttons before *Install into*,
    then Prism's `ResourceDownloadDialog` (`container()`); the confirm button counts the selected projects. The
    profile pages' *Download* buttons for mods, resource packs and shaders open it too.
  * Mod details (`ModDetailsWindow`, from a body's *View details*): the project's description from its source
    (`ResourceAPI::getProjectTask()` with the extra data, rendered as Discover's `ResourcePage` does) beside what is
    installed and the body's actions; without metadata, the file's own description. Bodies carry `projectId` and
    `source` for it.
  * Every other Prism dialog opened from Galaxy (copy, export, icons, shortcut, news, sun color, mod loader, updates,
    version changes, Microsoft sign-in, offline name, launcher update, files and links handed to the launcher) goes
    through `GalaxyModal::host()`: the dialog becomes the card's contents (over the whole window, top bar included,
    since callers may wait in `exec()`), and is given back to its parent, hidden, when it finishes. Message boxes stay
    system dialogs. The card is sized from the dialog measured in the card's style.
  * About stays a window of its own, in the cards' style.
  While a real dialog is open over the main window, these open as Prism's windows. Closing the main window closes
  (and saves) them first.
* `PrintInstanceInfo` (a launch step) gathers the hardware lines on a worker thread and probes the GPU (`lspci`) once
  per session; it blocked the UI for about a second at every launch. `LaunchTask` logs each step's name (debug).
* `MainWindow`: no status bar (`setStatusBarVisibility()` always hides it); play time is in the galaxy's tooltips.
  Installing, updating and *Update All* run in the background with notifications (`ProjectActions::runWithNotification`).
* `MainWindow` hosts the chrome, routes launches through `launchInstance()` (adds the cosmetic animation) and
  refactors the list view's rename handling into `applyInstanceRename()` so the galaxy can reuse it.
* Branding: app ID `io.github.galaxylauncher.GalaxyLauncher`, binary `galaxylauncher`, data folder `GalaxyLauncher`,
  default theme, logo. Prism's API credentials and updater repository are not reused (see `flatpak/README.md`).

## Data flow

```
InstanceList ──rows/data changed──▶ GalaxyView::rebuildSystems()  (names, colors, order; debounced 50 ms)
             └──────────────────────▶ GalaxySidebar (shares the proxy model and selection model with the list view)

per-profile folders ──background scan──▶ overview summary (counts, largest mods; galaxy view only)

ResourceFolderModels ──signals──▶ SystemContent::rebuild() (debounced 60 ms) ──changed──▶ GalaxyView::relayoutSystem()
        ▲                                                                                      (animated, per system)
        └── ProjectActions / list view pages / instance window all modify content through the same models
```

* The galaxy keeps no installed-project state of its own. `CelestialBody` is a snapshot; every action looks the
  resource up again in its model by internal ID, so a stale snapshot can only fail to find a file, never act on the
  wrong one.
* The overview (all systems) uses a cheap directory listing per profile in a worker thread instead of loading every
  profile's models, which would parse every jar of every profile at startup.
* Unpacked (folder) resource and shader packs are measured in a worker thread (`FolderSizeCache`), capped at 50,000
  files.

## Visual rules

* **Projection**: orthographic at a 45° elevation. A point on the orbit plane `(x, z)` at height `y` maps to screen
  `(x, z·sin45° − y·cos45°)·zoom`; depth is `z·cos45° + y·sin45°`. Spheres stay circles and keep their size at a
  given zoom; orbits become ellipses. Objects are drawn back to front and hit-tested front to back from the same
  shapes recorded while painting, so hit testing, tooltips and visuals cannot drift apart.
* **Metaphor**: sun = profile, planet = mod, moon = resource/texture/data pack, ring = shader pack.
* **Hosts**: packs are not tied to any particular mod, so their moons orbit a *base game planet* that represents the
  profile's real Minecraft version and loader (it is labelled "Base game (not a mod)"). Shader rings attach to the
  first enabled shader-loader mod (Iris, Oculus, OptiFine) when one is installed, otherwise to the base game planet.
* **Sizes** (log scale, local units where the sun's radius is 1):

  | Body | Smallest | Largest | Size range mapped |
  | --- | --- | --- | --- |
  | Planet radius | 0.17 | 0.60 | 16 KiB – 64 MiB |
  | Moon radius | 0.06 | 0.20, and at most 55 % of its planet | 16 KiB – 256 MiB |
  | Ring band width | 0.035 | 0.14 | 16 KiB – 64 MiB |

  The base game planet has a fixed radius (0.5). **Fallback**: if a size cannot be measured (unreadable file, folder
  still being measured), the body is drawn at 35 % of the range and its tooltip says "Size unknown".
  Settings > Galaxy > Celestial object size scales all bodies; relative sizes are kept.
* **Orbits** hold at most three planets (`MaxPlanetsPerOrbit`), spread evenly; large collections get more orbits
  (spacing proportional to each planet's extent including moons and rings), so bodies never overlap or shrink below
  their minimum. Systems with more than eight orbits open framed on the inner eight (`viewExtent`); zooming out
  reaches the whole system. Planet names are shown wherever they fit; users can zoom (wheel, +/−) and pan (drag,
  arrow keys).
* **Non-color cues**: disabled content is desaturated *and* has a dashed outline and "Disabled" in its tooltip;
  problems show a "!" badge; selection uses an outline plus a side bar in the sidebar; running profiles have a pulsing
  ring plus a "Running" text badge; search matches get an outline and a label.

## Mod sources

Discover's browser lists three sources for mods (two for packs and shaders):

* **Modrinth**, as in Prism Launcher.
* **CurseForge**, with Galaxy Launcher's own search (`modplatform/flame/CurseForgeAPI`). CurseForge's API has no
  relevance sort, and Prism asked for "Featured" results with the search text unencoded, so the project you named
  could be missing or buried under modpacks and add-ons. Now the text is encoded, 50 results are asked for by
  popularity, only the requested kind of project is kept, and "Sort by Relevance" (the default) orders them by how
  well the name matches: the exact name or slug, then a word of the name or its initials ("JEI"), then names
  starting with the text, then names containing all of its words; popularity breaks ties. Versions, files,
  dependencies and update checks are Prism's (`FlameAPI`, `FlameCheckUpdate`); Galaxy's update markers include
  CurseForge files. No key is built in: CurseForge appears once the user enters one in Settings › APIs.
* **Gravity Studios** (mods, resource packs, shader packs and data packs), Gravity Studios' catalogue on the Orbit
  backend (`modplatform/gravity/GravityAPI`, spec: `GRAVITY_SOURCE.md` from the Orbit project). It has Modrinth's
  API v2 shapes at `https://api.orbitcosmetics.dev/v1/catalog` (`GALAXY_GRAVITY_API_URL` overrides it for
  development), so `GravityAPI` is `ModrinthAPI` at another address plus three fields: `self_updating` on projects,
  `provider` on dependencies (Gravity, Modrinth or CurseForge) and `display_name` on categories. Every project
  version is offered (filtered by the profile's Minecraft version and loader), files are checked against their
  SHA-512, updates are found through `/version_files/update` (Galaxy's markers and Prism's update dialog), and
  dependencies resolve on their own platform (Orbit's Fabric API on Modrinth). Self-updating projects (Orbit itself)
  get no update metadata, so Galaxy never manages their updates; adding Orbit while the profile already has it
  (as the other of its two projects) asks first, since Fabric refuses the same mod twice.

## The Orbit theme

Settings › Appearance › Theme › **Orbit** turns the launcher into Orbit Cosmetics' identity (spec:
`ORBIT_THEME.md` in the Orbit project). It is an ordinary `ITheme` (id `orbit`), saved in `ApplicationTheme` like
every theme, so it survives restarts; Galaxy stays the default. Switching applies at once, without a restart.

* **Two layers.** Prism's dialogs and pages (settings, profile pages, Discover's lists, message boxes) only get the
  palette and `OrbitTheme::appStyleSheet()`: grey, black and red, square corners, bevelled buttons, red checks,
  the system font, no pixel art. The main window's own chrome and the galaxy view become pixel art.
* **How the main window follows.** `ThemeManager::setApplicationTheme` calls `GalaxyLook::setTheme(id)`; when the
  look changes, `GalaxyLook::notifier()->changed()` fires. Widgets register with `GalaxyLook::onChange` (restyle now
  and on every change) and `GalaxyLook::bindIcon` (an action's or button's Galaxy icon and its Orbit icon).
  `GalaxyTheme::chromeStyleSheet()` returns `OrbitTheme::chromeStyleSheet()` with the Orbit look. The galaxy view
  drops its sprite and background caches (the sphere cache key also includes the look).
* **Pixel art** (`OrbitPainter`): every object is rasterized on a grid of square cells and drawn scaled up without
  smoothing. Spheres are blocky discs like Orbit's icon (about 16 cells across), lit in four tones with ordered
  dithering, with bands, craters or continents in cells. Suns have a dithered pixel corona and four rays. Rings are
  bands of square pixels along the tilted ellipse, after the Gravity Studios logo (a darker outer edge, a light
  lane, the far half dimmer); they are cached per shape. The black hole is a black disc with a white photon ring
  and a red accretion disk whose colors step round. Nebulae are dithered clouds; sparkles are plus shapes; orbit
  paths are dotted; there are no shadows or glows.
* **Background**: Orbit's flat `#141416` with two grid layers moving at different speeds for depth: the 20 px grid
  (white at 5 %) and, nearer, small crosses on a 120 px grid. Now and then a short trail of square pixels crosses it.
* **Selection**: a solar system's selection and hover are rectangles on the plane (red with corner brackets when
  selected, dashed grey on hover); planets keep their outline on hover; rings keep theirs (lighter). Planet outlines (hover, search match, update, disabled, running) are rings of square pixels on the planet's own grid (`OrbitPainter::drawOutline`), dashed for disabled content.
  Labels, tooltips and categories are square panels; the selected sidebar row has Orbit's 2 px red bar.
* **Icons and fonts**: `resources/orbit/` holds the Orbit icons the launcher uses (white 9×9, from Orbit
  Cosmetics), Orbit's app icon and the Silkscreen font (SIL Open Font License, `Silkscreen-OFL.txt`). Glyphs Orbit
  has no icon for (stop, menu, minus, window buttons, help, list, tag, warning, info, fit) are drawn on the same
  9×9 grid in `GalaxyLook.cpp`. Icons show at whole multiples (18 px in the chrome).
* **Navigation buttons** follow the Orbit mod's update window: minimize is a short line, close turns `#C21E1E`
  when hovered. Notifications follow its social popups: a bevelled panel, a 2 px bar in the kind's color (red,
  green, yellow), the kind's pixel icon, a white title and grey text.
* **Name**: the Orbit theme changes only the look. Window titles, the top bar, dialogs and Discord Rich Presence
  always say Galaxy Launcher (`GalaxyLook::launcherName()`) and show Galaxy's icon in Discord.

## Black hole, galactic rotation and the nebula

* Systems are laid out on the sunflower spiral, pushed out by `BlackHoleClearance` so the black hole at the origin has
  room. The galaxy turns as a whole (`galacticSpeed`, one turn about every five minutes); a rigid rotation keeps the
  no-overlap guarantee that differential rotation would break.
* Hovering pauses motion per object: planets and moons keep a per-node paused time (a moon or ring pauses its
  planet too), capped so a stopped body never reaches a neighbour on its orbit; once the cursor leaves, an
  underdamped spring (`springBack()`) slingshots it back, a little past its place, and settles it. Each orbit's speed
  is scaled by `GalaxyLayout::orbitSpeedFactor()` (stable per profile and orbit; also the galaxy's mini systems). After
  a relayout, bodies glide to their new orbits on a critically damped spring (`glide()`) that keeps its speed when
  relayouts follow each other, and hover lag carries over. Disabled content on its shared orbit pauses the same
  way, and that orbit is drawn (with orbit paths on) while the system is a nebula; a hovered profile pauses its own mini planets and falls behind the galaxy's rotation
  (`SystemNode::lag`), slingshotting back afterwards.
* Switching between entered systems is a direct flight (`GalaxyView::Switch`, `switchCamera()`): the camera moves from
  one system to the other at the systems' scale (barely zooming out, no galaxy labels or category areas on the way),
  bending around the black hole when the straight line would cross it; farther systems take a little longer. The old
  system fades out in the first half and the new one (loaded when the flight starts) in during the second. Because the rotation is rigid, only the lagging profile moves
  relative to the others, and `systemLagAllowed()` refuses any lag that would bring it too close to another one.
* `GalaxyView::syncNebulae()` follows each profile's running state. When the launch pull-in completes (or a game is
  started elsewhere), a `NebulaState` records when the nebula formed (exploding out of the sun or from the orbits);
  when the game stops, it reforms over 1.8 s and is removed. Bodies blend between their orbit position and a fixed,
  hashed sparkle position; the sun fades into, and condenses out of, the clouds. A re-form starts from where the
  bodies are (`startReform()`), and launching again while it re-forms reverses it (`reverseReform()`, no pull-in or
  trails); `m_relaunchHold` keeps the nebula until Prism reports the profile running (at most 20 s).
* Project names follow `m_labelFade`, which eases towards `labelTarget()`: hidden from the moment Launch is pressed
  while the profile launches or runs, shown again once it reforms.
* Sparkle hit shapes have `priority`: `hitTest()` picks the nearest sparkle under the cursor before testing anything
  else, so the sun's larger hit area never hides a sparkle.
* A black hole click (`launchFromBlackHole()`) draws a beam to `blackHoleTarget()` (the chosen profile, else the last
  played) and emits `launchRequested` when it arrives, so the normal launch and its animation follow.
* Disabled content is exiled during a launch and the nebula: instead of the pull-in and the sparkles it moves to one
  shared orbit at 1.3× the system's extent and returns on reform. `exilePlan()` gives disabled planets and moons a
  place on that orbit; a ring goes with its planet when that is disabled, a disabled ring otherwise goes around
  another disabled planet (or moon), keeping its gap to the surface, and orbits alone when there is none.
* Profile categories: `GalaxyLayout::layoutGalaxyClusters()` lays out each category as a small sunflower of its own
  and places the categories (larger first) and the systems without one on the galaxy's spiral, first fit without
  overlap. `paintClusters()` draws each category's area and name, and the dashed outline unless
  `GalaxyCategoryOutlines` is off. Without categories it is `layoutGalaxy()`.
* `m_passer`: in system view, every 45–150 s another profile or the black hole crosses the background (purely
  cosmetic, not clickable), drawn with `paintMiniSystem()`, the galaxy view's mini system. It is painted with the system layer's opacity, so it fades out when leaving the system.

## Animation and performance

* One `QTimer` drives frames, only while something moves: transitions, tweens and the launch sequence at ~60 fps,
  slow orbital motion at ~30 fps. Orbital motion and running-profile pulses stop when the window is inactive or minimized (no background
  animation while playing) and are disabled entirely with *Reduce motion*.
* Animation uses elapsed time, not frame counts, and clamps long stalls.
* The background is three cached layers: sky and nebulae (rendered with a margin), and two seamlessly tileable
  star layers. They shift by different amounts with the camera (parallax: panning, zooming, flying into systems)
  and drift slowly on their own; a faint shooting star crosses every ~37 s. *Animate the background* and *Reduce
  motion* control it.
* Frames run only while the launcher is in front. Resuming after the window regains focus listens to the window's
  activation signal and the application state, with a 1 s watchdog as a safety net (activation events are not
  delivered reliably to child widgets on every platform).
* Content changes relayout only the affected system; bodies glide from their old position (`NodeState` offsets that
  decay to zero) and new content fades in.
* Shaded spheres are rendered once per (style, half-pixel radius, 7.5° light direction, lighting level) into a sprite
  cache and blitted afterwards. A 180-mod system paints in about 5 ms per frame at 1150×780 with software rendering
  (about 30 ms without the cache).
* Quality levels: 0 = flat shapes (fallback for slow machines), 1 = shaded, 2 = surface detail and contact shadows.

## Launch sequence

`MainWindow::launchInstance()` calls `Application::launch()` first: Prism's pipeline starts immediately and handles
accounts, Java, errors and prompts. Only if Prism accepted the launch does `GalaxyView::playLaunchAnimation()` play
(1.6 s: the sun brightens, bodies are pulled in with trails, the sun flashes, the system reassembles). With
*Reduce motion* it is a short sun pulse; it can be turned off. The animation never touches files and never delays or
gates the launch; if launching fails, Prism's error dialogs appear and the galaxy is already back to normal.

## Restarting the game (Orbit)

A game can ask Galaxy to start it again (Orbit does after installing mods or an update of itself): the game gets
`GALAXY_LAUNCHER` (the launcher's program) with Prism's `INST_ID`, runs `<launcher> --launch <INST_ID> --relaunch`
(`--server`/`--world` to come back where it was) and quits. The running launcher gets a `relaunch` message: it waits
for the instance to stop running (up to 2 minutes), then launches it again with the launch mode actually used
(demo stays demo), the same account and offline name (`LaunchController` getters). Other Prism-family launchers have
no `--relaunch`: Orbit's helper waits for the game to exit and runs their plain `--launch`.
`./dev.sh launch-test` with `GALAXY_DEV_EXPECT_RELAUNCH=1` waits for such a relaunch before finishing.

## Developer workflow

See `flatpak/README.md`. Short version:

```sh
cd flatpak
./dev.sh deps        # once
./dev.sh configure   # once
./dev.sh build       # incremental
./dev.sh test        # unit tests
./dev.sh snapshots dev-data/testdata /tmp/shots   # headless UI tour with screenshots
```

`GALAXY_DEV_SNAPSHOTS=<dir>` (optional `GALAXY_DEV_PROFILE=<instance id>`, `GALAXY_DEV_WINDOW_SIZE=WxH`) runs a
scripted tour through the main views, menus and dialogs and writes screenshots (`ui/galaxy/GalaxyDevTour`). It only
navigates, hovers, opens and dismisses dialogs, and plays the cosmetic animation. With `GALAXY_DEV_LAUNCH=1`
(`./dev.sh launch-test`) it then launches the profile for real by clicking its sun, answers Prism's prompts for a
demo launch, waits for the game process, prints evidence from the game log, and stops the game. The game runs on a
private `kwin_wayland --virtual` compositor, not on the desktop. `INSTALLED=1` runs both against the installed
Flatpak instead of the development build. `GALAXY_DEV_THEME=orbit` runs the tour (and the launch) with the Orbit
theme. Every tour ends by switching to the other theme and back at runtime and checks the look, the chrome, the
launcher name, the window title, the menus' style sheet and the saved setting ("Theme switch test"). The tour
also checks that CurseForge's first result for "sodium" is Sodium (with `GALAXY_DEV_CURSEFORGE_KEY`) and that
Gravity Studios offers Orbit on a Minecraft 26.x profile and nothing on others. `GALAXY_DEV_GRAVITY_PROFILE=<id>`
(a Fabric profile for Minecraft 26.2, with `GALAXY_GRAVITY_API_URL` pointing at a development catalogue with its
samples) instead installs an older Orbit (SHA-512 checked, Fabric API from Modrinth, no update metadata) and the
sample shader pack's older version (Gravity metadata written, update to the newer one found).

## Known limitations

* Data packs are per world in Minecraft. The galaxy shows Prism's optional profile-wide data pack folder (enabled per
  profile on its Data Packs page); per-world data packs are managed from the Worlds page.
* The overview shows up to 11 mods per system (the largest) as a summary; the full content appears when entering.
* Clicking a body opens its project page only when Prism has source metadata (installed through the launcher or
  matched by Prism's metadata tools); local files show their details instead.

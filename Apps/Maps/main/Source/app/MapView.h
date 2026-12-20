// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../platform/Version.h"
#include "BinFontText.h"
#include "Debug.h"
#include "FrameOutput.h"
#include "Downloader.h"
#include "Haptic.h"
#include "ElevationJob.h"
#include "GpxImport.h"
#include "Input.h"
#include "WindowDialog.h"
#include "IoTask.h"
#include "BrowsedCounter.h"
#include "LvglTextInput.h"
#include "../ui/BackgroundWork.h"
#include "LabelFontMaker.h"
#include "LabelStore.h"
#include "Navigator.h"
#include "../route/RouteFollower.h"
#include "../ui/NavigationBar.h"
#include "../ui/RouteCard.h"
#include "LocationSource.h"
#include "StallProbe.h"
#include "TileWorker.h"
#include "TrackRecorder.h"

#include "../render/LabelLayout.h"
#include "../tiles/DownloadPlan.h"
#include "../tiles/RegionCatalog.h"
#include "../ui/CatalogBrowser.h"
#include "../ui/SettingsList.h"
#include "../tiles/RegionMeta.h"
#include "../tiles/TileStore.h"
#include "../ui/Canvas.h"
#include "../ui/Controls.h"
#include "../ui/HeadingFilter.h"
#include "../ui/DownloadProgress.h"
#include "../ui/DownloadFrame.h"
#include "../ui/Gestures.h"
#include "../ui/MapOverlay.h"
#include "../ui/PointerAcceleration.h"
#include "../ui/WaypointSheet.h"
#include "../ui/SearchSheet.h"
#include "SearchIndexJob.h"
#include "SearchTask.h"
#include "../search/SearchEngine.h"
#include "../ui/PositionTracker.h"
#include "../ui/Settings.h"
#include "../ui/GpxLayer.h"
#include "../ui/Waypoints.h"
#include "../ui/Widgets.h"

#include <app/event.h>
#include <tactility/device.h>

#include <cstdint>
#include <cstring>

namespace maps {

class LvglMenu;
struct LvglMenuEvent;

struct AffineScratch;

constexpr const char* APP_ID = "tactility.maps";

/**
 * The whole app while it runs fullscreen with LVGL stopped: the map, the menu, the Regions, Settings and About
 * screens, and the download frame, all drawn by the app itself.
 */
/** Positions played from a GPX track, one point a second, for testing navigation indoors ("replay" debug command). */
class ReplaySource final : public PositionSource {
public:
    static constexpr int MAX_POINTS = 2000;
    static constexpr uint32_t STEP_MS = 1000;
    bool load(const char* text, size_t size);
    /** The accuracy reported (0: 5 m) and correlated noise of noiseM metres added to the points (0.4.1). */
    void setNoise(float accuracyM, float noiseM, uint32_t seed);
    void clear() { count = 0; }
    bool isActive() const { return count > 0; }
    int size() const { return count; }
    /** The track point played last, for the log. */
    int pointIndex() const { return lastIndex; }
    PositionRead read(PositionFix& fix) override;

private:
    double points[MAX_POINTS][2] {};
    /** Per point: noise north and east in metres. */
    float noise[MAX_POINTS][2] {};
    float accuracy = 5.0f;
    int count = 0;
    int lastIndex = -1;
    int next = 0;
    uint32_t lastStep = 0;
};

/** What a tile, status item or the corner button of the main menu does; the grid hands it back as a number. */
enum class MenuAction : uint16_t {
    Search,
    Download,
    Maps,
    Waypoints,
    Track,
    Gpx,
    Location,
    Settings,
    About,
    Exit,
    /** The status strip: a running download, then the route. */
    DownloadDetails,
    RouteShow,
    RouteStop,
    RouteClear,
    /** The LVGL menu's Route button: a popup with the route's actions. */
    RouteMenu
};

class MapView {
public:
    /** The output and the input are the caller's, and outlive the view. */
    bool begin(FrameOutput& frameOutput, Input& inputSource, const char* root, const char* dataPath);
    /**
     * Where the map opens instead of the view it showed last: set before begin() (the command line's --lat, --lon,
     * --zoom), marked with a pin. Without a position only the zoom changes; a negative zoom keeps the last one.
     */
    void setStartView(bool hasPosition, double lat, double lon, int startZoom);
    void run();
    void end();

private:
    enum class Screen : uint8_t {
        Map,
        Download,
        Regions,
        Settings,
        About,
        Catalog,
        Waypoints,
        GpxFiles,
        Tracks
    };

    /** What the main menu shows apart from the fixed labels, to tell whether it has to be built again. */
    struct MainMenuState {
        char download[28];
        /** 0: no route, 1: Show route, 2: Stop. */
        uint8_t route;
        bool locationOn;
        /** 0: no track, 1: recording, 2: paused. */
        uint8_t track;
        bool operator==(const MainMenuState& other) const {
            return strcmp(download, other.download) == 0 && route == other.route && locationOn == other.locationOn && track == other.track;
        }
    };

    /** What the LVGL menu shows (LVGL output only). */
    enum class LvglView : uint8_t { None, MainMenu, Page, About };

    enum class Popup : uint8_t {
        Main,
        DownloadChoice,
        Track,
        RegionActions,
        WaypointActions,
        /** A GPX file: show or hide it, follow it. */
        GpxActions,
        /** Where a route starts when there is no GPS fix (M5c). */
        RouteStart,
        /** The route's actions (LVGL menu): show it, stop following it, clear it. */
        RouteActions
    };


    // MapView.cpp: the map itself
    void centerOn(double lat, double lon, int zoom);
    /** Appends " · 812 m" (the ground height) to a sheet's coordinates where heights are on the card. */
    void addHeight(double lat, double lon, char* coordinates, size_t size);
    /**
     * "Navigate here": a route to lat, lon with the profile. With a GPS fix it starts there; without one the app asks
     * where it starts (on the map, the screen centre, or an approximate position), unless ask is false (debug scripts:
     * the screen centre).
     */
    void navigateTo(double lat, double lon, RouteProfile profile, bool ask = true);
    /** Polls the route search: a toast when it ends, the preview when a route was found. */
    void updateNavigation(uint32_t now);
    void fillRouteCard();
    /** Another mode on the card: the same start and goal again; a running search is cancelled first. */
    void chooseRouteMode(RouteProfile next);
    void searchRouteAgain();
    /** Starts the search from a start point; fromPosition: the start follows the position when the profile changes. */
    void requestRoute(double fromLat, double fromLon, bool fromPosition, const char* toast);
    void openRouteStartChoice();
    void chooseRouteStart(int choice);
    /** Picking the start on the map: a tap there, or Enter for the crosshair; Esc cancels. */
    void beginPickStart();
    void endPickStart(bool chosen, double lat, double lon);
    void drawPickStart();
    void fitRoute();
    void handleRouteCardButton(RouteCard::Button button);
    void startNavigation();
    /** The controls laid out for the screen, the menu button below the navigation bar while navigating. */
    void layoutControls();
    /** Centres the map on the position; while navigating the position sits low on the screen, to see ahead. */
    void centerOnPosition();
    void stopNavigation();
    void clearRoute();
    /** A new position while following: the next instruction, off route, arrival. */
    void followRoute(uint32_t now);
    /** The route line, above the roads and below labels and pins. */
    void drawRoute();
    void startReplay(const char* name, float accuracyM = 0.0f, float noiseM = 0.0f, uint32_t seed = 0);
    /** Remembers the centre and zoom, so the map opens there next time. */
    void saveView();
    void setZoom(int zoom, int anchorX, int anchorY);
    /**
     * Zooms by whole levels around a screen point: animated over about 220 ms with the cached tiles scaled, then
     * sharp tiles. Straight to the new level on monochrome and e-paper displays, or with smooth zoom off.
     */
    void zoomBy(int steps, int anchorX, int anchorY);
    bool smoothZoom() const { return settings.smoothPinch && !monochrome; }
    /** Draws the map through the affine compositor while a zoom animation or a pinch runs. */
    void drawScaledMap();
    static const uint16_t* lookupCached(const TileKey& tile, void* context);
    /** Moves the map by a screen offset: on a turned map the keys and fingers move it in screen directions. */
    void pan(double dx, double dy);
    void updateWanted();
    /** Turns the map so that the direction bearing (degrees clockwise from north) is up; animated when wanted. */
    void setBearing(float degrees, bool animate);
    /** Sets the bearing at once; want false leaves the tile list alone (live turning with two fingers). */
    void applyBearing(float degrees, bool want = true);
    static constexpr float TURN_ANIMATION_MS = 300.0f;
    /** The map buttons hide after this long without input; a finished download's card closes this long after. */
    static constexpr uint32_t CONTROLS_HIDE_MS = 10000;
    static constexpr uint32_t CARD_CLOSE_MS = 3000;
    uint32_t downloadCardIdleSince = 0;
    void hideIdleControls(uint32_t now);
    /** Q and E turn the map by this much. */
    static constexpr float KEY_TURN_DEGREES = 15.0f;
    /** How far two fingers must twist before a turned map turns with them. */
    static constexpr float PINCH_TURN_START = 15.0f;
    /** The same for a map that is north up, so a pinch rarely turns it by accident. */
    static constexpr float PINCH_TURN_START_NORTH = 35.0f;
    bool isRotated() const { return bearing != 0.0f; }
    /** A screen offset from the screen centre as a world offset at the current zoom, and back. */
    void screenToWorldOffset(double sx, double sy, double& wx, double& wy) const;
    void worldToScreenOffset(double wx, double wy, double& sx, double& sy) const;
    /** The world pixels at zoom the screen covers, turned or not. */
    void viewBounds(double& left, double& top, double& right, double& bottom) const;
    /** The compass that shows north on a turned map, top right; tapping it turns the map back. */
    Rect compassRect() const;
    void drawCompass();
    void render();
    /** The steps of begin(). */
    bool openDisplay();
    /** Settings, saved view, regions, fonts and the debug script, read on the I/O task. */
    void loadSavedState(const char* root, const char* dataPath);
    /** gpx/ at the top of the data volume (the SD card), where users drop their files. */
    void findGpxFolder();
    void startLabels(const char* root);
    /** Input, buttons, downloader, route search and the stall probes. */
    void startServices(const char* root);
    /**
     * The topmost overlay, which gets taps, clicks and long clicks before anything under it: in the order they are
     * drawn (menu over the cards over the search sheet); Screen when none is open.
     */
    enum class InputLayer : uint8_t {
        Menu,
        DownloadCard,
        WorkCard,
        SearchSheet,
        Screen
    };
    InputLayer inputLayer() const;
    /** The parts of a frame (render). */
    void endAnimations(uint32_t start);
    /** Shows the frame, and takes the buffer for the next one. */
    void presentFrame();
    /** While pinching, zooming or turning: the cached tiles scaled live, with the frame of the download screen. */
    void drawAnimationFrame(uint32_t start);
    /** On the map screen: compass, buttons, crosshair, search pin, sheet, route card, navigation bar, start picking. */
    void drawMapUi();
    /** Over every screen: menus, dialog, prompt and keyboard, cards, toast, pointer. */
    void drawOverlays();
    /** The first complete frame of a view: timing and memory in the log, and browsing gets ready. */
    void noteViewComplete(uint32_t start);
    /** One pass of the map loop (run), step by step. */
    void pollKeys(uint32_t now);
    void updateIdle(uint32_t now);
    /** Downloader, GPX import, search index, track recorder: what other tasks report. */
    void pollServices(uint32_t now);
    /** Gaps, labels, the view's state for the downloader, buttons, light, smoothing, work, navigation. */
    void updateViewState(uint32_t now);
    void pollAppEvents();
    /** The pointer, toasts and the attribution that time out, and tiles that came. */
    void expireOverlays(uint32_t now);
    /** Sleeps until the next input poll, waking early for app events and new positions. */
    void waitForNextPass();
    /** MapDebug.cpp: the debug script's next step when it waits for none. */
    void pollDebug(uint32_t now);
    /** MapDebug.cpp: one step of the debug script (Debug.h). */
    void runDebugStep(const DebugScript::Step& step, uint32_t now);
    void drawMap();
    /** Places the labels of the tiles on screen for the current view, when it settled or new label data came. */
    void placeLabels();
    void updateLabels(uint32_t now);
    /** Uses the label fonts the maker finished: opens their cache files and places the labels again. */
    void pollLabelFonts();
    /** Gives the labels the fonts of the app where they opened, else the system's. */
    void applyLabelFonts();
    void applyLabelSettings();
    /** Frees the POI icons resampled for the screen. */
    void releaseLabelIcons();
    /** Opens the label fonts as the UI's fonts when the frame is scaled up (see FrameOutput::isScaledUp); false otherwise. */
    bool openFrameFonts(const char* root);
    /** Whether the map can be drawn smaller and scaled up (Settings::renderScale). */
    bool renderScaleAvailable() const { return output != nullptr && output->canScale(); }
    int defaultRenderPercent() const { return output != nullptr ? output->defaultRenderPercent() : 100; }
    void drawStatus();
    /** Opens the details of the running download, from a tap on the progress pill or Menu, Download. */
    void openDownloadCard();
    void fillDownloadCard();
    void handleCardButton(DownloadCard::Button button);
    void pollDownloader(uint32_t now);
    /** Hands the tiles that lack detail to the downloader, or says why they stay coarse. */
    void pollGaps(uint32_t now);
    Rect attributionMark() const;
    void readLocation();
    /** Charging, or the battery above the threshold, or no battery reported. */
    static bool powerAllowsUpdates();
    void showToast(const char* text);
    /** The position button and G: not following, following north up, following with the direction of travel up. */
    void startFollowing();
    /** Menu, Location: switches Tactility's location service on or off, the one setting the app changes. */
    void toggleLocation();
    bool markerScreenPosition(int& x, int& y) const;
    void saveShot(const char* name);
    bool isViewComplete();
    static const uint16_t* lookupTile(const TileKey& tile, void* context);
    const uint16_t* findTile(const TileKey& tile);
    void endPinch(float scale, int fromX, int fromY, int toX, int toY);
    bool isFullScreen() const {
        return screen == Screen::Regions || screen == Screen::Settings || screen == Screen::About || screen == Screen::Catalog ||
            screen == Screen::Waypoints || screen == Screen::GpxFiles || screen == Screen::Tracks;
    }

    // MapInput.cpp: keys, trackball and touch
    void handleKey(uint32_t key);
    void handleMapKey(uint32_t key);
    void handleEnter(bool pressed, uint32_t now);
    void handleMouse(uint32_t now);
    void handleTouch(uint32_t now);
    void handleGesture(const Gesture& gesture);
    void handleTap(int x, int y);
    void handleLongPress(int x, int y);
    void markInput(uint32_t now);
    /** A trackball or Enter click: the same as Enter on lists, the map's own action on the map. */
    void click(bool fromPointer);
    void longClick();
    /** A click of the mouse pointer: what a tap at the pointer does, on every screen. */
    void pointerClick();
    /**
     * Moves the pointer, which stops at the screen edges. Returns in overflowX, overflowY how far the movement went
     * past an edge: pushing against an edge moves the map or scrolls a list.
     */
    void moveCursor(int dx, int dy, uint32_t now, int& overflowX, int& overflowY);
    void pressControl(Control control);
    /** A tap or pointer click on the map: buttons and the attribution first. Returns true when something took it. */
    bool pressAt(int x, int y);
    PositionButton positionButton() const;

    // MapScreens.cpp: menu, Regions, Settings, About, download frame
    void openMenu();
    void closeMenu();
    /** The main menu is the tile grid, every other popup a ListView in menu. */
    bool mainMenuOpen() const { return menuOpen && popup == Popup::Main; }
    /** Fills the grid from the current state (tiles, details, status strip), keeping the focus. */
    void buildMainMenu();
    /** The main menu as LVGL tiles, from menuShown. */
    void showLvglMainMenu();
    void openRouteActions();
    /** While the grid is open: builds it again when what it shows has changed. */
    void refreshMainMenu();
    void readMainMenuState(MainMenuState& state);
    void chooseMenuAction(MenuAction action);
    /** Adds a waypoint at the map centre, from the first row of the waypoint list. */
    void addWaypointHere();
    /** The empty waypoint list says how to add one. */
    void drawWaypointsEmpty(Canvas& canvas, const UiTheme& theme);
    void handleListAction(UiAction action);
    /** What Enter, a click, a tap or Back did in the popup that is open. */
    void handlePopupAction(UiAction action);
    /** Opens a popup of kind with a title; rows are added to menu by the caller before layoutPopup(). */
    void beginPopup(Popup kind, const char* title);
    void layoutPopup();
    /** The LVGL menu follows menuOpen, and while it is shown it has the input: its events come here. */
    void pollLvglMenu();
    /**
     * Makes the LVGL menu show what the map's state says, one view at a time: the main menu or a popup while menuOpen,
     * otherwise a list page or About. Nothing while a dialog, prompt or card is open: the map draws those.
     */
    void syncLvgl();
    LvglView wantedLvglView();
    /** newView: it replaces another view, not the same one filled again. Returns false when it couldn't be shown. */
    bool showLvglPage(ListView& list, bool newView);
    bool showLvglAbout(bool newView);
    /** Acts on what the user did in the LVGL view that is shown; debug scripts use it too ("menu"). */
    void dispatchLvglEvent(const LvglMenuEvent& event);
    /** Back one level from a list, the popup or About: Swipe right, < or Esc. */
    void goBack();
    void openRegions();
    void fillRegionList();
    /** The region on the selected row of the list, -1 for a group row or none. */
    int selectedRegion() const;
    /** Selects the row that shows region index (its group's row when it is in one). */
    void selectRegionRow(int index);
    /** The group of maps on row, its actions: open it, show all of it, rename all of it. */
    void openGroupActions(int row);
    void chooseGroupAction(int action);
    /** Every map titled actionGroup gets this title. */
    void renameRegionGroup(const char* title);
    /** Enter, a tap or a long press on a region: what can be done with it. */
    void openRegionActions();
    void chooseRegionAction(int action);
    void askDeleteRegion();
    void deleteRegion();
    bool isOutdated(const RegionMeta& meta) const;
    /** The dialog's main button: delete or update the selected region. */
    void confirmDialog();
    /** Rename the selected region, with a keyboard. */
    void askRenameRegion();
    enum class DialogPurpose : uint8_t {
        Delete,
        Update,
        CatalogDownload,
        DeleteWaypoint,
        CancelDownload,
        Terrain
    };
    enum class PromptPurpose : uint8_t {
        RenameRegion,
        RenameGroup,
        RenameWaypoint,
        CatalogSearch
    };
    /** Shows the text input dialog for purpose. */
    void openPrompt(PromptPurpose purpose, const char* title, const char* message, const char* text);
    /** Shows a window manager alert with confirmLabel and Cancel, for purpose. */
    void openAlert(DialogPurpose purpose, const char* title, const char* message, const char* confirmLabel);
    /** Takes the answer of the window manager dialog that closed, if one did. */
    void pollDialog();
    /** The text input dialog's OK. */
    void confirmPrompt(const char* text);
    void openSettings();
    void fillSettingList();
    void toggleSetting(SettingItem item);
    /** Standard <-> Outdoor (the style button, L), saved with the settings. */
    void switchMapStyle();
    void openAbout();
    void scrollAbout(int lines);
    void drawAbout();
    void closeScreen();
    BoundingBox frameBox() const;
    void drawDownloadFrame();
    void startDownload();
    /** Creates maps/<folder>/ for a new region named after title; the folder name is 8.3-safe and not taken yet. */
    bool makeRegionFolder(const char* title, RegionMeta& meta);
    /** Writes a new region's meta.json, registers it and starts its download. */
    bool beginRegionDownload(RegionMeta& meta);
    // Region catalog: Menu, Download area, Choose region
    bool loadCatalog();
    void openDownloadChoice();
    void openCatalog(int parent);
    void chooseCatalog();
    void catalogBack();
    /** Lays the catalog's list out and shows it. */
    void presentCatalog();
    /** Every catalog region whose name holds the text (case and accents ignored). */
    void openCatalogResults(const char* query);
    /** Works out the highest max zoom of a catalog region within the download limits, and asks to download it. */
    void planCatalogRegion(int index);
    void startCatalogDownload();
    /** The smallest catalog region around a point, as a title for a new download; false without the catalog. */
    bool catalogTitle(double lat, double lon, char* out, size_t size);

    // MapPlaces.cpp: waypoints, track recording, GPX files
    void loadWaypoints();
    void saveWaypoints();
    /** Opens the sheet for a new waypoint at a point: name, coordinates, distance, Save and Cancel. */
    void openNewWaypoint(double lat, double lon, const char* name = nullptr);
    /** How far the placed labels moved with the map since they were placed; false when they are not for this view. */
    bool labelOffset(int& x, int& y) const;
    /** The POI or house number under a screen point, -1 when none. */
    int placeAt(int x, int y) const;
    /** Opens the sheet of a placed POI or house number: name, type, coordinates, distance, Save as waypoint, Close. */
    void openPlaceSheet(int index);
    /**
     * Enter on the map while the controls show: the POI or house number nearest the screen centre (the crosshair),
     * then each next nearest. False when none is near the centre.
     */
    bool selectNearestPlace();
    void selectNextPlace();
    /** The same at my position, P and holding the position button; says why when there is none. */
    void openNewWaypointAtPosition();
    /** Opens the sheet of an existing waypoint: Rename, Delete, Close. */
    void openWaypointSheet(int index);
    // Search (M6, MapSearch.cpp)
    class CardSearchFile;
    bool loadSearchIndexes();
    void releaseSearch();
    SearchOrigin searchOrigin(bool& fromPosition) const;
    void openSearch();
    void closeSearch();
    void layoutSearch();
    void showRecentRows();
    void fillSearchRows(int from, int count, bool more);
    void runSearch();
    void moreSearchResults();
    void searchNearby(int category);
    void openSearchResult(const char* name, const char* type, int32_t x, int32_t y, const int32_t* box, const char* note);
    void chooseSearchRow(int index, bool recent);
    void handleSearchEvent(SearchSheet::Event event);
    void loadRecentSearches();
    void saveRecentSearches();
    /** logInfo, and while a debug script runs also a line in scriptlog.txt (measurements without a serial log). */
    void scriptLog(const char* format, ...);
    void handleSheetButton(WaypointSheet::Button button);
    /** Saves the new waypoint of the sheet and says so. */
    void saveNewWaypoint();
    void openWaypoints();
    void fillWaypointList();
    void goToWaypoint();
    /** Enter, a tap or a long press on a waypoint in the list: Go to, Rename, Delete. */
    void openWaypointActions();
    void chooseWaypointAction(int action);
    void askDeleteWaypoint(int index);
    void deleteWaypoint();
    void askRenameWaypoint(int index);
    void renameWaypoint(const char* name);
    /** The waypoint highlighted in the list, -1 when none. */
    int listedWaypoint() const;
    /** The waypoint pin under a screen point, -1 when none. */
    int waypointAt(int x, int y) const;
    void drawPlaces();
    void drawRecording();
    void openTrackMenu();
    void chooseTrackMenu(int row);
    void openTracks();
    void openGpxFiles();
    void toggleGpxFile();
    void openGpxActions();
    void chooseGpxAction(int action);
    /** Makes a route from the file's first track or route and shows its card, as for a searched route. */
    void followGpxFile(const char* path);
    void pollGpxImport();
    void saveShownGpx();
    void loadShownGpx();
    /** "1.2 km NE" from my position (or the map centre) to a point. */
    void describeDistance(double lat, double lon, char* out, size_t size) const;
    bool worldToScreen(double lat, double lon, float& x, float& y) const;
    void handleDownloadKey(uint32_t key);
    void showRegion(const RegionMeta& meta);
    ListView* activeList();
    /** Sets a list's hint for the inputs this board has. */
    void setListHint(ListView& list, const char* keyHint, const char* touchHint);

    FrameOutput* output = nullptr;
    IoTask io;
    Input* input = nullptr;
    /** The menus as LVGL widgets (LVGL output only); null when the map draws them. */
    LvglMenu* lvglMenu = nullptr;
    /** What the LVGL menu shows, as syncLvgl() last made it. */
    LvglView lvglView = LvglView::None;
    /** The menu or popup was filled again: syncLvgl() shows it again. */
    bool lvglDirty = false;
    /** The shown page's content, to see when it was filled again. */
    uint32_t lvglSignature = 0;
    /** The vibration motor, on boards that have one: a pulse before each turn, two when off the route or arrived. */
    Haptic haptic;
    /** The step whose turn was felt already (-2: none). */
    int hapticStep = -2;
    BinFontText normalFont;
    BinFontText smallFont;
    BinFontText largeFont;
    /** Label fonts made from the app's assets, with Latin Extended-A (the system fonts stop at Latin-1). */
    BinFontText labelFonts[3];
    /** The waypoint and place sheet shows names: in the app's label font once it is made (Tactility's UI font stops at Latin-1). */
    Font& sheetFont() { return labelFonts[1].isOpen() ? static_cast<Font&>(labelFonts[1]) : overlay.font(); }
    LabelFontMaker fontMaker;
    /** Browsed tiles inside the download frame, for its estimate. */
    BrowsedCounter browsedCounter;
    /**
     * What the app does in the background, shown as a small amber dot in the top-left corner (pulsing on colour
     * displays) that opens a card listing it. Hidden while the progress pill or the controls show.
     */
    BackgroundWork work;
    WorkCard workCard;
    bool workDotShown = false;
    uint32_t lastWorkPulse = 0;
    /** Where the position sits while navigating, as a share of the screen height from the top: more map ahead. */
    static constexpr double NAVIGATION_POSITION_Y = 0.72;
    static constexpr int WORK_DOT_X = 8;
    static constexpr int WORK_DOT_Y = 8;
    /** Whether drawStatus drew its pill this frame. */
    bool statusShown = false;
    void updateWork(uint32_t now);
    void drawWorkDot();
    /** Debug scripts: PSRAM held in 64 KB pieces until no free block is largest bytes, given back when the map closes. */
    void squeezeMemory(size_t largest);
    static constexpr int MAX_SQUEEZED = 64;
    void* squeezed[MAX_SQUEEZED] {};
    int squeezedCount = 0;
    /** Bit i: label font i has no cache file yet, so the maker has to make it. */
    unsigned missingLabelFonts = 0;
    bool labelFontsApplied = false;
    LabelStore labelStore;
    LabelLayout labels;
    bool labelsReady = false;
    /** The view the labels were placed for; they move with the map until it settles again. */
    double labelCenterX = 0.0;
    double labelCenterY = 0.0;
    int labelZoom = -1;
    uint32_t labelGeneration = 0;
    uint32_t lastLabelPlace = 0;
    MapOverlay overlay;
    Canvas canvas;
    UiTheme theme {};
    TileStore store;
    TileWorker worker;
    Navigator navigator;
    bool navigatorStarted = false;
    /** A debug script waits for the route search ("waitroute"). */
    bool waitingRoute = false;
    RouteCard routeCard;
    NavigationBar navBar;
    RouteFollower follower;
    bool navigating = false;
    bool recalculating = false;
    /** A search this view asked for (not a bench run) is running. */
    bool routeRequested = false;
    /** A mode was chosen while a search ran: a new search starts once it has stopped. */
    bool restartRoute = false;
    /** A GPX track is being read for following; a mode chosen meanwhile waits for it (fillRouteCard applies it). */
    bool trackLoading = false;
    bool trackModePending = false;
    RouteProfile pendingTrackMode = RouteProfile::Walk;
    uint32_t lastRecalculation = 0;
    /** The last recalculation gave no route: the bar says so instead of "recalculating". */
    bool recalculationFailed = false;
    /** Lines of the navigation log (navlog.txt) not yet on the card, and when they were written last. */
    char navLog[3072] = "";
    size_t navLogUsed = 0;
    /** Failed writes of the log in a row: the lines are kept for a few tries, then dropped. */
    uint8_t navLogFailures = 0;
    uint32_t navLogFlushedAt = 0;
    void flushNavLog();
    int64_t lastFollowFixMs = -1;
    uint32_t lastFollowAt = 0;
    uint32_t lastFollowSignature = 0;
    uint32_t arrivedAt = 0;
    double goalLat = 0.0;
    double goalLon = 0.0;
    RouteProfile routeProfile = RouteProfile::Walk;
    /** The start of the last route asked for, and whether it was the position. */
    double startLat = 0.0;
    double startLon = 0.0;
    bool startFromPosition = false;
    bool pickingStart = false;
    NavigationBar pickBar;
    /** Large: in PSRAM with the view. */
    ReplaySource replay;
    bool replaying = false;
    Downloader downloader;
    DebugScript script;
    Screen screen = Screen::Map;
    /** A full screen opened from the menu goes back to the menu, one opened from the map back to the map. */
    bool returnToMenu = false;
    /** The popup over the screen: the menu, its sub-menus, or the actions of a row in a list. */
    ListView menu;
    /** The main menu: open when menuOpen and popup is Main. */
    /** The action focused when the main menu was left, so it opens there again. */
    uint16_t lastMenuFocus = 0xFFFF;
    MainMenuState menuShown {};
    bool menuOpen = false;
    Popup popup = Popup::Main;
    static constexpr int MAX_POPUP_ACTIONS = 16;
    int popupActions[MAX_POPUP_ACTIONS] {};
    int popupActionCount = 0;
    HeaderLayout aboutHeader {};
    ListView regionList;
    RegionMeta regions[TileStore::MAX_REGIONS] {};
    int regionCount = 0;
    /** The folder of the region whose actions popup is open: the list can be rebuilt while it is open. */
    char actionRegion[REGION_NAME_MAX + 1] {};
    /**
     * Maps with the same title are one row of the list (regionRows), opened to list them on their own: the rows,
     * the title of the group listed (empty for all maps) and the group whose actions popup or rename prompt is open.
     */
    RegionRow regionRowList[TileStore::MAX_REGIONS] {};
    int regionRowCount = 0;
    char regionGroup[sizeof(RegionMeta::title)] = "";
    char actionGroup[sizeof(RegionMeta::title)] = "";
    ListView settingList;
    char catalogPath[PATH_MAX_LENGTH] = "";
    FileBuffer catalogFile;
    RegionCatalog catalog;
    /** The catalog's list: continents, a region's parts, search results. */
    CatalogBrowser catalogBrowser;
    struct CatalogPlan {
        int region;
        int maxZoom;
        int64_t tiles;
        uint64_t bytes;
    };
    CatalogPlan catalogPlan {};

    Waypoints waypoints;
    /** The waypoint whose sheet is open, -1 for none or a new one. */
    int selectedWaypoint = -1;
    /** The waypoint a rename or delete is asked for, from the sheet or the list. */
    int editingWaypoint = -1;
    WaypointSheet sheet;
    SearchSheet searchSheet;
    SearchEngine* searchEngine = nullptr;
    SearchTask searchTask;
    SearchResult* searchResults = nullptr;
    int searchResultCount = 0;
    CardSearchFile* searchFiles[SEARCH_MAX_INDEXES] {};
    int searchFileCount = 0;
    RecentSearches* recentSearches = nullptr;
    /** The place of the last search result, marked on the map until another sheet opens. */
    double searchPinLat = 0.0;
    double searchPinLon = 0.0;
    bool searchPinShown = false;
    /** The places Enter walks through, nearest the centre first, and the one shown. */
    static constexpr int MAX_PLACE_ORDER = 16;
    int placeOrder[MAX_PLACE_ORDER] {};
    int placeOrderCount = 0;
    int placeOrderIndex = 0;
    double sheetLat = 0.0;
    double sheetLon = 0.0;
    ListView waypointList;
    int waypointRows[ListView::MAX_ITEMS] {};
    TrackRecorder recorder;
    ListView trackList;
    struct GpxFile {
        char name[48];
        bool shown;
        bool failed;
        GpxLayer* layer;
    };
    static constexpr int MAX_GPX_FILES = 16;
    GpxFile gpxFiles[MAX_GPX_FILES] {};
    int gpxFileCount = 0;
    ListView gpxList;
    GpxImport gpxImport;
    /** The elevation profile of the route on the card (Settings, Terrain). */
    ElevationJob elevationJob;
    void pollElevation();
    /** The offline search indexes, built in idle time (M6). */
    SearchIndexJob searchIndexJob;
    /** A build is due: at start, and after a download or an update ended. */
    bool searchIndexDue = true;
    /** No new build before this time after a failed one. */
    uint32_t searchIndexRetryAt = 0;
    bool waitingSearchIndex = false;
    /** waittrails: the script waits until a trails query runs, or this time (0: not waiting). */
    uint32_t waitingTrailsUntil = 0;
    /** When mirrored log lines (logmirror) last went to scriptlog.txt. */
    uint32_t lastMirrorFlush = 0;
    Downloader::State searchIndexDownloadState = Downloader::State::Idle;
    void pollSearchIndex(uint32_t now);
    void startSearchIndex(bool force, const char* only = nullptr);
    void checkFile(const char* name);
    int gpxImporting = -1;
    char gpxFolder[PATH_MAX_LENGTH] = "";
    /** The alert, text input or popup that is open, from the window manager. */
    WindowDialog dialog;
    enum class DialogUse : uint8_t { Alert, Prompt, Popup };
    DialogUse dialogUse = DialogUse::Alert;
    DialogPurpose dialogPurpose = DialogPurpose::Delete;
    PromptPurpose promptPurpose = PromptPurpose::RenameRegion;
    int aboutScroll = 0;
    int aboutLines = 0;
    char* aboutBuffer = nullptr;
    DownloadLayout downloadView {};
    Downloader::Status lastStatus {};
    /** The display title of the region in lastStatus, read from its meta.json when the region changes. */
    char statusTitle[48] = "";
    char statusTitleOf[REGION_NAME_MAX + 1] = "";
    /** The region of the download that was paused from the details card, so it can be resumed there. */
    char pausedRegion[REGION_NAME_MAX + 1] = "";
    char cancelRegion[REGION_NAME_MAX + 1] = "";
    /** The folder of the map a region dialog or rename prompt was opened for: the list can change while it is open. */
    char dialogRegion[REGION_NAME_MAX + 1] = "";
    /** The index of dialogRegion in regions, -1 when it is gone. */
    int dialogRegionIndex() const;
    TransferRate transferRate;
    DownloadCard downloadCard;
    Rect pillRect {};
    int browseDone = 0;
    int browseTotal = 0;
    bool lastBrowsing = false;
    int lastBrowseDone = 0;
    int lastBrowseTotal = 0;
    uint32_t lastStatusPoll = 0;
    uint32_t lastGapPoll = 0;
    uint32_t lastGapHint = 0;
    uint32_t messageUntil = 0;
    bool resumeChecked = false;
    /** A download that failed tries again at this time (0: none planned); retries counts the tries since the last success. */
    uint32_t retryAt = 0;
    int retries = 0;
    const Palette* palette = nullptr;
    bool monochrome = false;
    uint16_t* frame = nullptr;
    uint16_t* preview = nullptr;
    AffineScratch* scratch = nullptr;
    int width = 0;
    int height = 0;
    double centerX = 0.0;
    double centerY = 0.0;
    int zoom = 14;
    bool dirty = true;
    bool exitRequested = false;
    char rootPath[PATH_MAX_LENGTH] = "";
    TaskEventGroup eventGroup {};
    bool eventGroupReady = false;
    AppEventSubscription appEvents {};
    bool subscribed = false;
    Settings settings;
    StallProbe probe;
    SavedView savedView;
    bool hasSavedView = false;
    bool hasStartPosition = false;
    double launchLat = 0.0;
    double launchLon = 0.0;
    int startZoom = -1;
    /** The command line's position, marked with a pin for the whole session. */
    bool launchPinShown = false;
    bool viewReady = false;
    LocationSource location;
    PositionTracker position;
    uint32_t lastLocationCheck = 0;
    char toastText[96] = "";
    uint32_t toastUntil = 0;
    bool following = false;
    /** While following: the map turns to the GPS course (smoothed, held while slow). */
    bool headingUp = false;
    HeadingFilter headingFilter;
    /** Degrees clockwise from north of the direction at the top of the screen, with its cosine and sine. */
    float bearing = 0.0f;
    float bearingCos = 1.0f;
    float bearingSin = 0.0f;
    /**
     * Screen pixels per map pixel, from the display's density: tiles are drawn at 256 pixels as on the T-Deck (143 dpi)
     * and shown magnified, so a dense screen shows the same map, as large, instead of more of it smaller. Text, icons
     * and lines drawn over the map are sized by it too (ui()).
     */
    float magnify = 1.0f;
    /** A size in pixels as on the T-Deck, for this screen. */
    float ui(float pixels) const { return pixels * magnify; }
    int ui(int pixels) const { return static_cast<int>(pixels * magnify + 0.5f); }
    /** Turning to a new bearing over TURN_ANIMATION_MS, drawn from cached tiles like the zoom animation. */
    struct TurnAnimation {
        bool active;
        float from;
        float to;
        uint32_t startMs;
        int frames;
        uint32_t composeMs;
    };
    TurnAnimation turn {};
    /**
     * A turned view is drawn nearest pixel while it moves; once it settles with all tiles ready, it is drawn again with
     * bilinear sampling, and stays so while this view (centre, zoom, bearing) is unchanged.
     */
    struct SmoothView {
        bool valid;
        double centerX;
        double centerY;
        int zoom;
        float bearing;
        bool logged;
    };
    SmoothView smooth {};
    bool isSmoothView() const;
    /** Text can be typed: on a keyboard, or on the on-screen keyboard of a touch screen. */
    bool canType() const { return input->hasKeyboard() || input->hasTouch(); }
    /** The on-screen keyboard shows while a text field is open on a board with a touch screen and no keyboard. */
    bool wantsTouchKeyboard() const;
    /** Shows or hides the system's on-screen keyboard, and lays out the open text field above it. */
    void syncTouchKeyboard();
    /** What was typed on the on-screen keyboard goes to the open text field, as keys. */
    void pollTouchKeyboard();
    /** The text of the field that gets the keys: the search sheet's, else the waypoint sheet's name. */
    const char* touchKeyboardField() const;
    /** Rows of the screen above the on-screen keyboard (height when it is hidden). */
    int rowsAboveKeyboard();
    /** The text the field and the keyboard's textarea last agreed on. */
    char keyboardText[LvglTextInput::TEXT_SIZE] = "";
    /** A touch played by a debug script (tap, hold, drag, pinch, twist), read instead of the touch screen. */
    DebugScript::Step syntheticTouch {};
    uint32_t syntheticTouchStart = 0;
    bool syntheticTouchActive = false;
    bool syntheticTouchEnded = false;
    void syntheticTouchState(uint32_t now, TouchState& state);
    void updateSmooth(uint32_t now);
    /** Height and trail files that arrived and are not drawn yet (pollDownloader). */
    static constexpr int MAX_PENDING_TERRAIN = 16;
    static constexpr uint32_t TERRAIN_REDRAW_MAX_MS = 8000;
    TileKey pendingTerrain[MAX_PENDING_TERRAIN] {};
    int pendingTerrainCount = 0;
    bool pendingTerrainAll = false;
    uint32_t pendingTerrainSince = 0;
    /** The bearing the labels were placed for. */
    float labelBearing = 0.0f;
    Attribution attribution;
    Rect attributionBar {};
    Controls controls;
    /** The pointer of a trackball in mouse mode, shown while the controls are. */
    bool cursorShown = false;
    /** When the pointer last moved; it hides after POINTER_HIDE_MS without movement. */
    uint32_t cursorMovedAt = 0;
    int cursorX = 0;
    int cursorY = 0;
    bool enterHeld = false;
    bool enterLong = false;
    uint32_t enterDownAt = 0;
    uint32_t enterSeenAt = 0;
    bool mouseHeld = false;
    uint32_t mouseDownAt = 0;
    bool mouseLong = false;
    /** The pointer moved while its button was held: the map was dragged, the release is no click. */
    bool mouseDragged = false;
    int mouseDragDistance = 0;
    int mouseRowAccumulator = 0;
    PointerAcceleration pointerAcceleration;
    Gestures gestures;
    int dragRowAccumulator = 0;
    bool pinching = false;
    /** Two-finger turning: starts only past PINCH_TURN_START degrees of twist, so a pinch does not turn the map. */
    bool pinchTurning = false;
    float pinchStartBearing = 0.0f;
    float pinchTwistStart = 0.0f;
    /** The world point at zoom under the fingers when the pinch started. */
    double pinchWorldX = 0.0;
    double pinchWorldY = 0.0;
    /** A zoom animation: the map at zoom (the target) magnified by a scale that eases from fromScale to 1. */
    struct ZoomAnimation {
        bool active;
        uint32_t startMs;
        float fromScale;
        float anchorX;
        float anchorY;
        double worldX;
        double worldY;
        int frames;
        uint32_t composeMs;
        uint32_t slowestFrameMs;
        /** Where the slowest frame spent its time. */
        uint32_t slowestLockMs;
        uint32_t slowestComposeMs;
        uint32_t frameLockMs;
        uint32_t frameComposeMs;
    };
    ZoomAnimation animation {};
    bool pinchStepped = false;
    float pinchScale = 1.0f;
    int pinchStartX = 0;
    int pinchStartY = 0;
    int pinchX = 0;
    int pinchY = 0;
    uint32_t lastInputAt = 0;
    uint32_t lastRecordingDraw = 0;
    bool updatesAllowed = false;
    uint32_t lastPowerCheck = 0;
    bool idle = false;
    uint32_t viewChangedAt = 0;
    bool browsingPrepared = false;
    uint32_t frameLockMs = 0;
    uint32_t frameComposeMs = 0;
    bool viewTimed = true;
    bool waitingIdle = false;
};

} // namespace maps

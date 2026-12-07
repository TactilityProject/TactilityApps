// SPDX-License-Identifier: GPL-3.0-or-later
// Navigation on the map (M5c-3, M5c-4): asking for a route, its preview, drawing it and following it.
#include "MapView.h"
#include "../ui/Metrics.h"

#include "../platform/Platform.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace maps {

namespace {

/** Route colours: a clear blue with a white casing; passed parts grey while following. */
constexpr uint16_t ROUTE_COLOR = 0x1B3F;
constexpr uint16_t ROUTE_CASING = 0xFFFF;
constexpr uint16_t ROUTE_PASSED = 0x9CF3;
constexpr float ROUTE_WIDTH = 5.0f;
constexpr float ROUTE_CASING_WIDTH = 8.0f;
constexpr uint32_t ARRIVED_BAR_MS = 8000;
constexpr char CAR_NOTE[] = "Car routes follow road types only, without turn restrictions or access rules.";

double worldOfUnits(int32_t units, int zoom) {
    // Graph units: 4096 per z14 tile; world pixels: 256 per tile at the view zoom
    return std::ldexp(static_cast<double>(units), zoom - 14 - 4);
}

} // namespace

// ---------------------------------------------------------------------------------------------------------------
// GPX replay: positions from a GPX file, one point a second, for testing navigation indoors

bool ReplaySource::load(const char* text, size_t size) {
    count = 0;
    next = 0;
    // strstr and strtod need an end: the file's bytes have none, so the text is copied with one
    char* copy = static_cast<char*>(largeAlloc(size + 1));
    if (copy == nullptr) {
        return false;
    }
    memcpy(copy, text, size);
    copy[size] = '\0';
    const char* cursor = copy;
    const char* end = copy + size;
    while (cursor < end && count < MAX_POINTS) {
        const char* at = strstr(cursor, "<trkpt");
        if (at == nullptr || at >= end) {
            break;
        }
        const char* close = strchr(at, '>');
        if (close == nullptr) {
            break;
        }
        const char* lat = strstr(at, "lat=\"");
        const char* lon = strstr(at, "lon=\"");
        if (lat != nullptr && lon != nullptr && lat < close && lon < close) {
            points[count][0] = strtod(lat + 5, nullptr);
            points[count][1] = strtod(lon + 5, nullptr);
            count++;
        }
        cursor = close + 1;
    }
    largeFree(copy);
    setNoise(0.0f, 0.0f, 0);
    return count > 1;
}

void ReplaySource::setNoise(float accuracyM, float noiseM, uint32_t seed) {
    accuracy = accuracyM > 0.0f ? accuracyM : 5.0f;
    // Correlated noise as from a GPS: each second keeps 80 % of the last offset (AR(1)), with a standard deviation of noiseM
    uint32_t state = seed != 0 ? seed : 12345u;
    auto uniform = [&]() {
        state = state * 1664525u + 1013904223u;
        return (static_cast<float>(state >> 8) + 0.5f) / 16777216.0f;
    };
    auto gaussian = [&]() { return std::sqrt(-2.0f * std::log(uniform())) * std::cos(6.2831853f * uniform()); };
    const float keep = 0.8f;
    const float fresh = std::sqrt(1.0f - keep * keep);
    float north = noiseM > 0.0f ? noiseM * gaussian() : 0.0f;
    float east = noiseM > 0.0f ? noiseM * gaussian() : 0.0f;
    for (int i = 0; i < count; i++) {
        if (noiseM > 0.0f && i > 0) {
            north = keep * north + fresh * noiseM * gaussian();
            east = keep * east + fresh * noiseM * gaussian();
        }
        noise[i][0] = north;
        noise[i][1] = east;
    }
}

PositionRead ReplaySource::read(PositionFix& fix) {
    if (count == 0) {
        return PositionRead::NoFix;
    }
    // The point for the time since the replay started, however often the position is read
    const uint32_t now = nowMs();
    if (next == 0) {
        next = 1;
        lastStep = now;
    }
    const int index = std::min(count - 1, static_cast<int>((now - lastStep) / STEP_MS));
    const int previous = std::max(0, index - 1);
    lastIndex = index;
    fix = {};
    const double cosLat = std::cos(points[index][0] * 3.14159265358979 / 180.0);
    fix.latitude = points[index][0] + noise[index][0] / 111320.0;
    fix.longitude = points[index][1] + noise[index][1] / (111320.0 * cosLat);
    fix.accuracy = accuracy;
    // Course and speed from the step since the last point
    const double dy = (points[index][0] - points[previous][0]) * 111320.0;
    const double dx = (points[index][1] - points[previous][1]) * 111320.0 * std::cos(points[index][0] * 3.14159265358979 / 180.0);
    fix.speed = static_cast<float>(std::sqrt(dx * dx + dy * dy) * 1000.0 / STEP_MS);
    fix.course = fix.speed > 0.1f ? static_cast<float>(std::fmod(std::atan2(dx, dy) * 180.0 / 3.14159265358979 + 360.0, 360.0)) : NAN;
    fix.timeMs = static_cast<int64_t>(now);
    return PositionRead::Fix;
}

void MapView::startReplay(const char* name, float accuracyM, float noiseM, uint32_t seed) {
    if (strcmp(name, "stop") == 0) {
        replay.clear();
        replaying = false;
        showToast("Replay stopped");
        return;
    }
    char path[PATH_MAX_LENGTH];
    snprintf(path, sizeof(path), "%s/%s", rootPath, name);
    FileBuffer file;
    auto read = [&]() { return io.readFile(path, file); };
    if (!runOnCard(io, read) || !replay.load(reinterpret_cast<const char*>(file.bytes()), file.size())) {
        showToast("Replay: no track points in that file");
        return;
    }
    replay.setNoise(accuracyM, noiseM, seed);
    replaying = true;
    scriptLog("Replay: %d points from %s, accuracy %.0f m, noise %.0f m", replay.size(), path, static_cast<double>(accuracyM),
        static_cast<double>(noiseM));
}

// ---------------------------------------------------------------------------------------------------------------

void MapView::navigateTo(double lat, double lon, RouteProfile profile, bool ask) {
    goalLat = lat;
    goalLon = lon;
    routeProfile = profile;
    sheet.close();
    if (position.hasFix() && position.state() == PositionState::Precise) {
        requestRoute(position.fix().latitude, position.fix().longitude, true, nullptr);
    } else if (!ask) {
        requestRoute(worldYToLat(centerY, zoom), worldXToLon(centerX, zoom), false, "No position: the route starts at the screen centre");
    } else {
        openRouteStartChoice();
    }
}

void MapView::followGpxFile(const char* path) {
    if (!navigator.requestTrack(path)) {
        showToast("A route is being searched already");
        return;
    }
    // Back on the map: the card of the route comes when the file is read, as for a searched route
    stopNavigation();
    screen = Screen::Map;
    returnToMenu = false;
    sheet.close();
    recalculating = false;
    routeRequested = true;
    restartRoute = false;
    startFromPosition = true;
    trackLoading = true;
    trackModePending = false;
    // A track is shown as Walk until it is read: the mode kept here must say the same, or choosing the mode that was
    // last used (Bike, say) would look like no change
    routeProfile = RouteProfile::Walk;
    routeCard.open("", nullptr);
    routeCard.setMode(static_cast<int>(RouteProfile::Walk));
    routeCard.setBusy(true);
    routeCard.layout(width, height, sheetFont());
    dirty = true;
}

void MapView::requestRoute(double fromLat, double fromLon, bool fromPosition, const char* toast) {
    if (!navigator.request(fromLat, fromLon, goalLat, goalLon, routeProfile)) {
        showToast("A route is being searched already");
        return;
    }
    startLat = fromLat;
    startLon = fromLon;
    startFromPosition = fromPosition;
    recalculating = false;
    routeRequested = true;
    restartRoute = false;
    routeCard.open("", nullptr);
    routeCard.setMode(static_cast<int>(routeProfile));
    routeCard.setBusy(true);
    routeCard.layout(width, height, sheetFont());
    if (toast != nullptr) {
        showToast(toast);
    }
    dirty = true;
}

namespace {

constexpr int START_ON_MAP = 0;
constexpr int START_CENTRE = 1;
constexpr int START_POSITION = 2;

} // namespace

void MapView::openRouteStartChoice() {
    // No GPS fix: where does the route start
    beginPopup(Popup::RouteStart, "Route from");
    menu.add("Choose on the map", input->hasTouch() ? "tap it" : "crosshair");
    popupActions[popupActionCount++] = START_ON_MAP;
    menu.add("Screen centre");
    popupActions[popupActionCount++] = START_CENTRE;
    if (position.hasFix()) {
        // An approximate position (Wi-Fi or IP based): offered with how far off it may be
        char accuracy[24];
        formatDistance(position.fix().accuracy, accuracy, sizeof(accuracy));
        char detail[32];
        snprintf(detail, sizeof(detail), "\xC2\xB1%s", accuracy);
        menu.add("My position", detail);
        popupActions[popupActionCount++] = START_POSITION;
    }
    layoutPopup();
}

void MapView::chooseRouteStart(int choice) {
    switch (choice) {
        case START_ON_MAP:
            beginPickStart();
            break;
        case START_CENTRE:
            requestRoute(worldYToLat(centerY, zoom), worldXToLon(centerX, zoom), false, nullptr);
            break;
        case START_POSITION:
            if (position.hasFix()) {
                requestRoute(position.fix().latitude, position.fix().longitude, true, "Route from your approximate position");
            }
            break;
        default:
            break;
    }
}

void MapView::beginPickStart() {
    pickingStart = true;
    routeCard.close();
    following = false;
    controls.hide();
    // Short: the bar has room for about 35 characters a line on the T-Deck
    pickBar.set(Turn::Arrive, "Where does the route start?",
        input->hasTouch() && input->hasKeyboard() ? "Tap it, or Enter for the +" :
        input->hasTouch()                       ? "Tap it on the map" :
                                                 "Move the map, then Enter");
    dirty = true;
}

void MapView::endPickStart(bool chosen, double lat, double lon) {
    pickingStart = false;
    dirty = true;
    if (chosen) {
        requestRoute(lat, lon, false, nullptr);
    }
}

void MapView::drawPickStart() {
    // The crosshair the start is taken from, and the bar saying what to do
    const auto x = static_cast<float>(width / 2);
    const auto y = static_cast<float>(height / 2);
    canvas.line(x - metrics::px(9.0f), y, x + metrics::px(9.0f), y, metrics::px(4.0f), theme.panel);
    canvas.line(x, y - metrics::px(9.0f), x, y + metrics::px(9.0f), metrics::px(4.0f), theme.panel);
    canvas.line(x - metrics::px(8.0f), y, x + metrics::px(8.0f), y, metrics::px(2.0f), theme.text);
    canvas.line(x, y - metrics::px(8.0f), x, y + metrics::px(8.0f), metrics::px(2.0f), theme.text);
    pickBar.draw(canvas, sheetFont(), theme, width);
}

void MapView::pollElevation() {
    if (elevationJob.state() != ElevationJob::State::Done) {
        return;
    }
    elevationJob.acknowledge();
    if (routeCard.isOpen()) {
        routeCard.setElevation(&elevationJob.profile());
        routeCard.layout(width, height, sheetFont());
        dirty = true;
    }
}

void MapView::fillRouteCard() {
    navigator.lock();
    const Route& route = navigator.route();
    char distance[16];
    char time[24];
    formatDistance(route.lengthM, distance, sizeof(distance));
    formatDuration(route.seconds, time, sizeof(time));
    const RouteProfile profile = route.profile;
    const bool track = route.track;
    if (track) {
        // Another mode chosen on the card searches a road route to the track's end; without a fix it starts at the
        // track's start, not at the start of some earlier route
        routePointTo(route.to, goalLat, goalLon);
        routePointTo(route.points[0], startLat, startLon);
        routeProfile = profile;
    }
    navigator.unlock();
    char summary[64];
    snprintf(summary, sizeof(summary), "%s \xC2\xB7 %s \xC2\xB7 %s", distance, time, track ? "GPX track" : routeProfileName(profile));
    routeCard.open(summary, track ? "Follows the track as it is: no turns are announced" : (profile == RouteProfile::Car ? CAR_NOTE : nullptr));
    routeCard.setMode(static_cast<int>(profile));
    // The profile comes a moment later, read from the terrain files in the background
    routeCard.setElevation(nullptr);
    if (settings.terrain) {
        navigator.lock();
        elevationJob.start(worker, navigator.route());
        navigator.unlock();
    } else {
        elevationJob.cancel();
    }
    routeCard.layout(width, height, sheetFont());
    // A mode chosen while the track was read: applied now that the track's end is known
    if (track && trackModePending) {
        trackModePending = false;
        if (pendingTrackMode != profile) {
            chooseRouteMode(pendingTrackMode);
        }
    }
}

void MapView::chooseRouteMode(RouteProfile next) {
    routeProfile = next;
    routeCard.setMode(static_cast<int>(next));
    dirty = true;
    if (trackLoading) {
        // The track goes on loading: cancelling it would route to the goal of an earlier route
        pendingTrackMode = next;
        trackModePending = true;
        routeCard.setBusy(true);
        return;
    }
    if (navigator.state() == Navigator::State::Searching) {
        // The running search stops; the new one starts when it has (updateNavigation)
        navigator.cancel();
        restartRoute = true;
        routeCard.setBusy(true);
        return;
    }
    searchRouteAgain();
}

void MapView::searchRouteAgain() {
    // The same start again: the position when it was the position, else the point chosen
    if (startFromPosition && position.hasFix()) {
        requestRoute(position.fix().latitude, position.fix().longitude, true, nullptr);
    } else {
        requestRoute(startLat, startLon, false, nullptr);
    }
}

void MapView::fitRoute() {
    navigator.lock();
    const Route& route = navigator.route();
    if (route.isEmpty()) {
        navigator.unlock();
        return;
    }
    int32_t minX = INT32_MAX;
    int32_t minY = INT32_MAX;
    int32_t maxX = INT32_MIN;
    int32_t maxY = INT32_MIN;
    for (const RoutePoint& point : route.points) {
        minX = std::min(minX, point.x);
        minY = std::min(minY, point.y);
        maxX = std::max(maxX, point.x);
        maxY = std::max(maxY, point.y);
    }
    navigator.unlock();
    // The largest zoom at which the route's box fits between the mode bar and the card, north up
    const int cardTop = routeCard.isOpen() ? routeCard.bounds().y : height;
    const int barBottom = routeCard.isOpen() ? routeCard.modeBounds().y + routeCard.modeBounds().height : 0;
    // In world pixels, which are magnify screen pixels wide
    const double availableWidth = std::max(40, width - 32) / magnify;
    const double availableHeight = std::max(40, cardTop - barBottom - 24) / magnify;
    int fit = 3;
    for (int z = 18; z >= 3; z--) {
        if (worldOfUnits(maxX - minX, z) <= availableWidth && worldOfUnits(maxY - minY, z) <= availableHeight) {
            fit = z;
            break;
        }
    }
    following = false;
    headingUp = false;
    setBearing(0.0f, false);
    double lat;
    double lon;
    routePointTo({ (minX + maxX) / 2, (minY + maxY) / 2 }, lat, lon);
    centerOn(lat, lon, fit);
    // Moved so the route is in the middle of the space between the bar and the card
    centerY += (height - cardTop - barBottom) / 2.0 / magnify;
    updateWanted();
    dirty = true;
}

void MapView::handleRouteCardButton(RouteCard::Button button) {
    dirty = true;
    switch (button) {
        case RouteCard::Button::Start:
            startNavigation();
            break;
        case RouteCard::Button::Profile:
            // Walk, bike, car in turn: the same destination again (the default stays as Settings has it)
            chooseRouteMode(static_cast<RouteProfile>((static_cast<int>(routeProfile) + 1) % static_cast<int>(RouteProfile::Count)));
            break;
        case RouteCard::Button::Walk:
        case RouteCard::Button::Bike:
        case RouteCard::Button::Car: {
            const auto next = static_cast<RouteProfile>(static_cast<int>(button) - static_cast<int>(RouteCard::Button::Walk));
            // The mode shown already: searched again only when it has no route (failed, or the first search was cancelled)
            if (next != routeProfile || (!routeCard.isBusy() && !routeCard.canStartRoute())) {
                chooseRouteMode(next);
            }
            break;
        }
        case RouteCard::Button::Close:
            routeCard.close();
            break;
        default:
            break;
    }
}

void MapView::startNavigation() {
    routeCard.close();
    navigator.lock();
    follower.begin(navigator.route());
    navigator.unlock();
    navigating = true;
    arrivedAt = 0;
    hapticStep = -2;
    lastRecalculation = 0;
    recalculationFailed = false;
    {
        navigator.lock();
        const Route& started = navigator.route();
        scriptLog("Navigation: started, %s, %.0f m, %u points%s", routeProfileName(started.profile), started.lengthM,
            static_cast<unsigned>(started.points.size()), started.track ? ", GPX track" : "");
        navigator.unlock();
    }
    navBar.showStop(true);
    layoutControls();
    char instruction[NavigationBar::INSTRUCTION_LENGTH];
    char remaining[NavigationBar::REMAINING_LENGTH];
    navigator.lock();
    follower.instruction(navigator.route(), instruction, sizeof(instruction));
    navigator.unlock();
    follower.remaining(remaining, sizeof(remaining));
    navBar.set(follower.status().nextTurn, instruction, remaining);
    if (!position.hasFix()) {
        navBar.setMessage("Waiting for a GPS position");
    }
    // Heading up while moving, like the second press of the position button
    if (position.hasFix()) {
        following = true;
        headingUp = true;
        zoom = std::max(zoom, 16);
        centerOnPosition();
    }
    dirty = true;
}

void MapView::flushNavLog() {
    if (navLogUsed == 0) {
        return;
    }
    char path[PATH_MAX_LENGTH];
    char older[PATH_MAX_LENGTH];
    snprintf(path, sizeof(path), "%s/navlog.txt", rootPath);
    snprintf(older, sizeof(older), "%s/navlog.old", rootPath);
    auto append = [&]() {
        // Two files of at most 512 KB: the trip before stays readable, the card never fills
        uint32_t size = 0;
        if (fileSize(path, size) && size > 512 * 1024) {
            remove(older);
            rename(path, older);
        }
        FILE* file = fopen(path, "a");
        if (file == nullptr) {
            return false;
        }
        const bool ok = fwrite(navLog, 1, navLogUsed, file) == navLogUsed;
        return fclose(file) == 0 && ok;
    };
    // The lines are kept when the write failed (a busy or full card) and tried again with the next ones; after a few
    // failures in a row they are dropped, so a card that never takes them does not make every line a write
    if (runOnCard(io, append, IoPriority::Background) || ++navLogFailures >= 3) {
        navLogUsed = 0;
        navLogFailures = 0;
    }
    navLogFlushedAt = nowMs();
}

void MapView::stopNavigation() {
    if (navigating) {
        scriptLog("Navigation: stopped");
        flushNavLog();
    }
    navigating = false;
    follower.end();
    headingUp = false;
    navBar.showStop(false);
    layoutControls();
    // The position back in the middle
    if (following && position.hasFix()) {
        centerOnPosition();
    }
    dirty = true;
}

void MapView::clearRoute() {
    stopNavigation();
    routeCard.close();
    navigator.clearRoute();
    showToast("Route cleared");
}

void MapView::updateNavigation(uint32_t now) {
    const Navigator::State state = navigator.state();
    if (state == Navigator::State::Done || state == Navigator::State::Failed) {
        const RouteResult result = navigator.takeResult();
        const bool asked = routeRequested;
        routeRequested = false;
        // A track's result: a mode chosen meanwhile is applied by fillRouteCard (only when the track was found)
        const bool trackResult = trackLoading;
        trackLoading = false;
        if (trackResult && result != RouteResult::Found) {
            trackModePending = false;
        }
        if (restartRoute) {
            // Another mode was chosen while it searched
            restartRoute = false;
            searchRouteAgain();
        } else if (!asked) {
            // A bench run from a debug script: nothing to show
        } else if (result == RouteResult::Found) {
            if (recalculating && navigating) {
                navigator.lock();
                follower.begin(navigator.route());
                const float newLength = navigator.route().lengthM;
                navigator.unlock();
                hapticStep = -2;
                recalculationFailed = false;
                scriptLog("Navigation: new route, %.0f m%s, %u ms", newLength, navigator.lastWasRejoin() ? " (back to the old route)" : "",
                    navigator.lastStats().totalMs);
                navBar.setMessage("New route");
            } else {
                fillRouteCard();
                fitRoute();
            }
        } else {
            if (recalculating && navigating) {
                recalculationFailed = true;
                scriptLog("Navigation: no new route: %s", routeResultText(result));
                navBar.setMessage(routeResultText(result));
            } else {
                // The card stays with the reason, so another mode can be tried
                routeCard.setBusy(false);
                routeCard.setCanStart(false);
                routeCard.setSummary(routeResultText(result));
                // Between two towns the way is over the main roads of the zoomed-out map, which must be on the card
                const bool far = (result == RouteResult::NoPath || result == RouteResult::TooLong) && navigator.lastStats().straightM > 15000;
                routeCard.setNote(far ? "For the way between two towns, download the area between them once, zoomed out." : nullptr);
                routeCard.layout(width, height, sheetFont());
                if (!routeCard.isOpen()) {
                    showToast(routeResultText(result));
                }
            }
        }
        recalculating = false;
        dirty = true;
    }
    if (navigating && navLogUsed > 0 && now - navLogFlushedAt >= 30000) {
        flushNavLog();
    }
    // No fix for 2 s (a GPS that stopped sending): the last one counts again, so standing still off the route is noticed
    if (navigating && static_cast<int32_t>(now - lastFollowAt) >= 2000) {
        followRoute(now);
    }
    if (navigating && arrivedAt != 0 && now - arrivedAt >= ARRIVED_BAR_MS) {
        // Arrived: following stops, the line stays until it is cleared
        stopNavigation();
        arrivedAt = 0;
    }
}

void MapView::followRoute(uint32_t now) {
    // The position is read on a timer and on location events: a second call for the same fix (fixes come once a
    // second) must not count as another fix for the off-route rule
    // Signed: the loop passes the time it started, which can be before the follow a location read just did
    if (lastFollowAt != 0 && static_cast<int32_t>(now - lastFollowAt) < 500) {
        return;
    }
    lastFollowAt = now;
    if (!navigating || !position.hasFix() || arrivedAt != 0) {
        return;
    }
    const PositionFix& fix = position.fix();
    navigator.lock();
    const Route& route = navigator.route();
    if (route.isEmpty()) {
        navigator.unlock();
        stopNavigation();
        return;
    }
    // The 2 s timer shows the last fix again: it updates the bar but never counts as another fix
    const bool newFix = fix.timeMs != lastFollowFixMs || fix.timeMs == 0;
    lastFollowFixMs = fix.timeMs;
    const RouteFollower::Status status = follower.update(route, fix.latitude, fix.longitude, fix.accuracy, now, fix.course, fix.speed, newFix);
    // One line per fix while navigating, for tuning the off-route rule (0.4.1)
    // Formatted here, written after the unlock: the log is an SD write and the route lock must not wait for it
    char logLine[224];
    snprintf(logLine, sizeof(logLine), "Follow: route %.1f m, acc %.1f m (fix %.1f), off %.1f m, heading %.0f, side %.1f m, %.1f m/s, away %u%s%s%s, replay %d",
        status.distanceFromRouteM, status.accuracyM, fix.accuracy, status.offM, status.headingDifference, status.sideM, fix.speed,
        static_cast<unsigned>(status.awayFixes), status.awayRule != OffRouteRule::None ? " by " : "",
        status.awayRule != OffRouteRule::None ? offRouteRuleName(status.awayRule) : "", status.weakGps ? ", weak GPS" : "",
        replaying ? replay.pointIndex() : -1);
    char instruction[NavigationBar::INSTRUCTION_LENGTH];
    follower.instruction(route, instruction, sizeof(instruction));
    const bool track = route.track;
    if (track) {
        snprintf(instruction, sizeof(instruction), "Follow the track");
    }
    navigator.unlock();
    scriptLog("%s", logLine);
    char remaining[NavigationBar::REMAINING_LENGTH];
    follower.remaining(remaining, sizeof(remaining));
    switch (status.state) {
        case RouteFollower::State::Arrived:
            navBar.set(Turn::Arrive, "You have arrived", "");
            following = false;
            headingUp = false;
            arrivedAt = now;
            haptic.pulse(2);
            scriptLog("Navigation: arrived");
            break;
        case RouteFollower::State::OffRoute:
            if (track) {
                // A track is followed as it is: no other way to it is searched, the bar says how far it is
                char away[NavigationBar::INSTRUCTION_LENGTH];
                char distance[16];
                formatDistance(status.distanceFromRouteM, distance, sizeof(distance));
                snprintf(away, sizeof(away), "Off the track \xC2\xB7 %s", distance);
                navBar.set(status.nextTurn, away, remaining);
                break;
            }
            // A new route at once, every time the route is left, and always from the position itself (decided
            // 14 Nov: no waiting between new routes, no start ahead of the position). What keeps this from running
            // in circles is that the search is short: back to the old route ahead (Navigator::requestRejoin).
            // Only a search that found no way is not repeated before 5 s: it would fail the same way every second
            // and keep the card and the tile cache's memory busy
            if (!recalculating && navigator.state() == Navigator::State::Idle &&
                (!recalculationFailed || now - lastRecalculation >= 5000)) {
                lastRecalculation = now;
                haptic.pulse(2);
                recalculating = navigator.requestRejoin(fix.latitude, fix.longitude, goalLat, goalLon, routeProfile, status.progressM);
                routeRequested = recalculating;
                scriptLog("Navigation: off route by %.0f m (acc %.1f m, off %.1f m, rule %s), recalculating", status.distanceFromRouteM,
                    status.accuracyM, status.offM, offRouteRuleName(status.firedRule));
            }
            if (recalculating) {
                navBar.setMessage("Off route \xE2\x80\x94 recalculating");
            } else {
                // Not searching (the navigator is busy with something else, or the last search found no way): the bar
                // says what is true, how far the route is
                char away[NavigationBar::INSTRUCTION_LENGTH];
                char distance[16];
                formatDistance(status.distanceFromRouteM, distance, sizeof(distance));
                snprintf(away, sizeof(away), recalculationFailed ? "Off route \xC2\xB7 %s \xC2\xB7 no new route yet" : "Off route \xC2\xB7 %s", distance);
                navBar.set(status.nextTurn, away, remaining);
            }
            break;
        default:
            if (!recalculating) {
                // Weak GPS: the route is followed by projection, off route is not checked
                navBar.set(status.nextTurn, instruction, status.weakGps ? "Weak GPS" : remaining);
                // One pulse as a turn comes near (about 15-20 s ahead at the mode's speed), once per turn
                const float near = routeProfile == RouteProfile::Car ? 200.0f : (routeProfile == RouteProfile::Bike ? 70.0f : 25.0f);
                if (!track && status.nextStep >= 0 && status.nextStep != hapticStep && status.nextTurn != Turn::Straight &&
                    status.toTurnM <= near) {
                    hapticStep = status.nextStep;
                    haptic.pulse(1);
                }
            }
            break;
    }
    // Redrawn when the bar or the state changed, not every second (e-paper)
    const uint32_t signature = (static_cast<uint32_t>(status.state) << 24) ^ (status.weakGps ? 0x800000u : 0u) ^ static_cast<uint32_t>(status.toTurnM) ^
        (static_cast<uint32_t>(status.remainingM) << 8) ^ static_cast<uint32_t>(status.progressM * 10.0f);
    if (signature != lastFollowSignature) {
        lastFollowSignature = signature;
        dirty = true;
    }
}

void MapView::drawRoute() {
    if (!navigator.hasRoute()) {
        return;
    }
    navigator.lock();
    const Route& route = navigator.route();
    if (route.isEmpty()) {
        navigator.unlock();
        return;
    }
    const float passed = navigating ? follower.status().progressM : -1.0f;
    const bool binary = palette->binary;
    // A dark, thick line on monochrome displays; colour with a casing otherwise
    const uint16_t casing = monochrome ? palette->halo : ROUTE_CASING;
    const uint16_t fill = monochrome ? palette->text : ROUTE_COLOR;
    const uint16_t done = monochrome ? palette->halo : ROUTE_PASSED;
    const float fillWidth = binary ? metrics::px(6.0f) : metrics::px(ROUTE_WIDTH);
    const float casingWidth = binary ? metrics::px(9.0f) : metrics::px(ROUTE_CASING_WIDTH);
    auto project = [&](const RoutePoint& point, float& x, float& y) {
        double sx;
        double sy;
        worldToScreenOffset(worldOfUnits(point.x, zoom) - centerX, worldOfUnits(point.y, zoom) - centerY, sx, sy);
        x = static_cast<float>(sx + width / 2.0);
        y = static_cast<float>(sy + height / 2.0);
    };
    // Two passes: the casing under the whole line, then the line, passed parts grey
    for (int pass = 0; pass < 2; pass++) {
        float lastX;
        float lastY;
        project(route.points[0], lastX, lastY);
        for (size_t i = 1; i < route.points.size(); i++) {
            float x;
            float y;
            project(route.points[i], x, y);
            const float dx = x - lastX;
            const float dy = y - lastY;
            if (dx * dx + dy * dy < 4.0f && i + 1 < route.points.size()) {
                continue;
            }
            const bool visible = !((lastX < -10 && x < -10) || (lastY < -10 && y < -10) || (lastX > width + 10 && x > width + 10) ||
                (lastY > height + 10 && y > height + 10));
            if (visible) {
                if (pass == 0) {
                    canvas.line(lastX, lastY, x, y, casingWidth, casing);
                } else {
                    const bool isPassed = passed >= 0.0f && route.distances[i] <= passed;
                    canvas.line(lastX, lastY, x, y, isPassed && !monochrome ? fillWidth - metrics::px(1.0f) : fillWidth, isPassed ? done : fill);
                }
            }
            lastX = x;
            lastY = y;
        }
    }
    // The destination: a ring at the end
    float goalX;
    float goalY;
    project(route.points[route.points.size() - 1], goalX, goalY);
    navigator.unlock();
    canvas.fillCircle(goalX, goalY, metrics::px(6.0f), casing);
    canvas.fillCircle(goalX, goalY, metrics::px(4.0f), fill);
    canvas.fillCircle(goalX, goalY, metrics::px(1.5f), casing);
}

} // namespace maps

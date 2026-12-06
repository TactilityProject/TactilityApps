// SPDX-License-Identifier: GPL-3.0-or-later
// Waypoints, track recording and GPX files on the map.
#include "MapView.h"
#include "../ui/Metrics.h"

#include "../platform/SafeFile.h"

#include "../gpx/Track.h"
#include "../render/PoiTypes.h"
#include "../ui/Pins.h"
#include "../platform/Platform.h"

#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <new>

namespace maps {

namespace {

constexpr int PIN_HIT = 14;
/** A tap this close to a POI or house number picks it; Enter reaches places this far from the crosshair. */
constexpr int PLACE_HIT = 14;
constexpr int PLACE_REACH = 70;
constexpr uint16_t TRACK_COLOR = 0xD8A4;
constexpr uint16_t GPX_TRACK_COLOR = 0x3A7F;
constexpr uint16_t GPX_ROUTE_COLOR = 0xA81F;
constexpr uint16_t PIN_COLOR = 0xFB20;
/** Points of a line closer than this on screen are skipped when drawing. */
constexpr float MIN_STEP_PIXELS = 2.0f;

const char* compass(double bearing) {
    static const char* const NAMES[] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
    return NAMES[static_cast<int>(std::floor((bearing + 22.5) / 45.0)) % 8];
}

void formatCoordinates(double lat, double lon, char* out, size_t size) {
    snprintf(out, size, "%.5f %c  %.5f %c", std::fabs(lat), lat >= 0.0 ? 'N' : 'S', std::fabs(lon), lon >= 0.0 ? 'E' : 'W');
}

void formatDistance(double metres, char* out, size_t size) {
    if (metres < 1000.0) {
        snprintf(out, size, "%d m", static_cast<int>(metres + 0.5));
    } else if (metres < 10000.0) {
        snprintf(out, size, "%.1f km", metres / 1000.0);
    } else {
        snprintf(out, size, "%d km", static_cast<int>(metres / 1000.0 + 0.5));
    }
}

/**
 * Cuts the height off a peak's label ("Kriv\xC3\xA1\xC5\x88 1709 m" -> "Kriv\xC3\xA1\xC5\x88") and returns it, INT32_MIN when the
 * label does not end in one.
 */
int splitPeakHeight(char* name) {
    size_t length = strlen(name);
    if (length < 3 || strcmp(name + length - 2, " m") != 0) {
        return INT32_MIN;
    }
    size_t start = length - 2;
    while (start > 0 && name[start - 1] >= '0' && name[start - 1] <= '9') {
        start--;
    }
    const bool negative = start > 0 && name[start - 1] == '-';
    const size_t digitsEnd = length - 2;
    if (start == digitsEnd || digitsEnd - start > 6) {
        return INT32_MIN;
    }
    int value = 0;
    for (size_t i = start; i < digitsEnd; i++) {
        value = value * 10 + (name[i] - '0');
    }
    size_t cut = negative ? start - 1 : start;
    // The space between the name and the height, unless the label is the height alone
    if (cut > 0 && name[cut - 1] == ' ') {
        cut--;
    } else if (cut > 0) {
        return INT32_MIN;
    }
    name[cut] = '\0';
    return negative ? -value : value;
}

} // namespace

void MapView::addHeight(double lat, double lon, char* coordinates, size_t size) {
    float metres = 0.0f;
    if (!worker.heightAt(lat, lon, metres)) {
        return;
    }
    const size_t used = strlen(coordinates);
    snprintf(coordinates + used, size - used, " \xC2\xB7 %d m", static_cast<int>(std::floor(static_cast<double>(metres) + 0.5)));
}

bool MapView::worldToScreen(double lat, double lon, float& x, float& y) const {
    const double worldSize = std::ldexp(static_cast<double>(TILE_SIZE), zoom);
    double dx = lonToWorldX(lon, zoom) - centerX;
    // The shorter way round the antimeridian
    if (dx > worldSize / 2.0) {
        dx -= worldSize;
    } else if (dx < -worldSize / 2.0) {
        dx += worldSize;
    }
    double sx;
    double sy;
    worldToScreenOffset(dx, latToWorldY(lat, zoom) - centerY, sx, sy);
    x = static_cast<float>(sx + width / 2.0);
    y = static_cast<float>(sy + height / 2.0);
    return x > -20.0f && y > -20.0f && x < width + 20.0f && y < height + 20.0f;
}

void MapView::describeDistance(double lat, double lon, char* out, size_t size) const {
    const bool fromHere = position.hasFix();
    const double fromLat = fromHere ? position.fix().latitude : worldYToLat(centerY, zoom);
    const double fromLon = fromHere ? position.fix().longitude : worldXToLon(centerX, zoom);
    char distance[24];
    formatDistance(distanceMetres(fromLat, fromLon, lat, lon), distance, sizeof(distance));
    snprintf(out, size, "%s %s%s", distance, compass(bearingDegrees(fromLat, fromLon, lat, lon)), fromHere ? "" : " of the centre");
}

// ---------------------------------------------------------------------------------------------------------------
// Waypoints

void MapView::loadWaypoints() {
    char path[PATH_MAX_LENGTH];
    snprintf(path, sizeof(path), "%s/waypoints.gpx", rootPath);
    FileBuffer file;
    auto read = [&] {
        recoverFile(path);
        return file.load(path);
    };
    if (runOnCard(io, read, IoPriority::Background) &&
        !waypoints.load(reinterpret_cast<const char*>(file.bytes()), file.size())) {
        logError("waypoints.gpx is damaged, %d waypoints read", waypoints.count());
    }
}

void MapView::saveWaypoints() {
    ByteWriter text;
    if (!waypoints.save(text, APP_VERSION)) {
        showToast("Could not save the waypoints");
        return;
    }
    char path[PATH_MAX_LENGTH];
    char temporary[PATH_MAX_LENGTH + 8];
    snprintf(path, sizeof(path), "%s/waypoints.gpx", rootPath);
    snprintf(temporary, sizeof(temporary), "%s.tmp", path);
    auto write = [&] { return io.writeFile(path, temporary, text.bytes(), text.size(), false); };
    if (!runOnCard(io, write, IoPriority::Background)) {
        showToast("Could not save the waypoints");
    }
}

void MapView::openNewWaypoint(double lat, double lon, const char* givenName) {
    if (waypoints.count() >= Waypoints::MAX_WAYPOINTS) {
        showToast("200 waypoints is the most, delete some first");
        return;
    }
    sheetLat = lat;
    sheetLon = lon;
    selectedWaypoint = -1;
    char name[WaypointSheet::NAME_LENGTH];
    if (givenName != nullptr && givenName[0] != '\0') {
        snprintf(name, sizeof(name), "%s", givenName);
    } else {
        waypoints.nextName(name, sizeof(name));
    }
    char coordinates[48];
    formatCoordinates(lat, lon, coordinates, sizeof(coordinates));
    addHeight(lat, lon, coordinates, sizeof(coordinates));
    char distance[64];
    describeDistance(lat, lon, distance, sizeof(distance));
    sheet.openNew(name, coordinates, distance, canType());
    sheet.layout(width, height, sheetFont());
    controls.hide();
    dirty = true;
}

void MapView::openNewWaypointAtPosition() {
    if (!position.hasFix() || position.state() == PositionState::Approximate) {
        showToast(position.hasFix() ? "The position is only approximate" : position.unavailableMessage());
        return;
    }
    openNewWaypoint(position.fix().latitude, position.fix().longitude);
}

void MapView::openWaypointSheet(int index) {
    if (index < 0 || index >= waypoints.count()) {
        return;
    }
    const Waypoint& waypoint = waypoints.at(index);
    selectedWaypoint = index;
    sheetLat = waypoint.lat;
    sheetLon = waypoint.lon;
    char coordinates[48];
    formatCoordinates(waypoint.lat, waypoint.lon, coordinates, sizeof(coordinates));
    addHeight(waypoint.lat, waypoint.lon, coordinates, sizeof(coordinates));
    char distance[64];
    describeDistance(waypoint.lat, waypoint.lon, distance, sizeof(distance));
    sheet.openExisting(waypoint.name, coordinates, distance);
    sheet.layout(width, height, sheetFont());
    dirty = true;
}

void MapView::saveNewWaypoint() {
    const int index = waypoints.add(sheetLat, sheetLon, static_cast<int64_t>(time(nullptr)), NAN, sheet.name());
    if (index < 0) {
        showToast("200 waypoints is the most, delete some first");
        return;
    }
    saveWaypoints();
    char text[64];
    snprintf(text, sizeof(text), "%s saved", waypoints.at(index).name);
    showToast(text);
}

void MapView::handleSheetButton(WaypointSheet::Button button) {
    dirty = true;
    switch (button) {
        case WaypointSheet::Button::Save:
            sheet.close();
            saveNewWaypoint();
            break;
        case WaypointSheet::Button::Cancel:
        case WaypointSheet::Button::Close:
            sheet.close();
            selectedWaypoint = -1;
            placeOrderCount = 0;
            break;
        case WaypointSheet::Button::SaveAsWaypoint: {
            // A new waypoint at the place, its name filled in (editable on boards with a keyboard)
            char name[WaypointSheet::NAME_LENGTH];
            snprintf(name, sizeof(name), "%s", sheet.name());
            placeOrderCount = 0;
            openNewWaypoint(sheetLat, sheetLon, name);
            break;
        }
        case WaypointSheet::Button::Rename:
            if (!canType()) {
                showToast("Renaming needs a keyboard");
                break;
            }
            askRenameWaypoint(selectedWaypoint);
            break;
        case WaypointSheet::Button::Delete:
            askDeleteWaypoint(selectedWaypoint);
            break;
        case WaypointSheet::Button::Navigate:
            // "Navigate here", with the profile chosen last
            placeOrderCount = 0;
            selectedWaypoint = -1;
            navigateTo(sheetLat, sheetLon, static_cast<RouteProfile>(std::clamp(settings.routeProfile, 0, 2)));
            break;
        default:
            break;
    }
}

bool MapView::labelOffset(int& x, int& y) const {
    if (!labelsReady || labelZoom != zoom || labelBearing != bearing || labels.count() == 0) {
        return false;
    }
    double moveX;
    double moveY;
    worldToScreenOffset(labelCenterX - centerX, labelCenterY - centerY, moveX, moveY);
    x = static_cast<int>(std::floor(moveX + 0.5));
    y = static_cast<int>(std::floor(moveY + 0.5));
    return true;
}

int MapView::placeAt(int x, int y) const {
    int offsetX;
    int offsetY;
    if (!labelOffset(offsetX, offsetY)) {
        return -1;
    }
    return labels.pick(x, y, PLACE_HIT, offsetX, offsetY);
}

void MapView::openPlaceSheet(int index) {
    PlacedItem item {};
    int offsetX;
    int offsetY;
    if (!labelOffset(offsetX, offsetY) || !labels.item(index, item)) {
        return;
    }
    // The labelled point back into the world
    double worldX;
    double worldY;
    screenToWorldOffset(item.x + offsetX - width / 2.0, item.y + offsetY - height / 2.0, worldX, worldY);
    sheetLon = worldXToLon(centerX + worldX, zoom);
    sheetLat = worldYToLat(centerY + worldY, zoom);
    selectedWaypoint = -1;
    const char* type = item.kind == LabelKind::HouseNumber ? "House number" : poiType(item.poiType).label;
    char name[WaypointSheet::NAME_LENGTH];
    int mappedHeight = INT32_MIN;
    if (item.kind == LabelKind::HouseNumber) {
        snprintf(name, sizeof(name), "No. %s", item.name);
    } else if (item.kind == LabelKind::Peak) {
        // The label is "Name 1234 m" (or "1234 m"): the name goes to the title, the mapped height after the coordinates
        snprintf(name, sizeof(name), "%s", item.name);
        mappedHeight = splitPeakHeight(name);
        if (name[0] == '\0') {
            snprintf(name, sizeof(name), "%s", type);
        }
    } else {
        // A POI without a name is called by its type
        snprintf(name, sizeof(name), "%s", item.name[0] != '\0' ? item.name : type);
    }
    char coordinates[48];
    formatCoordinates(sheetLat, sheetLon, coordinates, sizeof(coordinates));
    if (mappedHeight != INT32_MIN) {
        // The surveyed height of the summit, better than the height files' 30 m grid there
        const size_t used = strlen(coordinates);
        snprintf(coordinates + used, sizeof(coordinates) - used, " \xC2\xB7 %d m", mappedHeight);
    } else {
        addHeight(sheetLat, sheetLon, coordinates, sizeof(coordinates));
    }
    char distance[64];
    describeDistance(sheetLat, sheetLon, distance, sizeof(distance));
    sheet.openPlace(name, type, coordinates, distance);
    sheet.layout(width, height, sheetFont());
    dirty = true;
}

bool MapView::selectNearestPlace() {
    int offsetX;
    int offsetY;
    placeOrderCount = 0;
    if (!labelOffset(offsetX, offsetY)) {
        return false;
    }
    int order[MAX_PLACE_ORDER];
    const int count = labels.byDistance(width / 2, height / 2, order, MAX_PLACE_ORDER, offsetX, offsetY);
    // Only places near the crosshair: farther ones are better reached by panning
    for (int i = 0; i < count; i++) {
        PlacedItem item {};
        labels.item(order[i], item);
        const int dx = item.x + offsetX - width / 2;
        const int dy = item.y + offsetY - height / 2;
        if (dx * dx + dy * dy <= PLACE_REACH * PLACE_REACH) {
            placeOrder[placeOrderCount++] = order[i];
        }
    }
    if (placeOrderCount == 0) {
        return false;
    }
    placeOrderIndex = 0;
    openPlaceSheet(placeOrder[0]);
    return true;
}

void MapView::selectNextPlace() {
    if (placeOrderCount == 0) {
        sheet.close();
        dirty = true;
        return;
    }
    placeOrderIndex = (placeOrderIndex + 1) % placeOrderCount;
    openPlaceSheet(placeOrder[placeOrderIndex]);
}

int MapView::waypointAt(int x, int y) const {
    int best = -1;
    const float hit = metrics::px(static_cast<float>(PIN_HIT));
    float bestDistance = hit * hit;
    for (int i = 0; i < waypoints.count(); i++) {
        float px;
        float py;
        if (!worldToScreen(waypoints.at(i).lat, waypoints.at(i).lon, px, py)) {
            continue;
        }
        // The pin's head is above its point
        const float dx = px - static_cast<float>(x);
        const float dy = py - metrics::px(PIN_HEAD_OFFSET) - static_cast<float>(y);
        if (dx * dx + dy * dy < bestDistance) {
            bestDistance = dx * dx + dy * dy;
            best = i;
        }
    }
    return best;
}

void MapView::openWaypoints() {
    fillWaypointList();
    waypointList.select(0);
    waypointList.setHighlighted(false);
    screen = Screen::Waypoints;
    dirty = true;
}

void MapView::addWaypointHere() {
    // The sheet belongs to the map, so the list closes once it is open (not when the limit stopped it)
    openNewWaypoint(worldYToLat(centerY, zoom), worldXToLon(centerX, zoom));
    if (sheet.isOpen()) {
        returnToMenu = false;
        closeScreen();
    }
}

void MapView::drawWaypointsEmpty(Canvas& canvas, const UiTheme& theme) {
    // Under the "Add waypoint here" row, which is the first row of the list
    int rowTop = 0;
    while (rowTop < height && waypointList.rowAt(width / 2, rowTop) != 0) {
        rowTop++;
    }
    const char* text = "No waypoints yet. Hold the map to add one.";
    Font* font = &overlay.font();
    if (font->textWidth(text) > width - 16) {
        font = &overlay.smallFont();
    }
    const int x = (width - font->textWidth(text)) / 2;
    font->drawText(canvas, std::max(8, x), rowTop + waypointList.rowHeight() + 12, text, theme.muted);
}

void MapView::fillWaypointList() {
    waypointList.clear();
    waypointList.setTitle("Waypoints");
    const double lat = position.hasFix() ? position.fix().latitude : worldYToLat(centerY, zoom);
    const double lon = position.hasFix() ? position.fix().longitude : worldXToLon(centerX, zoom);
    // Row 0 adds a waypoint, so the waypoints start at row 1 (waypointRows[0] stays -1)
    waypointList.add("Add waypoint here");
    waypointRows[0] = -1;
    const int count = waypoints.sortedByDistance(lat, lon, waypointRows + 1, ListView::MAX_ITEMS - 1);
    for (int row = 1; row <= count; row++) {
        const Waypoint& waypoint = waypoints.at(waypointRows[row]);
        char detail[ListView::TEXT_LENGTH];
        describeDistance(waypoint.lat, waypoint.lon, detail, sizeof(detail));
        waypointList.add(waypoint.name, detail);
    }
    setListHint(waypointList, "Enter: actions  R: rename  X: delete", "Tap: actions  Swipe right: back");
    waypointList.layoutFullScreen(width, height, overlay.font());
}

void MapView::goToWaypoint() {
    const int row = waypointList.selected();
    if (row < 0 || row >= waypointList.count()) {
        return;
    }
    const int index = waypointRows[row];
    if (index < 0) {
        return;
    }
    following = false;
    centerOn(waypoints.at(index).lat, waypoints.at(index).lon, std::max(zoom, 14));
    returnToMenu = false;
    screen = Screen::Map;
    openWaypointSheet(index);
    dirty = true;
}

int MapView::listedWaypoint() const {
    const int row = waypointList.selected();
    return row >= 0 && row < waypointList.count() ? waypointRows[row] : -1;
}

void MapView::openWaypointActions() {
    const int row = waypointList.selected();
    if (row < 1 || row >= waypointList.count()) {
        return;
    }
    beginPopup(Popup::WaypointActions, waypoints.at(waypointRows[row]).name);
    // 0 go to, 1 rename, 2 delete; renaming needs a keyboard or a touch screen (its on-screen keyboard)
    menu.add("Go to");
    popupActions[popupActionCount++] = 0;
    if (canType()) {
        menu.add("Rename");
        popupActions[popupActionCount++] = 1;
    }
    menu.add("Delete");
    popupActions[popupActionCount++] = 2;
    layoutPopup();
}

void MapView::chooseWaypointAction(int action) {
    switch (action) {
        case 0:
            goToWaypoint();
            break;
        case 1:
            askRenameWaypoint(listedWaypoint());
            break;
        default:
            askDeleteWaypoint(listedWaypoint());
            break;
    }
}

void MapView::askDeleteWaypoint(int index) {
    if (index < 0 || index >= waypoints.count()) {
        return;
    }
    editingWaypoint = index;
    char message[96];
    snprintf(message, sizeof(message), "Delete %s?", waypoints.at(index).name);
    dialogPurpose = DialogPurpose::DeleteWaypoint;
    dialog.open(message, "Delete", true);
    dialog.layout(width, height, overlay.font());
    dirty = true;
}

void MapView::deleteWaypoint() {
    if (editingWaypoint < 0 || editingWaypoint >= waypoints.count()) {
        return;
    }
    waypoints.remove(editingWaypoint);
    editingWaypoint = -1;
    // Indices after the deleted one moved, so nothing stays selected
    selectedWaypoint = -1;
    sheet.close();
    saveWaypoints();
    if (screen != Screen::Waypoints) {
        return;
    }
    // The list stays, also when it was the last waypoint: its first row adds one
    const int row = waypointList.selected();
    fillWaypointList();
    waypointList.select(std::min(row, waypointList.count() - 1));
}

void MapView::askRenameWaypoint(int index) {
    if (!canType() || index < 0 || index >= waypoints.count()) {
        return;
    }
    editingWaypoint = index;
    promptPurpose = PromptPurpose::RenameWaypoint;
    prompt.open("Name of this waypoint", waypoints.at(index).name);
    prompt.layout(width, height, overlay.font());
    dirty = true;
}

void MapView::renameWaypoint(const char* name) {
    if (editingWaypoint < 0 || editingWaypoint >= waypoints.count() || name[0] == '\0') {
        return;
    }
    waypoints.rename(editingWaypoint, name);
    saveWaypoints();
    if (sheet.isOpen() && selectedWaypoint == editingWaypoint) {
        openWaypointSheet(editingWaypoint);
    }
    if (screen == Screen::Waypoints) {
        const int row = waypointList.selected();
        fillWaypointList();
        waypointList.select(row);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Drawing: GPX lines, the recorded track, waypoint pins

void MapView::drawPlaces() {
    double left;
    double top;
    double right;
    double bottom;
    viewBounds(left, top, right, bottom);
    // GPX files under everything else of the user's
    for (int f = 0; f < gpxFileCount; f++) {
        const GpxLayer* layer = gpxFiles[f].shown ? gpxFiles[f].layer : nullptr;
        if (layer == nullptr) {
            continue;
        }
        const int shift = GpxLayer::CACHE_ZOOM - zoom;
        auto toWorld = [&](uint32_t value) {
            return shift >= 0 ? static_cast<double>(value >> shift) + 0.5 : std::ldexp(static_cast<double>(value), -shift);
        };
        // World to screen, turned like the map
        auto project = [&](uint32_t valueX, uint32_t valueY, float& x, float& y) {
            double sx;
            double sy;
            worldToScreenOffset(toWorld(valueX) - centerX, toWorld(valueY) - centerY, sx, sy);
            x = static_cast<float>(sx + width / 2.0);
            y = static_cast<float>(sy + height / 2.0);
        };
        const uint16_t pinColor = monochrome ? palette->text : GPX_ROUTE_COLOR;
        for (int l = 0; l < layer->lineCount(); l++) {
            const GpxLayer::Line& line = layer->line(l);
            // Lines that cannot reach the screen are skipped by their box
            if (toWorld(line.maxX) < left - 4.0 || toWorld(line.minX) > right + 4.0 || toWorld(line.maxY) < top - 4.0 ||
                toWorld(line.minY) > bottom + 4.0) {
                continue;
            }
            const uint16_t color = monochrome ? palette->text : (line.kind == GpxKind::RoutePoint ? GPX_ROUTE_COLOR : GPX_TRACK_COLOR);
            const uint32_t* points = layer->points() + 2 * line.first;
            float lastX;
            float lastY;
            project(points[0], points[1], lastX, lastY);
            for (uint32_t i = 1; i < line.count; i++) {
                float x;
                float y;
                project(points[2 * i], points[2 * i + 1], x, y);
                const float dx = x - lastX;
                const float dy = y - lastY;
                if (dx * dx + dy * dy < MIN_STEP_PIXELS * MIN_STEP_PIXELS && i + 1 < line.count) {
                    continue;
                }
                const bool visible = !((lastX < 0 && x < 0) || (lastY < 0 && y < 0) || (lastX > width && x > width) || (lastY > height && y > height));
                if (visible) {
                    canvas.line(lastX, lastY, x, y, metrics::px(3.0f), color);
                }
                lastX = x;
                lastY = y;
            }
        }
        for (int p = 0; p < layer->pinCount(); p++) {
            float x;
            float y;
            project(layer->pin(p).x, layer->pin(p).y, x, y);
            if (x > -8 && y > -8 && x < width + 8 && y < height + 8) {
                canvas.fillCircle(x, y, metrics::px(4.0f), palette->halo);
                canvas.fillCircle(x, y, metrics::px(2.5f), pinColor);
            }
        }
    }
    // The track being recorded, above the map and the GPX lines
    if (recorder.pointCount() > 1) {
        const uint16_t color = monochrome ? palette->text : TRACK_COLOR;
        const TrackRecorder::Point* points = recorder.points();
        float lastX = 0.0f;
        float lastY = 0.0f;
        worldToScreen(points[0].lat, points[0].lon, lastX, lastY);
        for (int i = 1; i < recorder.pointCount(); i++) {
            float x;
            float y;
            worldToScreen(points[i].lat, points[i].lon, x, y);
            const float dx = x - lastX;
            const float dy = y - lastY;
            if (dx * dx + dy * dy < MIN_STEP_PIXELS * MIN_STEP_PIXELS && i + 1 < recorder.pointCount()) {
                continue;
            }
            if (!recorder.segmentStartsAt(i)) {
                canvas.line(lastX, lastY, x, y, metrics::px(3.0f), color);
            }
            lastX = x;
            lastY = y;
        }
    }
    // Waypoint pins at every zoom level, all the same size; the one whose sheet is open has the accent colour
    const PinStyle style { monochrome ? palette->text : PIN_COLOR, theme.accent, palette->halo, palette->text };
    for (int i = 0; i < waypoints.count(); i++) {
        float x;
        float y;
        if (!worldToScreen(waypoints.at(i).lat, waypoints.at(i).lon, x, y)) {
            continue;
        }
        drawPin(canvas, x, y, style, sheet.isOpen() && i == selectedWaypoint);
    }
    // The place the app was started for (--lat, --lon)
    float x;
    float y;
    if (launchPinShown && worldToScreen(launchLat, launchLon, x, y)) {
        drawPin(canvas, x, y, style, false);
    }
    // The point a new waypoint is being made for
    if (sheet.isOpen() && sheet.mode() == WaypointSheet::Mode::New && worldToScreen(sheetLat, sheetLon, x, y)) {
        drawPin(canvas, x, y, style, true);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Track recording

void MapView::drawRecording() {
    if (!recorder.isActive()) {
        return;
    }
    const uint32_t seconds = recorder.elapsedMs(nowMs()) / 1000;
    char text[48];
    const int used = seconds >= 3600 ? snprintf(text, sizeof(text), "%u:%02u:%02u", static_cast<unsigned>(seconds / 3600),
                                                static_cast<unsigned>(seconds / 60 % 60), static_cast<unsigned>(seconds % 60))
                                     : snprintf(text, sizeof(text), "%u:%02u", static_cast<unsigned>(seconds / 60), static_cast<unsigned>(seconds % 60));
    if (controls.isVisible() && used > 0) {
        char distance[24];
        formatDistance(recorder.distanceMetres(), distance, sizeof(distance));
        snprintf(text + used, sizeof(text) - static_cast<size_t>(used), "  %s", distance);
    }
    if (recorder.state() == TrackRecorder::State::Paused) {
        const size_t length = strlen(text);
        snprintf(text + length, sizeof(text) - length, "  paused");
    }
    Font& font = overlay.font();
    const int textWidth = font.textWidth(text);
    // Room for the dot left of the text, which scales with the screen
    const int textInset = metrics::px(18);
    const int boxWidth = textWidth + textInset + metrics::px(6);
    const int boxHeight = font.lineHeight() + 6;
    const int x = width - boxWidth - 4;
    const int y = 4;
    canvas.fillRoundRect(x, y, boxWidth, boxHeight, boxHeight / 2, theme.panel, theme.panelOpacity);
    canvas.fillCircle(static_cast<float>(x + metrics::px(10)), static_cast<float>(y + boxHeight / 2), metrics::px(4.0f), monochrome ? palette->text : 0xF800);
    font.drawText(canvas, x + textInset, y + 3, text, theme.text);
}

void MapView::openTrackMenu() {
    beginPopup(Popup::Track, "Track");
    // What can happen next, then the list of tracks: 0 start, 1 pause, 2 resume, 3 stop, 4 recorded tracks
    if (recorder.state() == TrackRecorder::State::Off) {
        menu.add("Start recording");
        popupActions[popupActionCount++] = 0;
    } else {
        menu.add(recorder.state() == TrackRecorder::State::Recording ? "Pause" : "Resume");
        popupActions[popupActionCount++] = recorder.state() == TrackRecorder::State::Recording ? 1 : 2;
        menu.add("Stop and save");
        popupActions[popupActionCount++] = 3;
    }
    menu.add("Recorded tracks");
    popupActions[popupActionCount++] = 4;
    layoutPopup();
}

void MapView::chooseTrackMenu(int action) {
    const uint32_t now = nowMs();
    switch (action) {
        case 0:
            if (!recorder.start(io, rootPath, now)) {
                showToast("Could not start the track file");
            } else {
                showToast(position.hasFix() ? "Recording" : "Recording, waiting for a GPS position");
            }
            break;
        case 1:
            recorder.pause(now);
            break;
        case 2:
            recorder.resume(now);
            break;
        case 3: {
            recorder.stop(io, now);
            char text[64];
            snprintf(text, sizeof(text), "Saved tracks/%s.gpx", recorder.fileName());
            showToast(text);
            break;
        }
        case 4:
            returnToMenu = true;
            openTracks();
            if (screen != Screen::Tracks) {
                // It bailed with a toast, so there is no screen to come back from
                returnToMenu = false;
            }
            break;
        default:
            break;
    }
    dirty = true;
}

void MapView::openTracks() {
    trackList.clear();
    char title[ListView::TEXT_LENGTH];
    snprintf(title, sizeof(title), "Tracks");
    trackList.setTitle(title);
    char folder[PATH_MAX_LENGTH];
    snprintf(folder, sizeof(folder), "%s/tracks", rootPath);
    // Directory order is arbitrary and the list is capped, so the newest names are kept: YYYYMMDD-HHMM.gpx sorts by date
    constexpr int NAME_LENGTH = 32;
    struct Context {
        char (*names)[NAME_LENGTH];
        int count;
    } context { new (std::nothrow) char[ListView::MAX_ITEMS][NAME_LENGTH], 0 };
    if (context.names == nullptr) {
        showToast("Not enough memory");
        return;
    }
    auto list = [&] {
        listDirectory(folder, [](const char* fileName, bool isDirectory, void* data) {
            auto* context = static_cast<Context*>(data);
            const size_t length = strlen(fileName);
            if (isDirectory || length < 5 || length >= NAME_LENGTH || strcmp(fileName + length - 4, ".gpx") != 0) {
                return true;
            }
            // Insert into the list sorted newest first
            int at = context->count;
            while (at > 0 && strcmp(context->names[at - 1], fileName) < 0) {
                at--;
            }
            if (at >= ListView::MAX_ITEMS) {
                return true;
            }
            const int last = std::min(context->count, ListView::MAX_ITEMS - 1);
            for (int i = last; i > at; i--) {
                memcpy(context->names[i], context->names[i - 1], NAME_LENGTH);
            }
            memcpy(context->names[at], fileName, length + 1);
            context->count = std::min(context->count + 1, ListView::MAX_ITEMS);
            return true;
        }, &context);
        for (int i = 0; i < context.count; i++) {
            char path[PATH_MAX_LENGTH];
            snprintf(path, sizeof(path), "%s/%s", folder, context.names[i]);
            struct stat info {};
            char detail[ListView::TEXT_LENGTH];
            snprintf(detail, sizeof(detail), "%.1f KB", stat(path, &info) == 0 ? info.st_size / 1024.0 : 0.0);
            trackList.add(context.names[i], detail);
        }
        return true;
    };
    runOnCard(io, list, IoPriority::Background);
    delete[] context.names;
    if (trackList.count() == 0) {
        showToast("No tracks yet");
        return;
    }
    // Where the files are, so they can be copied off the card: the path on two lines, split at a folder
    char hint[160];
    const char* split = strstr(folder, "/user/app/");
    if (split != nullptr) {
        split += strlen("/user/app/");
        snprintf(hint, sizeof(hint), "Files in %.*s\n%s", static_cast<int>(split - folder), folder, split);
    } else {
        snprintf(hint, sizeof(hint), "Files in %s", folder);
    }
    trackList.setHint(hint);
    trackList.layoutFullScreen(width, height, overlay.font());
    trackList.select(0);
    trackList.setHighlighted(false);
    screen = Screen::Tracks;
    dirty = true;
}

// ---------------------------------------------------------------------------------------------------------------
// GPX files

void MapView::openGpxFiles() {
    gpxList.clear();
    gpxList.setTitle("GPX files");
    // Files dropped into gpx/ on the card; the list keeps the files already known with their state
    struct Context {
        MapView* view;
    } context { this };
    auto list = [&] {
        listDirectory(gpxFolder, [](const char* fileName, bool isDirectory, void* data) {
            MapView* view = static_cast<Context*>(data)->view;
            const size_t length = strlen(fileName);
            if (isDirectory || length < 5 || (strcmp(fileName + length - 4, ".gpx") != 0 && strcmp(fileName + length - 4, ".GPX") != 0)) {
                return true;
            }
            for (int i = 0; i < view->gpxFileCount; i++) {
                if (strcmp(view->gpxFiles[i].name, fileName) == 0) {
                    return true;
                }
            }
            if (view->gpxFileCount < MAX_GPX_FILES) {
                GpxFile& file = view->gpxFiles[view->gpxFileCount++];
                file = {};
                snprintf(file.name, sizeof(file.name), "%s", fileName);
            }
            return true;
        }, &context);
        return true;
    };
    runOnCard(io, list, IoPriority::Background);
    for (int i = 0; i < gpxFileCount; i++) {
        const GpxFile& file = gpxFiles[i];
        gpxList.add(file.name, i == gpxImporting ? "reading" : (file.failed ? "not readable" : (file.shown ? "shown" : "hidden")));
    }
    if (gpxFileCount == 0) {
        char text[96];
        snprintf(text, sizeof(text), "No GPX files: copy them into %s", gpxFolder);
        showToast(text);
        return;
    }
    setListHint(gpxList, "Enter: show/hide  Esc: back", "Tap: show/hide  Swipe right: back");
    gpxList.layoutFullScreen(width, height, overlay.font());
    gpxList.select(0);
    gpxList.setHighlighted(false);
    screen = Screen::GpxFiles;
    dirty = true;
}

void MapView::openGpxActions() {
    const int index = gpxList.selected();
    if (index < 0 || index >= gpxFileCount) {
        return;
    }
    beginPopup(Popup::GpxActions, gpxFiles[index].name);
    // 0 show or hide, 1 follow
    menu.add(gpxFiles[index].shown ? "Hide on the map" : "Show on the map");
    popupActions[popupActionCount++] = 0;
    menu.add("Follow this track");
    popupActions[popupActionCount++] = 1;
    layoutPopup();
}

void MapView::chooseGpxAction(int action) {
    const int index = gpxList.selected();
    if (index < 0 || index >= gpxFileCount) {
        return;
    }
    if (action == 0) {
        toggleGpxFile();
        return;
    }
    char path[PATH_MAX_LENGTH];
    snprintf(path, sizeof(path), "%s/%s", gpxFolder, gpxFiles[index].name);
    followGpxFile(path);
}

void MapView::toggleGpxFile() {
    const int index = gpxList.selected();
    if (index < 0 || index >= gpxFileCount) {
        return;
    }
    GpxFile& file = gpxFiles[index];
    if (file.shown) {
        file.shown = false;
        // The memory goes, the cache stays for the next time
        if (file.layer != nullptr) {
            file.layer->~GpxLayer();
            largeFree(file.layer);
            file.layer = nullptr;
        }
    } else if (file.layer != nullptr) {
        file.shown = true;
    } else {
        char path[PATH_MAX_LENGTH];
        snprintf(path, sizeof(path), "%s/%s", gpxFolder, file.name);
        if (!gpxImport.start(io, path)) {
            showToast("Another file is still being read");
            return;
        }
        gpxImporting = index;
        file.failed = false;
    }
    saveShownGpx();
    gpxList.setDetail(index, index == gpxImporting ? "reading" : (file.shown ? "shown" : "hidden"));
    dirty = true;
}

void MapView::pollGpxImport() {
    const GpxImport::State state = gpxImport.state();
    if (gpxImporting < 0 || (state != GpxImport::State::Done && state != GpxImport::State::Failed)) {
        return;
    }
    GpxFile& file = gpxFiles[gpxImporting];
    const int index = gpxImporting;
    gpxImporting = -1;
    if (state == GpxImport::State::Done) {
        file.layer = gpxImport.takeLayer();
        file.shown = file.layer != nullptr;
    } else {
        char text[96];
        snprintf(text, sizeof(text), "%s: %s", file.name, gpxImport.error());
        gpxImport.acknowledge();
        file.failed = true;
        file.shown = false;
        showToast(text);
    }
    if (screen == Screen::GpxFiles) {
        gpxList.setDetail(index, file.failed ? "not readable" : (file.shown ? "shown" : "hidden"));
    }
    saveShownGpx();
    // The next file that was shown last time
    for (int i = 0; i < gpxFileCount; i++) {
        if (gpxFiles[i].shown && gpxFiles[i].layer == nullptr && !gpxFiles[i].failed) {
            char path[PATH_MAX_LENGTH];
            snprintf(path, sizeof(path), "%s/%s", gpxFolder, gpxFiles[i].name);
            if (gpxImport.start(io, path)) {
                gpxImporting = i;
            }
            break;
        }
    }
    dirty = true;
}

void MapView::saveShownGpx() {
    char text[MAX_GPX_FILES * 50 + 1] = "";
    size_t used = 0;
    for (int i = 0; i < gpxFileCount; i++) {
        if (gpxFiles[i].shown || i == gpxImporting) {
            used += static_cast<size_t>(snprintf(text + used, sizeof(text) - used, "%s\n", gpxFiles[i].name));
        }
    }
    char path[PATH_MAX_LENGTH];
    char temporary[PATH_MAX_LENGTH + 8];
    snprintf(path, sizeof(path), "%s/gpxshown.txt", rootPath);
    snprintf(temporary, sizeof(temporary), "%s.tmp", path);
    auto write = [&] { return io.writeFile(path, temporary, reinterpret_cast<const uint8_t*>(text), used, false); };
    runOnCard(io, write, IoPriority::Background);
}

void MapView::loadShownGpx() {
    char path[PATH_MAX_LENGTH];
    snprintf(path, sizeof(path), "%s/gpxshown.txt", rootPath);
    FileBuffer file;
    auto read = [&] { return file.load(path); };
    if (!runOnCard(io, read, IoPriority::Background) || file.size() == 0) {
        return;
    }
    // One file name per line; they are read one after another in the background
    const char* text = reinterpret_cast<const char*>(file.bytes());
    size_t start = 0;
    for (size_t i = 0; i <= file.size() && gpxFileCount < MAX_GPX_FILES; i++) {
        if (i == file.size() || text[i] == '\n') {
            if (i > start && i - start < sizeof(GpxFile::name)) {
                GpxFile& entry = gpxFiles[gpxFileCount++];
                entry = {};
                memcpy(entry.name, text + start, i - start);
                entry.name[i - start] = '\0';
                entry.shown = true;
            }
            start = i + 1;
        }
    }
    for (int i = 0; i < gpxFileCount; i++) {
        char gpxPath[PATH_MAX_LENGTH];
        snprintf(gpxPath, sizeof(gpxPath), "%s/%s", gpxFolder, gpxFiles[i].name);
        if (gpxImport.start(io, gpxPath)) {
            gpxImporting = i;
            break;
        }
    }
}

} // namespace maps

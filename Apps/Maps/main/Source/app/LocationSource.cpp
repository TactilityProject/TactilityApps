// SPDX-License-Identifier: GPL-3.0-or-later
#include "LocationSource.h"

#include "../platform/Platform.h"

namespace maps {

bool LocationSource::subscribe(TaskEventGroup* eventGroup) {
    if (subscribed) {
        return true;
    }
    subscription = {};
    subscribed = location_subscribe_with_precision(&subscription, eventGroup, "Maps", LOCATION_PRECISION_PRECISE) == ERROR_NONE;
    logInfo("Location services %s, %s", location_is_enabled() ? "on" : "off", subscribed ? "subscribed" : "not subscribed");
    return subscribed;
}

void LocationSource::unsubscribe() {
    if (subscribed) {
        location_unsubscribe(&subscription);
        subscribed = false;
    }
}

bool LocationSource::isEnabled() {
    return location_is_enabled();
}

bool LocationSource::setEnabled(bool enabled) {
    // The subscription stays registered while the service is stopped, new fixes signal it again once it runs
    const error_t error = location_set_enabled(enabled);
    logInfo("Location services switched %s: %s", enabled ? "on" : "off", error == ERROR_NONE ? "done" : "failed");
    return error == ERROR_NONE;
}

PositionRead LocationSource::read(PositionFix& fix) {
    if (!location_is_enabled()) {
        return PositionRead::Off;
    }
    Location location {};
    if (!subscribed || location_subscription_get(&subscription, &location) != ERROR_NONE) {
        return PositionRead::NoFix;
    }
    fix.latitude = location.latitude;
    fix.longitude = location.longitude;
    fix.accuracy = location.horizontal_accuracy;
    fix.course = location.course;
    fix.speed = location.speed;
    fix.timeMs = location.time_ms;
    return PositionRead::Fix;
}

} // namespace maps

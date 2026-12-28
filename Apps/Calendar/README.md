# Calendar

CalDAV calendar for Tactility.

## Features

- Syncs events from a CalDAV calendar collection using an authenticated `REPORT` request
- Downloads calendar events and caches them locally for subsequent app opens
- Loads large calendars while they download; events that don't repeat and ended over a year ago are left out, and the number of events is limited by the memory of the device
- Shows next 30 days from cached event times and recurring events
- Lets you configure a calendar collection URL, username and password
- Stores account settings using Tactility preferences
- Creates events with the plus button: title, date, times or all day, and daily, weekly, monthly or yearly repetition
- Edits an event when its row is tapped, for a repeating event either one occurrence or all of them
- Lists the next 30 days of events, grouped by day, from today or from any selected date
- Small screens show the list, with a week strip on touch devices (swipe to change week) and a full-screen month view
- Larger screens show the month next to the list

## Setup

Open Settings and enter the HTTPS URL of a calendar collection (not just the server's discovery URL), along with the account credentials. Save the settings, then use Sync to download and cache the full calendar. Cached events are loaded when the app opens; Sync downloads the calendar again and refreshes the displayed data.

The device must have Wi-Fi connectivity and a valid system clock. HTTPS certificates are checked against the certificate bundle in the firmware; servers with self-signed or otherwise untrusted certificates are not supported. Credentials are stored in the app's preferences on device storage.

Event times are displayed in the time zone supplied by the calendar; they are not converted to the device's local time zone. Floating and all-day events use the device's local time zone when determining whether they fall within the Agenda window.
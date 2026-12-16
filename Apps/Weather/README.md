# Weather

Current conditions and a 7-day forecast for Tactility, using [Open-Meteo](https://open-meteo.com/) - no API key required.

## Features

- **Now** - condition icon and text, temperature, feels-like, daily high/low, humidity, wind and precipitation
- **Forecast** - 7 days with condition, high/low and an hourly temperature graph for the next 12 hours
- **Details** - UV index, wind direction and gusts, pressure, visibility, dew point and cloud cover, plus a sun/moon card with the sun's position on its arc, sunrise/sunset, daylight, golden hour and the moon phase
- **Saved locations** - up to 8 places with quick switching from the toolbar; search places by name or use the device's location fix
- **Offline cache** - the last forecast is shown immediately when the app opens; a refresh runs in the background
- **Units** - Celsius/Fahrenheit (wind switches between km/h and mph) and a refresh interval of 5, 10 or 30 minutes
- **Themes** - icons follow light, dark and monochrome appearances
- **SVG icons** - 25 SVG files are rasterized at startup at the sizes the display needs and cached in memory (no per-resolution bitmaps)
- **Grid navigation** - the pages, settings form and lists work with arrow keys on devices without a touchscreen
- **Translations** - German, Spanish, French, Japanese, Korean, Simplified Chinese and Traditional Chinese

## Using it

The toolbar has a location pin (saved locations), refresh and settings. The app opens on the **Now** tab; **Forecast** and **Details** are the other tabs.

Settings covers:

- Search a place by name, or enter a name, latitude and longitude directly
- **Use my location** asks the location service for a fix and fills in the coordinates (the place is named "My location" because there is no global free reverse geocoder)
- Saved locations: tap to switch, trash to remove (at least one remains)
- Units and refresh interval; press **Apply** to use the changes

## Data and storage

Weather data comes from the Open-Meteo forecast and geocoding APIs. Forecast data is provided by Open-Meteo under [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/).

Settings and the cache live in:

```
/dataroot/tactility/appdata/tactility.weather/
├── weather.properties
└── cache.bin
```

The cache stores the forecast for the selected coordinates; it is ignored when the selected location changes.

## Assets

Icons live in assets/weather/ and assets/temp/ as SVG. Edit those directly; the app rasterizes them at startup and applies the light/mono variants in memory.

## Requirements

- Wi-Fi connectivity for updates (the cached forecast still works offline; the app shows a Retry dialog while Wi-Fi is off or disconnected and refreshes when it connects)
- A valid system clock
- Location services for **Use my location**; coordinates can be entered manually otherwise

## Project layout

| File | Purpose |
|---|---|
| `main.cpp` | App entry, event loop, fetch/search workers |
| `WeatherContext.h` | Shared constants, `Context`, row/choice types |
| `WeatherUi.cpp/.h` | Window, pages, shared widget toolkit |
| `WeatherNowForecast.cpp/.h` | Now and Forecast pages, hourly chart |
| `WeatherDetailsView.cpp/.h` | Details page, sun/moon arc |
| `WeatherSettingsView.cpp/.h` | Settings form, saved locations, search |
| `WeatherAssets.cpp/.h` | SVG rasterization, icons and layout sizing |
| `WeatherFormat.cpp/.h` | Temperature, wind, date and sun/moon text |
| `WeatherStorage.cpp/.h` | Settings, saved locations, offline cache |
| `WeatherClient.cpp/.h` | Open-Meteo forecast and geocoding client |
| `WeatherData.cpp/.h` | API data structures and WMO code mapping |

# App names

## Translated names

An app name can be translated in `manifest.properties`, with one optional key per locale after `app.N.name`:

```
app.0.name=Clock
app.0.name.de-DE=Uhr
app.0.name.ja-JP=時計
```

- Locales are the ones of the `translations/<locale>.po` files: `de-DE`, `es-ES`, `fr-FR`, `ja-JP`, `ko-KR`, `zh-CN`, `zh-TW`. A language-only tag (`de`) also works, for every region.
- The launcher shows the translation for the device language, else `app.N.name`. Firmware without translated names ignores the keys, so keep `manifest.version=0.3`.
- The publisher sends them to the app catalog as `appNameTranslations` (`name.<locale>` for the package, else `app.0.name.<locale>`).

## Translated descriptions

`description.short` and `description` can be translated the same way, for App Hub:

```
description.short=Digital and analog clock
description.short.de-DE=Digitale und analoge Uhr
description=Digital and analog clock.\n\nSwitch between ...
description.de-DE=Digitale und analoge Uhr.\n\nWechsle ...
```

- `description.short.<locale>`: at most 32 characters, like the English one.
- `description.<locale>`: keep the `\n` escapes of the English text.
- The publisher writes a list per locale (`list-<arch>-<locale>-<page>.json`) for App Hub. A device downloads the one of its locale or language, so small devices don't parse every translation.
- Translate them for apps whose UI is translated (that have `translations/*.po`).

## Keep names short

A launcher tile cuts off long names. A name should be as short as possible while it still says which app it is.

- Not wider than the English name, or 12 columns when that is shorter. Chinese, Japanese and Korean characters count as 2. `tt app build` warns about wider names.
- At most 32 UTF-8 bytes (a firmware limit, an error when exceeded).
- When the translation can't be short, leave it out: the English name is shown instead. "Bluetooth-Neigungsmaus" for Air Mouse is too long.
- Don't translate brand and game names (Doom, Snake in German, 2048).
- Bump `version.code` and `version.name` of an app whose manifest changes.

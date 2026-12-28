# Tactility Apps

This project contains various official Tactility apps. Some are usable day-to-day while others are simply feature showcases.

# Branches and SDK versions

The branches follow the release channels of the firmware (see ADR 0023 of Tactility):

| Branch   | SDK                                     | Published to            |
|----------|-----------------------------------------|-------------------------|
| `main`   | `<sdk.version>-dev`                     | `apps/develop/<major>/` |
| `beta`   | The newest beta SDK of `<sdk.version>`  | `apps/beta/<major>/`    |
| `stable` | `<sdk.version>`                         | `apps/stable/<major>/`  |

`<major>` is the major version, or major and minor before 1.0.0 (`0.8`).
The SDK version is set once in `tactility.properties` (`sdk.version`), without a suffix. App manifests don't set `target.sdk`: `tt` adds the suffix of the branch. Set `TT_SDK_CHANNEL` (`develop`, `beta` or `stable`) to build against another channel.

- Changes go to `main`. `main` is promoted to `beta`, and `beta` to `stable`, together with the firmware.
- Fixes on `beta` or `stable` are merged down right away. On a `version.code` conflict, keep the higher one.
- `sdk.version` on `main` moves to the next version when `version.txt` on `main` of the firmware does, once the CDN has its `-dev` SDK.
- The `-dev` SDK is replaced on every merge into `main` of the firmware. When a merge breaks apps or modules, re-run the latest build of `main` (Tactility Release Manager offers it), so the `develop` catalog matches the firmware.

# Publishing

The apps are built and published by [TactilityAppPublisher](https://github.com/TactilityProject/TactilityAppPublisher), which is a git submodule in `TactilityAppPublisher/`. Clone with `--recurse-submodules`, or run `git submodule update --init`.
`.github/workflows/main.yml` calls its reusable workflow. To run its tools locally, for example to bump versions or to check a branch:

```
python TactilityAppPublisher/apppublisher.py bump patch
python TactilityAppPublisher/apppublisher.py check-versions main
```

# License

Unless otherwise specified, the subprojects in the TactilityApps project are available under the [GNU General Public License v3](Documentation/license-apps.md).
Some applications have a different license, which is specified by a `LICENSE` or `LICENSE.md` file in their folder.

The [Libraries](./Libraries) have their own license. Read more about licensing in [LICENSE.md](LICENSE.md).

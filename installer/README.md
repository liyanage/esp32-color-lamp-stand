# Color Lamp Stand installer

[Open the installer](https://liyanage.github.io/esp32-color-lamp-stand/) in
desktop Chrome or Edge. The installer uses ESP Web Tools over Web Serial
with the stand's native USB interface. Firmware and browser code are served
from the same GitHub Pages site. Console output stays in the browser.

## Publishing

1. Check that the new app supports the existing bootloader and partition
   layout. Set `version.txt` to `X.Y.Z` before building the firmware.
2. Create a draft GitHub release tagged `firmware-vX.Y.Z`. Attach
   `color-lamp-X.Y.Z-app.bin` and `color-lamp-X.Y.Z-factory.bin`.
3. Publish the release as stable. The release workflow starts **Publish
   firmware installer** on `master`, the branch allowed to deploy to Pages.

Every build selects the highest stable firmware version, including builds
triggered by installer changes on `master` or a manual run. Drafts, prereleases
and PCB releases are ignored. There is no installer version file to edit.

The build checks both downloads against GitHub's SHA-256 asset digests. It
also checks the ESP32-S3 target, embedded project and version, partition table,
app size and placement, and erased settings region. The browser checks the
selected image again before flashing. A partition layout change requires
reviewing update compatibility and updating the checks in `firmware.mjs`.

If the newest release is incomplete or fails validation, the live site stays
unchanged. Fix the assets, then run **Publish firmware installer** on `master`
from GitHub Actions. Use the same workflow if a release is published by
another workflow using `GITHUB_TOKEN`, which suppresses the release trigger.

## Local development

Use Node.js 24 or later. From this directory, use a dedicated npm configuration
for the public registry, then build and serve the site.

```sh
cache=$(mktemp -d)
env -i PATH="$PATH" HOME="$cache" NPM_CONFIG_USERCONFIG="$PWD/.npmrc" \
  NPM_CONFIG_GLOBALCONFIG=/dev/null NPM_CONFIG_CACHE="$cache/cache" \
  npm ci --registry=https://registry.npmjs.org/ --ignore-scripts
node build.mjs
node --test firmware.test.mjs
python3 -m http.server 8458 --bind 127.0.0.1 --directory dist
```

For an offline build, save both binaries and the corresponding GitHub release
metadata in one directory. For example, with the binaries in `/tmp/images`,
run the following from this repository.

```sh
gh api repos/{owner}/{repo}/releases/tags/firmware-v2.3.0 > /tmp/images/release.json
node build.mjs /tmp/images
```

Run `node test.mjs` from another terminal in this directory to exercise the UI
with a simulated port in Edge, or set `BROWSER=chrome` to use Chrome. The test
accepts a deployed page URL and compares it with the local build.

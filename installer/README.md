# Color Lamp Stand installer

[Open the installer](https://liyanage.github.io/esp32-color-lamp-stand/) in
desktop Chrome or Edge. The installer uses ESP Web Tools over Web Serial
with the stand's native USB interface. Firmware and browser code are served
from the same GitHub Pages site. Console output stays in the browser.

## Publishing

The Pages workflow builds on pushes to `master` that change the installer or
workflow. It downloads published GitHub release assets and checks the file
hashes, chip target, application offset and settings region. It publishes only
the generated `dist/` directory. It does not rebuild the ESP-IDF project.

For a new release, review the partition layout, change the version and the
two SHA-256 digests in `firmware.json`, and update the compatibility guidance
in `installer.js`. Only use this update flow when the existing bootloader and
partition table support the new app. The merged factory binary includes the
erased settings region. Neither installation needs a whole-chip erase.

## Local development

Use Node.js 24 or later. From this directory, use a dedicated npm configuration
for the public registry, then build and serve the site.

```sh
cache=$(mktemp -d)
env -i PATH="$PATH" HOME="$cache" NPM_CONFIG_USERCONFIG="$PWD/.npmrc" \
  NPM_CONFIG_GLOBALCONFIG=/dev/null NPM_CONFIG_CACHE="$cache/cache" \
  npm ci --registry=https://registry.npmjs.org/ --ignore-scripts
node build.mjs
python3 -m http.server 8458 --bind 127.0.0.1 --directory dist
```

Pass a directory of downloaded release assets to `node build.mjs` to build
offline. Run `node test.mjs` from another terminal in this directory to exercise
the UI with a simulated port in Edge, or set `BROWSER=chrome` to use Chrome.
The test accepts a deployed page URL as its optional argument.

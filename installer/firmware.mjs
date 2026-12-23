import assert from "node:assert/strict";
import { hash } from "node:crypto";

const repository = "liyanage/esp32-color-lamp-stand";
const versionTag = /^firmware-v((?:0|[1-9]\d*)(?:\.(?:0|[1-9]\d*)){2})$/;
const offsets = { app: 0x10000, factory: 0 };

// An app-only update leaves the existing partition table in place. Require the
// standard layout until a new one has been reviewed for update compatibility.
const partitionHash = "5295e8c42d6fb5f95e4e8a185932c6191d27cfc5078322475347e40e71af815a";

async function download(url, headers) {
  const response = await fetch(url, { headers });
  if (!response.ok) throw new Error(`${url} failed (HTTP ${response.status})`);
  return response;
}

export async function listReleases() {
  const headers = {};
  if (process.env.GH_TOKEN) headers.Authorization = `Bearer ${process.env.GH_TOKEN}`;
  const releases = [];
  for (let page = 1; ; page++) {
    const url = `https://api.github.com/repos/${repository}/releases?per_page=100&page=${page}`;
    const batch = await (await download(url, headers)).json();
    releases.push(...batch);
    if (batch.length < 100) return releases;
  }
}

export function latestFirmware(releases) {
  const candidates = releases.filter(release =>
    !release.draft && !release.prerelease && versionTag.test(release.tag_name));
  candidates.sort((a, b) => b.tag_name.localeCompare(a.tag_name, "en", { numeric: true }));
  const [release] = candidates;
  assert(release, "No stable firmware release found");
  const [, version] = versionTag.exec(release.tag_name);
  const firmware = { version };
  for (const [kind, offset] of Object.entries(offsets)) {
    const name = `color-lamp-${version}-${kind}.bin`;
    const asset = release.assets.find(asset => asset.name === name && asset.state === "uploaded");
    assert(asset, `Missing release asset: ${name}`);
    const match = /^sha256:([a-f0-9]{64})$/.exec(asset.digest);
    assert(match, `Missing or invalid GitHub SHA-256 for ${name}`);
    firmware[kind] = { name, offset, sha256: match[1] };
  }
  return firmware;
}

export async function downloadImage(version, name) {
  const url = `https://github.com/${repository}/releases/download/firmware-v${version}/${name}`;
  return Buffer.from(await (await download(url)).arrayBuffer());
}

function descriptorField(app, offset) {
  return app.toString("utf8", offset, offset + 32).split("\0")[0];
}

export function verifyImages(firmware, { app, factory }) {
  for (const [kind, data] of Object.entries({ app, factory })) {
    const { name, sha256 } = firmware[kind];
    assert.equal(hash("sha256", data), sha256, `SHA-256 mismatch for ${name}`);
    assert.equal(data[0], 0xe9, `Expected an Espressif image: ${name}`);
    assert.equal(data.readUInt16LE(12), 9, `Expected an ESP32-S3 image: ${name}`);
  }
  // ESP-IDF stores the application descriptor after the image and first segment headers.
  assert.equal(app.readUInt32LE(0x20), 0xabcd5432, "Missing ESP-IDF app descriptor");
  assert.equal(descriptorField(app, 0x30), firmware.version, "Wrong firmware version");
  assert.equal(descriptorField(app, 0x50), "esp32-color-lamp-stand", "Wrong project");
  assert.equal(hash("sha256", factory.subarray(0x8000, 0x8c00)), partitionHash, "Unexpected partition table");
  assert(app.length <= 0x177000, "App exceeds the factory partition");
  assert(factory.subarray(offsets.app).equals(app), "Factory image does not contain the app at 0x10000");
  assert(factory.subarray(0x9000, 0xf000).every(byte => byte === 0xff), "Settings region is not erased");
}

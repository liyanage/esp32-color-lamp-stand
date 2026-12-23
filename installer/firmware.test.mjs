import assert from "node:assert/strict";
import { hash } from "node:crypto";
import { readFile } from "node:fs/promises";
import test from "node:test";
import { latestFirmware, verifyImages } from "./firmware.mjs";

function release(version) {
  return {
    tag_name: `firmware-v${version}`,
    draft: false,
    prerelease: false,
    assets: ["app", "factory"].map(kind => ({
      name: `color-lamp-${version}-${kind}.bin`,
      state: "uploaded",
      digest: "sha256:" + "a".repeat(64),
    })),
  };
}

test("selects the highest stable firmware version regardless of publication order", () => {
  const firmware = latestFirmware([
    { tag_name: "pcb-v9.0.0" },
    { ...release("4.0.0"), draft: true },
    { ...release("3.0.0"), prerelease: true },
    release("2.11.0-rc.1"), release("2.9.0"), release("2.10.0"), release("2.3.0"),
  ]);
  assert.equal(firmware.version, "2.10.0");
  assert.equal(firmware.app.offset, 0x10000);
  assert.equal(firmware.factory.offset, 0);
  assert.throws(() => latestFirmware([]), /No stable firmware/);
});

test("rejects incomplete releases instead of silently selecting older firmware", () => {
  const next = release("2.4.0");
  const select = () => latestFirmware([release("2.3.0"), next]);
  next.assets[1].digest = null;
  assert.throws(select, /invalid GitHub SHA-256/);
  next.assets.pop();
  assert.throws(select, /Missing release asset/);
});

test("validates the built images and rejects corrupted or incompatible replacements", async () => {
  const firmware = JSON.parse(await readFile("dist/firmware.json"));
  const app = await readFile("dist/" + firmware.app.name);
  const factory = await readFile("dist/" + firmware.factory.name);
  verifyImages(firmware, { app, factory });
  for (const kind of ["app", "factory"]) {
    const metadata = structuredClone(firmware);
    metadata[kind].sha256 = "0".repeat(64);
    assert.throws(() => verifyImages(metadata, { app, factory }), /SHA-256 mismatch/);
  }
  assert.throws(() => verifyImages({ ...firmware, version: "wrong" }, { app, factory }), /Wrong firmware version/);

  // Even a correctly hashed release must be safe for the stand's existing layout.
  for (const [offset, error] of [
    [0, /Espressif image/], [12, /ESP32-S3/], [0x8000, /partition table/],
    [0x9000, /Settings region/], [0x10000, /does not contain the app/],
  ]) {
    const changed = Buffer.from(factory);
    changed[offset] ^= 1;
    const metadata = structuredClone(firmware);
    metadata.factory.sha256 = hash("sha256", changed);
    assert.throws(() => verifyImages(metadata, { app, factory: changed }), error);
  }
});

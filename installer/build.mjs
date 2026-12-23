import { build } from "esbuild";
import { createHash } from "node:crypto";
import { mkdir, readFile, writeFile, copyFile } from "node:fs/promises";
import { join } from "node:path";
import { strict as assert } from "node:assert";

const config = JSON.parse(await readFile("firmware.json"));
const { version } = config;
const source = process.argv[2];
const release = "https://github.com/liyanage/esp32-color-lamp-stand/releases";
const assets = {};
const binaries = {};

await mkdir("dist", { recursive: true });
for (const kind of ["app", "factory"]) {
  const { offset, sha256 } = config[kind];
  const name = `color-lamp-${version}-${kind}.bin`;
  let data;
  if (source) {
    data = await readFile(join(source, name));
  } else {
    const response = await fetch(`${release}/download/firmware-v${version}/${name}`);
    if (!response.ok) throw new Error(`${name} download failed (${response.status})`);
    data = Buffer.from(await response.arrayBuffer());
  }
  assert.equal(createHash("sha256").update(data).digest("hex"), sha256, name);
  assert.equal(data[0], 0xe9, "Expected an Espressif image");
  assert.equal(data.readUInt16LE(12), 9, "Expected an ESP32-S3 image");
  assets[kind] = { name, offset, sha256 };
  binaries[kind] = data;
}
assert.equal(assets.factory.offset, 0);
assert.equal(assets.app.offset, 0x10000);
assert(binaries.factory.subarray(assets.app.offset).equals(binaries.app));
assert(binaries.factory.subarray(0x9000, 0xf000).every(byte => byte === 0xff));
for (const [kind, data] of Object.entries(binaries)) {
  await writeFile(join("dist", assets[kind].name), data);
}

await build({
  entryPoints: ["installer.js"],
  outfile: "dist/installer.js",
  define: { FIRMWARE: JSON.stringify({ version, ...assets }) },
  format: "esm",
  bundle: true,
  minify: true,
  target: "es2022",
});

const html = await readFile("index.html", "utf8");
await writeFile("dist/index.html", html.replaceAll("{{version}}", version));
for (const file of ["style.css", "stand.webp", "mark.svg"]) {
  await copyFile(file, join("dist", file));
}
const licenses = [];
for (const dependency of ["esp-web-tools", "esptool-js", "pako", "atob-lite"]) {
  const file = dependency === "atob-lite" ? "LICENSE.md" : "LICENSE";
  licenses.push(dependency, await readFile(join("node_modules", dependency, file), "utf8"));
}
await writeFile("dist/licenses.txt", licenses.join("\n\n"));

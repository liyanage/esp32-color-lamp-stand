import { build } from "esbuild";
import { mkdir, readFile, writeFile, copyFile } from "node:fs/promises";
import { join } from "node:path";
import { downloadImage, latestFirmware, listReleases, verifyImages } from "./firmware.mjs";

const source = process.argv[2];
const releases = source
  ? [JSON.parse(await readFile(join(source, "release.json")))]
  : await listReleases();
const firmware = latestFirmware(releases);
const { version } = firmware;
console.log(`Building installer for firmware-v${version}`);
const binaries = {};
for (const kind of ["app", "factory"]) {
  const { name } = firmware[kind];
  binaries[kind] = source ? await readFile(join(source, name)) : await downloadImage(version, name);
}
verifyImages(firmware, binaries);

await mkdir("dist", { recursive: true });
await writeFile("dist/firmware.json", JSON.stringify(firmware, null, 2) + "\n");
for (const [kind, data] of Object.entries(binaries)) {
  await writeFile(join("dist", firmware[kind].name), data);
}

await build({
  entryPoints: ["installer.js"],
  outfile: "dist/installer.js",
  define: { FIRMWARE: JSON.stringify(firmware) },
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

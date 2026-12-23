import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { chromium } from "playwright-core";

const config = JSON.parse(await readFile("dist/firmware.json"));
const browser = await chromium.launch({
  channel: process.env.BROWSER || "msedge",
  args: ["--disable-gpu"],
});

try {
  const page = await browser.newPage();
  page.setDefaultTimeout(6000);
  const errors = [];
  page.on("pageerror", error => errors.push(error.message));

  // Exercise ESP Web Tools and both real image downloads without touching a USB device.
  await page.addInitScript(() => {
    window.writes = [];
    window.chip = "ESP32-S3";
    window.port = Object.assign(new EventTarget(), {
      getInfo: () => ({ usbVendorId: 0x303a, usbProductId: 0x1001 }),
      async open({ baudRate }) {
        this.baudRate = baudRate;
        this.readable = new ReadableStream({
          start(controller) {
            controller.enqueue(new TextEncoder().encode("Lamp online\r\n"));
          }
        });
      },
      async close() { this.readable = null; },
      async setSignals() {},
    });
    Object.defineProperty(navigator, "serial", {
      configurable: true,
      value: { async requestPort(options) {
        window.filters = options.filters;
        if (window.cancelPort) throw new DOMException("Cancelled", "NotFoundError");
        return window.port;
      } },
    });
    Object.defineProperty(window, "esploader", {
      set(loader) {
        loader.main = async () => { loader.chip = { CHIP_NAME: window.chip }; };
        loader.flashId = loader.after = loader.transport.disconnect = async () => {};
        loader.eraseFlash = () => { throw new Error("Unexpected full erase"); };
        loader.writeFlash = async ({ fileArray, eraseAll, reportProgress }) => {
          for (const { data, address } of fileArray) {
            const hash = new Uint8Array(await crypto.subtle.digest("SHA-256", data));
            window.writes.push({ address, eraseAll, sha256: hash.toHex() });
          }
          reportProgress(0, 1, 2);
        };
      },
    });
  });

  const url = process.argv[2] || "http://127.0.0.1:8458/";
  await page.goto(url);
  assert.equal(await page.locator(".release").getAttribute("href"),
    `https://github.com/liyanage/esp32-color-lamp-stand/releases/tag/firmware-v${config.version}`);
  const click = selector => page.locator(selector).click();
  const writes = () => page.evaluate(() => window.writes);
  const checkResult = async title => {
    await page.waitForSelector("#done:visible");
    assert.equal(await page.textContent("#title"), title, await page.textContent("#status"));
    await click("#done");
  };

  await click("#factory");
  assert(await page.isDisabled("#confirm"));
  await click("#cancel");
  await click("#update");
  await page.evaluate(() => { window.cancelPort = true; });
  await click("#confirm");
  await page.waitForSelector("#install", {state:"hidden"});
  assert.deepEqual(await writes(), []);
  await page.evaluate(() => { window.cancelPort = false; });

  for (const [action, asset] of [["update", config.app], ["factory", config.factory]]) {
    await click("#" + action);
    if (action === "factory") await click("input");
    await click("#confirm");
    await checkResult("Installation complete");
    assert.deepEqual((await writes()).at(-1), {
      address: asset.offset, eraseAll: false, sha256: asset.sha256,
    });
  }
  assert.deepEqual(await page.evaluate(() => window.filters), [{usbVendorId: 0x303a, usbProductId: 0x1001}]);

  await page.evaluate(() => { window.chip = "ESP32"; });
  await click("#update");
  await click("#confirm");
  await checkResult("Installation failed");
  assert.match(await page.textContent("#status"), /not supported/);
  await page.evaluate(() => { window.chip = "ESP32-S3"; });
  await page.route("**/*-app.bin", route => route.fulfill({body: "corrupt"}));
  await click("#update");
  await click("#confirm");
  await checkResult("Installation failed");
  assert.match(await page.textContent("#status"), /checksum mismatch/);

  await click("#console");
  await page.getByText("Lamp online", {exact:false}).first().waitFor();
  assert.equal(await page.evaluate(() => window.port.baudRate), 115200);
  await click("#reset");
  await page.waitForSelector("#reset:enabled");
  const download = page.waitForEvent("download");
  await click("#save");
  assert.match(await readFile(await (await download).path(), "utf8"), /Lamp online/);
  await click("#disconnect");
  await page.waitForFunction(() => window.port.readable === null);
  assert.equal((await writes()).length, 2);

  const unsupported = await browser.newPage();
  await unsupported.addInitScript(() => Object.defineProperty(navigator, "serial", {value: null}));
  await unsupported.goto(url);
  assert(await unsupported.isDisabled("#update"));
  assert.match(await unsupported.textContent("#notice"), /USB access is unavailable/);
  assert.deepEqual(errors, []);
  console.log("Install, update, cancellation, chip check, checksum, console and browser support tests passed");
} finally {
  await browser.close();
}

import { flash } from "esp-web-tools/dist/flash.js";
import "esp-web-tools/dist/components/ewt-console.js";

const firmware = FIRMWARE;
const $ = selector => document.querySelector(selector);
const install = $("#install");
const monitor = $("#monitor");
const form = $("#install form");
const consent = $("input[type=checkbox]");
const progress = $("progress");
const status = $("#status");
const notice = $("#notice");
let writing = false;

function notify(message) {
  notice.textContent = message;
  notice.hidden = !message;
}

async function choosePort() {
  notify("");
  try {
    return await navigator.serial.requestPort({
      filters: [{ usbVendorId: 0x303a, usbProductId: 0x1001 }],
    });
  } catch (error) {
    if (error.name !== "NotFoundError") notify("Unable to select a port. " + error.message);
  }
}

function showInstall(factory) {
  $("#title").textContent = factory ? "Factory install" : "Update firmware";
  $("#description").textContent = factory
    ? `Install the complete v${firmware.version} image on a new or existing Color Lamp Stand.`
    : `Update a stand running the standard firmware (v2.2.0 or later) to v${firmware.version}. Your Wi-Fi settings will be kept.`;
  consent.checked = false;
  consent.disabled = !factory;
  $("label").hidden = !factory;
  $("#confirm").textContent = factory ? "Select port & install" : "Select port & update";
  $("#confirm").className = factory ? "danger" : "primary";
  $("#confirm").disabled = factory;
  form.hidden = false;
  $("#end").hidden = true;
  status.textContent = "";
  form.onsubmit = event => {
    event.preventDefault();
    if (!writing && (!factory || consent.checked)) runInstall(factory);
  };
  install.showModal();
}

async function verifiedImage(asset) {
  const response = await fetch(asset.name);
  if (!response.ok) throw new Error(`Could not download the firmware (HTTP ${response.status}).`);
  const bytes = await response.arrayBuffer();
  const digest = await crypto.subtle.digest("SHA-256", bytes);
  const hex = Array.from(new Uint8Array(digest), n => n.toString(16).padStart(2, "0")).join("");
  if (hex !== asset.sha256) throw new Error("Firmware checksum mismatch. Reload the page and try again.");
  return URL.createObjectURL(new Blob([bytes]));
}

async function runInstall(factory) {
  const port = await choosePort();
  if (!port) {
    install.close();
    return;
  }
  writing = true;
  form.hidden = true;
  progress.hidden = false;
  progress.removeAttribute("value");
  status.textContent = "Checking firmware…";
  let image;
  let last;
  try {
    const asset = factory ? firmware.factory : firmware.app;
    image = await verifiedImage(asset);
    const manifest = {
      name: "Color Lamp Stand",
      version: firmware.version,
      builds: [{
        chipFamily: "ESP32-S3",
        serialType: "cdc",
        parts: [{ path: image, offset: asset.offset }],
      }],
    };
    // The merged factory image already clears NVS. Never erase the entire chip.
    await flash(event => {
      last = event;
      if (event.state === "writing") progress.value = event.details.percentage;
      status.textContent = event.message;
    }, port, location.href, manifest, false);
    if (last?.state !== "finished") throw new Error(last?.message || "Installation interrupted.");
    $("#title").textContent = "Installation complete";
    status.textContent = `The stand will restart with firmware v${firmware.version}. ` +
      (factory ? "Join the ColorLamp-Setup network to configure Wi-Fi." : "Your saved Wi-Fi settings are unchanged.");
  } catch (error) {
    $("#title").textContent = "Installation failed";
    status.textContent = last?.state === "error" ? last.message : error.message;
    // A connection failure can interrupt ESP Web Tools before it releases the port.
    if (port.readable) await port.close().catch(() => {});
  } finally {
    if (image) URL.revokeObjectURL(image);
    writing = false;
    $("#description").textContent = "";
    progress.hidden = true;
    $("#end").hidden = false;
    $("#done").focus();
  }
}

function preventNavigation(event) {
  if (!writing) return;
  event.preventDefault();
  event.returnValue = true;
}

window.addEventListener("beforeunload", preventNavigation);
install.oncancel = event => { if (writing) event.preventDefault(); };
$("#cancel").onclick = $("#done").onclick = () => install.close();
consent.onchange = () => { $("#confirm").disabled = !consent.checked; };

async function openConsole() {
  const port = await choosePort();
  if (!port) return;
  const terminal = document.createElement("ewt-console");
  const message = $("#port-status");
  const restart = $("#reset");
  const disconnect = $("#disconnect");
  const disconnected = () => {
    message.textContent = "USB disconnected. Close the console and reconnect to start a new session.";
    restart.disabled = true;
    disconnect.textContent = "Close";
  };
  try {
    await port.open({ baudRate: 115200, bufferSize: 8192 });
    terminal.port = port;
    terminal.logger = console;
    terminal.allowInput = false;
    $("#output").replaceChildren(terminal);
    message.textContent = "Connected at 115200 baud. Restart the stand to see startup messages.";
    port.addEventListener("disconnect", disconnected);
    restart.disabled = disconnect.disabled = false;
    disconnect.textContent = "Disconnect";
    restart.onclick = async () => {
      restart.disabled = true;
      try {
        await terminal.reset();
      } catch (error) {
        message.textContent = "Restart failed. " + error.message;
      }
      restart.disabled = !port.readable;
    };
    $("#save").onclick = () => {
      const link = document.createElement("a");
      link.href = URL.createObjectURL(new Blob([terminal.logs()], {type: "text/plain"}));
      link.download = "color-lamp-stand.log";
      link.click();
      setTimeout(() => URL.revokeObjectURL(link.href), 1000);
    };
    disconnect.onclick = () => monitor.close();
    monitor.showModal();
    await new Promise(resolve => monitor.addEventListener("close", resolve, {once: true}));
  } catch (error) {
    notify("Cannot open the console. Close other serial monitors and try again. " + error.message);
  } finally {
    port.removeEventListener("disconnect", disconnected);
    await terminal.disconnect();
    if (port.readable) await port.close().catch(() => {});
    terminal.remove();
    restart.onclick = $("#save").onclick = null;
  }
}

function enableActions(enabled) {
  for (const button of document.querySelectorAll("article button")) button.disabled = !enabled;
}

if (navigator.serial && window.isSecureContext) {
  notify("");
  enableActions(true);
  $("#update").onclick = () => showInstall(false);
  $("#factory").onclick = () => showInstall(true);
  $("#console").onclick = async () => {
    enableActions(false);
    try {
      await openConsole();
    } finally {
      enableActions(true);
    }
  };
} else {
  notify("USB access is unavailable. Open this page over HTTPS in desktop Chrome or Edge to use the installer and console.");
}

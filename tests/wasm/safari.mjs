import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { setTimeout as delay } from "node:timers/promises";

const [base = "http://127.0.0.1:8016", driver = "http://127.0.0.1:4444"] = process.argv.slice(2);
const portable = await readFile(new URL("portable.atom", import.meta.url), "utf8");

async function request(method, path, body) {
  const response = await fetch(driver + path, {
    method,
    headers: { "Content-Type": "application/json" },
    body: body && JSON.stringify(body),
    signal: AbortSignal.timeout(25_000),
  });
  const { value } = await response.json();
  if (!response.ok) throw new Error(value?.message ?? `SafariDriver HTTP ${response.status}`);
  return value;
}

const { sessionId, capabilities } = await request("POST", "/session", {
  capabilities: { alwaysMatch: { browserName: "safari" } },
});
const session = (method, path, body) => request(method, `/session/${sessionId}${path}`, body);
const execute = (script, ...args) => session("POST", "/execute/sync", { script, args });
const state = () => execute(`return Object.fromEntries(["status", "output", "diagnostic"]
  .map(id => [id, document.getElementById(id)?.textContent ?? ""]));`);
const last = async (field, text) => {
  const expiry = Date.now() + 20_000;
  do {
    const result = await state();
    if (result[field].includes(text)) return;
    if (Date.now() >= expiry) assert.fail(`Expected ${text}. Last playground state: ${JSON.stringify(result)}`);
    await delay(150);
  } while (true);
};
const click = (id) => execute("document.getElementById(arguments[0]).click();", id);
const source = (value) => execute(`
  const editor = document.querySelector(".cm-content");
  editor.focus();
  getSelection().selectAllChildren(editor);
  return document.execCommand("insertText", false, arguments[0]);
`, value);

try {
  assert.equal(capabilities.browserName.toLowerCase(), "safari");
  console.log(`Apple Safari ${capabilities.browserVersion}`);
  await session("POST", "/url", { url: new URL("/playground/", base).href });
  await last("status", "Ready to run.");
  await click("run");
  await last("output", "Hello, 世界!");
  assert.equal(await source(portable), true);
  await click("run");
  await last("output", "820 17997000 324202");
  assert.equal(await source("use runtime\nwhile true:\n    runtime.collect()"), true);
  await click("run");
  await last("status", "Running");
  await click("stop");
  await last("status", "Stopped.");
  assert.equal(await source("print('Safari worker recovered')"), true);
  await click("run");
  await last("output", "Safari worker recovered");
  console.log("Apple Safari playground, portable fixture, Stop, and worker recreation passed");
} finally {
  await session("DELETE", "");
}

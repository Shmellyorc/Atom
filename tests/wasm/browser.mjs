import assert from "node:assert/strict";
import { readFile } from "node:fs/promises";
import { createRequire } from "node:module";

const require = createRequire(new URL("../../website/playground/package.json", import.meta.url));
const browsers = require("playwright");
const [base = "http://127.0.0.1:8016", ...engines] = process.argv.slice(2);
const portable = await readFile(new URL("portable.atom", import.meta.url), "utf8");

for (const name of engines.length ? engines : ["chromium", "firefox", "webkit"]) {
  const executablePath = process.env[`ATOM_${name.toUpperCase()}_EXECUTABLE`];
  const browser = await browsers[name].launch({ executablePath, timeout: 20_000 });
  try {
    const page = await browser.newPage();
    page.setDefaultTimeout(12_000);
    await page.route("https://fonts.googleapis.com/**", (route) => route.abort());
    let wasmRequests = 0;
    const errors = [];
    page.on("request", (request) => { if (request.url().endsWith("/atom.wasm")) wasmRequests++; });
    page.on("pageerror", (error) => errors.push(error.message));
    await page.goto(base);
    await page.getByRole("link", { name: "Try the playground" }).click();
    await page.locator("#run:enabled").waitFor();
    assert.equal(wasmRequests, 0);

    const wait = (selector, text) => page.waitForFunction(
      ([selector, text]) => document.querySelector(selector).textContent.includes(text), [selector, text],
      { timeout: 12_000 });
    const setSource = (source) => page.getByRole("textbox", { name: "Atom source code" }).fill(source);
    const run = () => page.getByRole("button", { name: "Run", exact: true }).click();
    await run();
    await wait("#output", "Hello, 世界!");
    assert.equal(wasmRequests, 1);
    await wait("#status", "KiB managed");
    for (const [example, output] of [
      ["Packed records", "Record size: 16"],
      ["JSON and Unicode", "9007199254740993"],
      ["Coroutines", "16"],
    ]) {
      await page.getByRole("combobox", { name: "Example" }).selectOption(example);
      await run();
      await wait("#output", output);
    }
    await setSource(portable);
    await run();
    await wait("#output", "820 17997000 324202");

    await setSource("while true:\n    pass");
    await run();
    await wait("#diagnostic", "instruction limit exceeded");
    await setSource("func recurse(n):\n    return n + recurse(n + 1)\nrecurse(0)");
    await run();
    await wait("#diagnostic", "call depth limit exceeded");
    await setSource("use text\nprint(text.repeat('x', 100000))");
    await run();
    await wait("#diagnostic", "output limit exceeded");
    await setSource("create(u8, 25000000)");
    await run();
    await wait("#diagnostic", "memory");
    await setSource("use net");
    await run();
    await wait("#diagnostic", "unknown module 'net'");

    const long = "use runtime\nwhile true:\n    runtime.collect()";
    await setSource(long);
    await run();
    await wait("#status", "Running");
    await page.getByRole("button", { name: "Stop", exact: true }).click();
    await wait("#status", "Stopped.");
    await setSource("print('run after stop')");
    await run();
    await wait("#output", "run after stop");

    await setSource(long);
    await run();
    await wait("#diagnostic", "Execution exceeded 5 seconds.");
    await setSource("print('run after timeout')");
    await run();
    await wait("#output", "run after timeout");
    await page.getByRole("button", { name: "Reset", exact: true }).click();
    await wait("#status", "Ready to run.");
    assert.equal(await page.locator("#output").textContent(), "");
    await run();
    await wait("#output", "16");

    await page.setViewportSize({ width: 390, height: 844 });
    assert.equal(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth), true);
    assert.deepEqual(errors, []);
    console.log(`${name} ${browser.version()} passed desktop and mobile playground checks`);
  } finally {
    await browser.close();
  }
}

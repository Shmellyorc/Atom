import { mountEditor } from "./assets/editor.mjs";
import { examples } from "./examples.mjs";
import { MAX_SOURCE_BYTES, sourceBytes } from "./limits.mjs";

const runButton = document.querySelector("#run");
const stopButton = document.querySelector("#stop");
const resetButton = document.querySelector("#reset");
const choices = document.querySelector("#example");
const output = document.querySelector("#output");
const diagnostic = document.querySelector("#diagnostic");
const status = document.querySelector("#status");
const linkedSource = new URLSearchParams(location.hash.slice(1)).get("source");
const choicesByName = linkedSource && linkedSource.length <= MAX_SOURCE_BYTES
  ? { "Documentation example": linkedSource, ...examples }
  : examples;
const editor = mountEditor(document.querySelector("#editor"), Object.values(choicesByName)[0], () => {
  run();
  return true;
});

for (const name of Object.keys(choicesByName)) choices.add(new Option(name));
runButton.disabled = false;
resetButton.disabled = false;
choices.disabled = false;
status.textContent = "Ready to run.";

const LOAD_TIMEOUT_MS = 20_000;
const RUN_TIMEOUT_MS = 5_000;
const memory = new Intl.NumberFormat(undefined, { maximumFractionDigits: 1 });
let worker, timer, ready = false, running = false;

function setRunning(value) {
  running = value;
  runButton.disabled = value;
  stopButton.disabled = !value;
}

function finish() {
  clearTimeout(timer);
  setRunning(false);
}

function discard() {
  worker?.terminate();
  worker = undefined;
  ready = false;
  finish();
}

function fail(message) {
  const wasReady = ready;
  discard();
  diagnostic.textContent = message || "The Atom worker stopped unexpectedly.";
  status.textContent = wasReady ? "Run ended." : "Atom could not start. Reload the page or try a current browser.";
}

function deadline() {
  clearTimeout(timer);
  timer = setTimeout(() => fail(ready ? "Execution exceeded 5 seconds." : "Atom could not load within 20 seconds."),
    ready ? RUN_TIMEOUT_MS : LOAD_TIMEOUT_MS);
}

function startWorker() {
  const current = new Worker(new URL("./worker.mjs", import.meta.url), { type: "module" });
  current.addEventListener("error", () => {
    if (current === worker) fail("The Atom worker stopped unexpectedly.");
  });
  current.addEventListener("message", ({ data }) => {
    if (current !== worker) return;
    if (data.type === "ready") {
      ready = true;
      status.textContent = "Running…";
      deadline();
    } else if (data.type === "error") {
      fail(data.message);
    } else if (data.type === "result") {
      const result = data.result;
      finish();
      output.textContent = result.output;
      const location = result.line ? `Line ${result.line}, column ${result.column} — ` : "";
      const message = result.message || (result.status === 0 ? "" : `Atom returned error ${result.status}.`);
      diagnostic.textContent = [location + message, result.trace].filter(Boolean).join("\n");
      const duration = memory.format(result.durationMs);
      const heap = memory.format(result.heapBytes / 1024);
      status.textContent = `${result.status === 0 ? "Finished" : "Run ended"} · ${duration} ms · ${heap} KiB managed`;
    }
  });
  return current;
}

function run() {
  if (running) return;
  output.textContent = "";
  diagnostic.textContent = "";
  let source;
  try {
    source = sourceBytes(editor.read());
  } catch (error) {
    diagnostic.textContent = error.message;
    status.textContent = "Check the source and try again.";
    return;
  }
  try {
    worker ??= startWorker();
    setRunning(true);
    status.textContent = ready ? "Running…" : "Loading Atom…";
    deadline();
    worker.postMessage({ source }, [source.buffer]);
  } catch (error) {
    fail(error.message);
  }
}

function reset() {
  discard();
  editor.replace(choicesByName[choices.value]);
  output.textContent = "";
  diagnostic.textContent = "";
  status.textContent = "Ready to run.";
}

runButton.addEventListener("click", run);
stopButton.addEventListener("click", () => {
  discard();
  status.textContent = "Stopped.";
});
resetButton.addEventListener("click", reset);
choices.addEventListener("change", reset);
window.addEventListener("pagehide", discard);

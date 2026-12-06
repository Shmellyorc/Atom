import { openRuntime } from "./runtime.mjs";

let runtime;
let busy = false;

self.addEventListener("message", async ({ data }) => {
  if (busy) return;
  busy = true;
  try {
    if (!runtime) {
      runtime = await openRuntime();
      self.postMessage({ type: "ready", initializationMs: runtime.initializationMs });
    }
    const result = await runtime.run(data.source, data.limits);
    self.postMessage({ type: "result", result });
  } catch (error) {
    self.postMessage({ type: "error", message: error.message });
    self.close();
  } finally {
    busy = false;
  }
});

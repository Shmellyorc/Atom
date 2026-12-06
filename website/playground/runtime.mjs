import { defaultLimits, maxLimits, MAX_SOURCE_BYTES } from "./limits.mjs";

const argumentTypes = Array(6).fill("number");
const decoder = new TextDecoder("utf-8", { ignoreBOM: true });

export async function openRuntime(moduleUrl) {
  const start = performance.now();
  moduleUrl ??= (await import("./assets/runtime.mjs")).default;
  const { default: createModule } = await import(moduleUrl);
  const wasm = await createModule();
  // BDWGC can unwind the Wasm stack during any entry that allocates managed objects.
  await wasm.ccall("atom_web_initialize", null, [], [], { async: true });
  const initializationMs = performance.now() - start;
  let busy = false;
  let failed = false;

  async function run(source, limits = defaultLimits) {
    if (busy) throw new Error("Atom is already running.");
    if (failed) throw new Error("This Atom instance cannot be reused.");
    if (!(source instanceof Uint8Array) || source.length > MAX_SOURCE_BYTES) {
      throw new RangeError("Source exceeds 128 KiB.");
    }
    const args = Object.keys(maxLimits).map((name) => {
      const value = limits[name] ?? defaultLimits[name];
      if (!Number.isInteger(value) || value <= 0 || value > maxLimits[name]) {
        throw new RangeError(`Invalid execution limit: ${name}`);
      }
      return value;
    });

    const address = wasm._malloc(source.length + 1);
    if (!address) throw new Error("Could not allocate source memory.");
    wasm.HEAPU8.set(source, address);
    wasm.HEAPU8[address + source.length] = 0;
    const start = performance.now();
    busy = true;
    try {
      const status = await wasm.ccall("atom_web_run", "number", argumentTypes,
        [address, source.length, ...args], { async: true });
      wasm._free(address);
      const output = wasm._atom_web_output();
      return {
        status,
        output: decoder.decode(wasm.HEAPU8.subarray(output, output + wasm._atom_web_output_size())),
        message: wasm.UTF8ToString(wasm._atom_web_message()),
        trace: wasm.UTF8ToString(wasm._atom_web_trace()),
        line: wasm._atom_web_line(),
        column: wasm._atom_web_column(),
        heapBytes: wasm._atom_web_heap_bytes(),
        linearBytes: wasm.HEAPU8.length,
        durationMs: performance.now() - start,
      };
    } catch (error) {
      failed = true;
      throw error;
    } finally {
      busy = false;
    }
  }

  return { initializationMs, run };
}

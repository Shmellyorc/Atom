export const MAX_SOURCE_BYTES = 128 * 1024;

export const maxLimits = Object.freeze({
  instructions: 50_000_000,
  calls: 256,
  heapBytes: 32 * 1024 * 1024,
  outputBytes: 64 * 1024,
});

export const defaultLimits = Object.freeze({
  instructions: 5_000_000,
  calls: 128,
  heapBytes: 16 * 1024 * 1024,
  outputBytes: maxLimits.outputBytes,
});

export function sourceBytes(source) {
  if (source.length > MAX_SOURCE_BYTES) throw new RangeError("Source exceeds 128 KiB.");
  const bytes = new TextEncoder().encode(source);
  if (bytes.length > MAX_SOURCE_BYTES) throw new RangeError("Source exceeds 128 KiB.");
  return bytes;
}

import { sourceBytes } from "../../website/playground/limits.mjs";

const identifier = /^[A-Za-z_]\w*$/;
const quoted = /^'/;
const syntax = /\/\/[^\r\n]*|\/\*|\*\/|'''(?:\\[\s\S]|(?!''')[\s\S])*'''|'(?:\\[^\r\n]|[^'\\\r\n])*'|[A-Za-z_]\w*|\?\.|\S/g;

function tokensOf(source) {
  const tokens = [];
  let commentDepth = 0;
  for (const [token] of source.matchAll(syntax)) {
    if (token === "/*") commentDepth++;
    else if (token === "*/" && commentDepth) commentDepth--;
    else if (!commentDepth && !token.startsWith("//")) tokens.push(token);
  }
  return tokens;
}

function importsOf(tokens) {
  const imports = new Map();
  for (const [index, token] of tokens.entries()) {
    if (token !== "use") continue;
    const name = tokens[index + 1] ?? "";
    if (identifier.test(name) || quoted.test(name)) {
      const alias = tokens[index + 2] === "as" ? tokens[index + 3] : name;
      imports.set(alias, name);
    }
  }
  return imports;
}

function requirementsOf(tokens, imports, capabilities) {
  const unavailable = new Set();
  for (const name of imports.values()) {
    if (quoted.test(name)) unavailable.add(`File import ${name}`);
    else if (capabilities.modules.get(name) === null) unavailable.add(`Module ${name}`);
  }
  for (const [index, token] of tokens.entries()) {
    const operator = tokens[index + 1];
    const member = tokens[index + 2] ?? "";
    const module = imports.get(token);
    const exported = capabilities.modules.get(module);
    if (exported && (operator === "." || operator === "?.") && identifier.test(member)
        && !exported.has(member)) {
      unavailable.add(`Function or value ${module}.${member}`);
    }
    if (exported && operator === "[" && quoted.test(member) && tokens[index + 3] === "]"
        && !exported.has(member.slice(1, -1))) {
      unavailable.add(`Function or value ${module}.${member.slice(1, -1)}`);
    }
    if (capabilities.nativeGlobals.has(token) && operator === "("
        && ![".", "?.", "func"].includes(tokens[index - 1])) {
      unavailable.add(`Native built-in ${token}()`);
    }
  }
  return [...unavailable].sort();
}

export async function inspectCapabilities(runtime, blocks, stdlib) {
  const fileImport = await runtime.run(sourceBytes("use './playground-probe.atom' as file_probe"));
  if (fileImport.message !== "file imports are disabled by the host") {
    throw new Error(`Unexpected file import probe: ${fileImport.message}`);
  }
  const modules = new Map();
  const nativeGlobals = new Set();
  const namespaces = new Set();
  const sources = new Map();
  for (const { source, context } of blocks) {
    for (const text of [source, context]) {
      if (text === null || sources.has(text)) continue;
      const tokens = tokensOf(text);
      const imports = importsOf(tokens);
      sources.set(text, { tokens, imports });
      for (const name of imports.values()) {
        if (identifier.test(name)) namespaces.add(name);
      }
    }
  }
  for (const name of [...namespaces].sort()) {
    const probe = `use collection as keys_probe\nuse json as json_probe\nuse ${name} as module_probe\nprint(json_probe.encode(keys_probe.keys(module_probe)))`;
    const result = await runtime.run(sourceBytes(probe));
    if (result.status === 0) modules.set(name, new Set(JSON.parse(result.output)));
    else if (result.message === `unknown module '${name}'`) modules.set(name, null);
    else throw new Error(`Could not inspect ${name}: ${result.message}`);
  }
  for (const [, name] of stdlib.matchAll(/^API\("", "(\w+)"/gm)) {
    const result = await runtime.run(sourceBytes(`assert(${name} != null)`));
    if (result.message === `unknown name '${name}'`) nativeGlobals.add(name);
    else if (result.status !== 0) throw new Error(`Could not inspect ${name}: ${result.message}`);
  }
  const capabilities = { modules, nativeGlobals };
  return {
    modules,
    nativeGlobals,
    unavailable({ source, context }) {
      const { tokens, imports } = sources.get(source);
      const requirements = requirementsOf(tokens, imports, capabilities);
      if (context !== null) {
        // The full source supplies the excerpt's surrounding imports and indirect dependencies.
        const parent = sources.get(context);
        requirements.push(...requirementsOf(parent.tokens, parent.imports, capabilities));
      }
      return [...new Set(requirements)].sort();
    },
  };
}

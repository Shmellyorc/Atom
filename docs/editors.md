# Editor integration

The Atom SDK installs `atomls` alongside `atom` and `atomc`. Put the SDK's `bin` directory on your PATH. AtomLS runs over standard input and output and uses the lexer, parser, lexical resolver, and formatter from the toolchain. Editor requests use source analysis. The server links the analysis and transport components and their support libraries. Confirm the installation with `atomls --version`. When upgrading, update any explicit SDK or language-server path to point to the new installation.

## VS Code and VSCodium

Download the Atom v0.3.0 VSIX from the [v0.3.0 release assets](https://github.com/Shmellyorc/Atom/releases/tag/v0.3.0#assets). Install it from the Extensions view with **Install from VSIX**, or pass `--install-extension path/to/Atom-v0.3.0-vscode.vsix` to `code` or `codium`. Both editors use the same package. Develop or repackage from the repository with Node.js 22 or later.

```sh
cd editors/vscode
npm ci --ignore-scripts
mkdir -p ../../dist
npm run package -- --out ../../dist/Atom-v0.3.0-vscode.vsix
```

Use a directory on PATH, `ATOM_HOME`, or `atom.toolchainPath` to select the installation. `atom.languageServerPath` and `atom.runtimePath` can override individual executables. Relative toolchain paths are resolved against the selected workspace folder. Use **Atom: Show Toolchain Information** to confirm discovery and **Atom: Open Language Server Logs** to inspect server and client messages.

Run, check, compile, build, publish, and REPL commands run in integrated terminals. Set `atom.projectEntry` to change the project entry point from `main.atom`. Set `atom.executionMode` and `atom.programArguments` for runs. Build and publish settings control output paths, build profile, and embedded resources. JIT, native build, and standalone publishing commands depend on the installed runtime's reported capabilities.

Atom requires spaces for syntactic indentation. The extension defaults to four spaces and formats Atom files on save. `atom.formatting.indentWidth` overrides the document's tab size. Range formatting applies spacing corrections inside the selected lines while preserving indentation levels. Use `editor.formatOnSave` to change the save behavior.

## Neovim

Use Neovim 0.11 or later. Add both integration directories to the runtime path. The Neovim configuration uses the shared Vim syntax, filetype, and indentation scripts. Set `ATOMLS` to override the executable or `ATOM_HOME` to point to an SDK. The root is the nearest `atom.project`, `.git` directory, or source directory.

```lua
local atom_editors = '/path/to/atom/share/atom/editors'
vim.opt.runtimepath:prepend(atom_editors .. '/vim')
vim.opt.runtimepath:prepend(atom_editors .. '/neovim')
vim.lsp.config('atomls', {
  settings = { atom = { inlayHints = { parameterNames = true } } },
})
vim.lsp.enable('atomls')
```

Use `CTRL-X CTRL-O` in Insert mode for completion. Use `K` for hover and the built-in LSP functions `vim.lsp.buf.signature_help()`, `vim.lsp.buf.definition()`, `vim.lsp.buf.references()`, `vim.lsp.buf.rename()`, and `vim.lsp.buf.format()` in mappings or from `:lua`. Enable hints for a buffer with `vim.lsp.inlay_hint.enable(true, { bufnr = 0 })`. See `:help lsp-defaults` for your version's default mappings.

## Vim

Add the installed `share/atom/editors/vim` directory to `runtimepath` and enable filetype plugins, indentation, and syntax.

```vim
set runtimepath^=/path/to/atom/share/atom/editors/vim
filetype plugin indent on
syntax enable
```

Vim can use AtomLS through a client such as [vim-lsp](https://github.com/prabirshrestha/vim-lsp). For vim-lsp, add the following to your vimrc.

```vim
augroup atom_vim_lsp
    autocmd!
    autocmd User lsp_setup if executable('atomls') |
        \ call lsp#register_server({'name': 'atomls',
        \ 'cmd': {server_info -> ['atomls', '--stdio']},
        \ 'allowlist': ['atom']}) |
        \ endif
augroup END
```

## Workspace and analysis

`atom.project` uses the project format accepted by `atom run --project`. It supports `module_path = DIRECTORY` entries relative to the configuration file. Relative imports resolve from the importing file. Use `modulePaths` for additional search directories. Open editor buffers override file contents on disk.

The `atom` settings object controls diagnostics, `warnings`, `inlayHints`, `indexing.enabled`, and `indexing.exclude`. Indexing searches workspace folders and skips hidden directories and common build and dependency directories. Exclusions accept names and relative path patterns with `*` and `?`. The server bounds indexed files, document size, and inference depth. Completion for unknown dynamic values can be empty. Export renames require a complete index and decline imports used through indirect access. Dictionary property rename requires binding guarantees that general dynamic access cannot provide.

## Debugging

Atom's VM tracks bytecode-to-source locations and live frames. The VM runs nested calls synchronously and exposes interruption and coroutine suspension. A shared Debug Adapter Protocol server would need resumable frame stops, a safe cross-thread pause mechanism, and debugger metadata for source-level local and capture names. Debugger integration is deferred until those VM capabilities are available.

## Verification

Run the protocol and metadata checks against a built or installed server.

```sh
python3 tests/lsp/run.py build/atomls
python3 tests/lsp/metadata.py
python3 benchmarks/lsp/measure.py build/atomls --samples 1000
```

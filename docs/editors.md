# Editor integration

The Atom SDK installs `atomls` alongside `atom` and `atomc`. Put the SDK's `bin` directory on your PATH. AtomLS runs over standard input and output and uses the lexer, parser, lexical resolver, and formatter from the toolchain. Editor requests use source analysis. The server links the analysis and transport components and their support libraries. Confirm the installation with `atomls --version`.

## VS Code and VSCodium

Install the Atom VSIX from the Extensions view with **Install from VSIX**, or pass `--install-extension path/to/Atom-vscode.vsix` to `code` or `codium`. Both editors use the same package. Develop or repackage from the repository with Node.js 22 or later.

```sh
cd editors/vscode
npm ci --ignore-scripts
mkdir -p ../../dist
npm run package -- --out ../../dist/Atom-vscode.vsix
```

Open an `.atom` file to activate highlighting and start AtomLS. The extension checks PATH and can also find an SDK in the locations below when the editor starts from the desktop. Extract or install the SDK so that the indicated directory contains its `bin` directory or its executables.

| Platform | SDK discovery without PATH |
| --- | --- |
| Linux | `~/.local/opt/atom/bin`, `~/.atom-lang/bin`, `~/.local/bin`, `$XDG_DATA_HOME/atom-lang/bin` (defaults to `~/.local/share/atom-lang/bin`), `/usr/local/bin`, `/usr/bin`, `/opt/atom/bin` |
| macOS | The Linux locations, plus Homebrew or MacPorts bin directories, `/Applications/Atom/bin`, `~/Applications/Atom/bin`, and `~/Library/Application Support/Atom/bin` |
| Windows | `%USERPROFILE%\.atom-lang\bin`, `%LOCALAPPDATA%\Atom\bin`, `%LOCALAPPDATA%\Programs\Atom\bin`, or `Atom\bin` under the Program Files directories |

`ATOM_HOME` and `atom.toolchainPath` can select another installation. `atom.languageServerPath` and `atom.runtimePath` can override individual executables. Relative toolchain paths are resolved against the selected workspace folder. Use **Atom: Show Toolchain Information** to confirm discovery and **Atom: Open Language Server Logs** to inspect server messages. The extension offers an **Install Atom** action when discovery fails. [Official installation guide](https://atom-lang.com/install/)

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

Open a saved Atom source file in a trusted workspace, click its gutter to set a breakpoint, and press **F5**. The extension uses the installed SDK's debugger and can launch the active file without `launch.json`. Continue, step in, step over, step out, pause, and stop use the normal editor debug controls. The Call Stack and Variables views show live Atom frames and their named bindings. Console output appears in the Debug Console.

Debug sessions run source on the interpreter and pause at Atom instruction boundaries. A pause or stop requested during a blocking native call takes effect when that call returns. Native stdout and stderr appear in the Debug Console as execution returns to Atom and when the session ends. The console reports dropped bytes if a burst fills a native output buffer. Worker threads run outside the debugger. Enable **Uncaught runtime errors** in the Breakpoints view to inspect the original failing frames when a runtime error escapes, including after a `finally` block runs.

The debugged program and its child processes read EOF from standard input. Stack frame coordinates refer to the source compiled for the running session.

At a deferred exception stop, the debugger shows bindings saved at the throw site. Shared collections show their current contents, including mutations made during cleanup. Atom budgets 1 MiB per debugger snapshot and prioritizes source frames over variable values. The exception details include the full text trace.

Watch expressions use the selected frame. They support binding names, literals, arithmetic, comparisons, and indexed or named collection reads. Each expression is limited to 4 KiB of source, 128 syntax nodes, and 1 MiB of temporary managed allocations. Calls, assignments, and slices are rejected. Strings in the Variables and Watch views are previewed up to 4 KiB.

Optional launch settings include the source file, working directory, program arguments, project file, module paths, and whether to stop on entry. `atom.debuggerPath` can override the SDK's built-in adapter with a DAP executable that accepts `--stdio`.

## Verification

Run the protocol and metadata checks against a built or installed server.

```sh
python3 tests/lsp/run.py build/atomls
python3 tests/lsp/metadata.py
python3 benchmarks/lsp/measure.py build/atomls --samples 1000
```

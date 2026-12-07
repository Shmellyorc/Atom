# Atom Language

Edit Atom source files in VS Code or VSCodium. The extension provides syntax highlighting, snippets, diagnostics, completion, hover, signature help, symbol navigation, rename, formatting, semantic highlighting, and optional inlay hints.

Install the Atom SDK and the VSIX through **Extensions → Install from VSIX**. Open an `.atom` file to start the language server. The extension finds the SDK on PATH or in a supported desktop installation directory. Use **Atom: Show Toolchain Information** to see the selected executables. [Install Atom](https://atom-lang.com/install/)

Set a breakpoint in a saved Atom file and press **F5** to debug it with the installed Atom SDK. Use the normal step, continue, pause, and stop controls. A launch configuration is optional.

Use the Command Palette to run, check, compile, build, or publish an Atom program. These commands use the installed SDK. **Atom: Run Project** opens `main.atom` by default. Set `atom.projectEntry` to choose a different file and `atom.programArguments` to pass arguments. A nearby `atom.project` supplies module search paths.

Atom uses spaces for indentation. Format on save is enabled for Atom files. The diagnostics, warnings, inlay hints, workspace index, and build outputs can be configured under **Settings → Atom**.

See the [editor documentation](https://github.com/Shmellyorc/Atom/blob/main/docs/editors.md) for installation and configuration details.

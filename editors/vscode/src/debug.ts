import * as path from 'node:path';
import * as vscode from 'vscode';
import { projectConfig } from './commands';
import { discover, showInstallationProblem } from './toolchain';

export function registerDebugger(context: vscode.ExtensionContext): void {
    const provider: vscode.DebugConfigurationProvider = {
        resolveDebugConfiguration(_folder, configuration) {
            if (configuration.type) {
                return configuration;
            }
            const document = vscode.window.activeTextEditor?.document;
            if (document?.languageId === 'atom' && document.uri.scheme === 'file') {
                return { type: 'atom', request: 'launch', name: 'Debug Atom File', program: document.uri.fsPath };
            }
            void vscode.window.showErrorMessage('Open a saved Atom file to start debugging.');
            return undefined;
        },
        async resolveDebugConfigurationWithSubstitutedVariables(folder, configuration) {
            if (!vscode.workspace.isTrusted) {
                void vscode.window.showErrorMessage('Trust this workspace to debug Atom programs.');
                return undefined;
            }

            const document = vscode.window.activeTextEditor?.document;
            const root = folder?.uri.fsPath;
            const file = configuration.program || (document?.languageId === 'atom' && document.uri.scheme === 'file'
                ? document.uri.fsPath : undefined);
            if (typeof file !== 'string' || !file.endsWith('.atom')) {
                void vscode.window.showErrorMessage('Open a saved Atom file to start debugging.');
                return undefined;
            }
            const base = root ?? (document?.uri.scheme === 'file' ? path.dirname(document.uri.fsPath) : undefined);
            if (!path.isAbsolute(file) && !base) {
                void vscode.window.showErrorMessage('The Atom program path must be absolute outside a workspace.');
                return undefined;
            }
            configuration.program = path.isAbsolute(file) ? file : path.resolve(base!, file);

            const openSource = vscode.workspace.textDocuments.find(item => item.uri.fsPath === configuration.program);
            if (openSource?.isDirty && !await openSource.save()) {
                void vscode.window.showErrorMessage('Save the Atom source file before debugging.');
                return undefined;
            }

            const directory = path.dirname(configuration.program);
            configuration.project = configuration.project
                ? path.resolve(root ?? directory, configuration.project) : await projectConfig(directory, root);
            configuration.cwd = configuration.cwd ? path.resolve(root ?? directory, configuration.cwd)
                : configuration.project ? path.dirname(configuration.project) : root ?? directory;
            const config = vscode.workspace.getConfiguration('atom', vscode.Uri.file(configuration.program));
            configuration.args ??= config.get<string[]>('programArguments', []);
            const paths: string[] = configuration.modulePaths ?? config.get<string[]>('modulePaths', []);
            configuration.modulePaths = paths.map(item => path.resolve(configuration.cwd, item));
            return configuration;
        }
    };
    const adapter: vscode.DebugAdapterDescriptorFactory = {
        async createDebugAdapterDescriptor(session) {
            const toolchain = await discover(session.workspaceFolder);
            if (!toolchain.debugger) {
                const problem = toolchain.debuggerProblem ?? 'The Atom debugger could not be started.';
                void showInstallationProblem(problem);
                return undefined;
            }
            return new vscode.DebugAdapterExecutable(toolchain.debugger.command, toolchain.debugger.args,
                { cwd: session.configuration.cwd });
        }
    };

    context.subscriptions.push(
        vscode.debug.registerDebugConfigurationProvider('atom', provider),
        vscode.debug.registerDebugAdapterDescriptorFactory('atom', adapter)
    );
}

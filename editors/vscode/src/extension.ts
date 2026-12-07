import * as vscode from 'vscode';
import { LanguageClient, LanguageClientOptions, ServerOptions } from 'vscode-languageclient/node';
import { folderFor, runOperation } from './commands';
import { registerDebugger } from './debug';
import { discover, showInstallationProblem } from './toolchain';

let client: LanguageClient | undefined;
let pending = Promise.resolve();

export function activate(context: vscode.ExtensionContext): void {
    registerDebugger(context);
    const output = vscode.window.createOutputChannel('Atom Language Server', { log: true });
    const restart = (): Promise<void> => {
        pending = pending.catch(() => undefined).then(async () => {
            if (client) {
                await client.dispose();
            }
            client = undefined;
            const folder = folderFor(vscode.window.activeTextEditor?.document.uri);
            const toolchain = await discover(folder);
            if (!toolchain.server) {
                output.error(toolchain.problem ?? 'AtomLS could not be started.');
                void showInstallationProblem(toolchain.problem ?? 'AtomLS could not be started.');
                return;
            }
            output.info(`Starting ${toolchain.serverVersion ?? 'AtomLS'} at ${toolchain.server}`);
            const server: ServerOptions = {
                command: toolchain.server,
                args: ['--stdio'],
                options: { cwd: folder?.uri.fsPath }
            };
            const options: LanguageClientOptions = {
                documentSelector: [{ scheme: 'file', language: 'atom' }, { scheme: 'untitled', language: 'atom' }],
                outputChannel: output,
                traceOutputChannel: output,
                initializationOptions: { atomSemanticTypes: true },
                synchronize: { configurationSection: 'atom' }
            };
            client = new LanguageClient('atom', 'Atom Language Server', server, options);
            await client.start();
            const initialized = client.initializeResult;
            const version = initialized?.serverInfo?.version;
            const triggers = initialized?.capabilities.completionProvider?.triggerCharacters;
            output.info(`AtomLS${version ? ` ${version}` : ''} initialized over stdio. ` +
                `Completion triggers: ${triggers?.map(trigger => JSON.stringify(trigger)).join(', ') || 'none'}.`);
        }).catch((error: unknown) => {
            output.error(String(error));
            void vscode.window.showErrorMessage('AtomLS could not be started. Open the Atom Language Server output for details.');
        });
        return pending;
    };
    context.subscriptions.push(output,
        vscode.commands.registerCommand('atom.restartLanguageServer', restart),
        vscode.commands.registerCommand('atom.showLogs', () => output.show()),
        vscode.commands.registerCommand('atom.format', () => vscode.commands.executeCommand('editor.action.formatDocument')),
        vscode.commands.registerCommand('atom.showToolchain', async () => {
            const toolchain = await discover(folderFor(vscode.window.activeTextEditor?.document.uri));
            output.info([toolchain.runtimeVersion, toolchain.runtime, toolchain.serverVersion,
                toolchain.server, toolchain.debugger?.command, toolchain.problem,
                toolchain.debuggerProblem].filter(Boolean).join('\n'));
            output.show();
        }),
        vscode.workspace.onDidGrantWorkspaceTrust(() => void restart()),
        vscode.workspace.onDidChangeConfiguration(event => {
            const changed = ['toolchainPath', 'languageServerPath']
                .some(key => event.affectsConfiguration('atom.' + key));
            if (changed) {
                void restart();
            }
        })
    );
    const operations = ['run', 'runProject', 'runVM', 'runJIT', 'compile', 'build', 'publish', 'check', 'repl'] as const;
    for (const operation of operations) {
        context.subscriptions.push(vscode.commands.registerCommand('atom.' + operation, async (uri?: vscode.Uri) => {
            try {
                await runOperation(operation, uri);
            } catch (error) {
                void vscode.window.showErrorMessage(error instanceof Error ? error.message : String(error));
            }
        }));
    }
    if (vscode.workspace.textDocuments.some(document => document.languageId === 'atom')) {
        void restart();
    } else {
        const firstDocument = vscode.workspace.onDidOpenTextDocument(document => {
            if (document.languageId === 'atom') {
                firstDocument.dispose();
                void restart();
            }
        });
        context.subscriptions.push(firstDocument);
    }
}

export async function deactivate(): Promise<void> {
    await pending;
    await client?.dispose();
}

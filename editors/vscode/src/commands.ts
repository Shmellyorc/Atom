import * as path from 'node:path';
import * as vscode from 'vscode';
import { discover } from './toolchain';

async function exists(file: string): Promise<boolean> {
    try {
        return ((await vscode.workspace.fs.stat(vscode.Uri.file(file))).type & vscode.FileType.File) !== 0;
    } catch {
        return false;
    }
}

export async function projectConfig(start: string, root?: string): Promise<string | undefined> {
    let directory = start;
    for (let depth = 0; depth < 32; ++depth) {
        const file = path.join(directory, 'atom.project');
        if (await exists(file)) {
            return file;
        }
        const parent = path.dirname(directory);
        if (directory === root || parent === directory) {
            break;
        }
        directory = parent;
    }
    return undefined;
}

type Operation = 'run' | 'runProject' | 'runVM' | 'runJIT' | 'compile' | 'build' | 'publish' | 'check' | 'repl';

export function folderFor(uri?: vscode.Uri): vscode.WorkspaceFolder | undefined {
    return (uri && vscode.workspace.getWorkspaceFolder(uri)) ?? vscode.workspace.workspaceFolders?.[0];
}

export async function runOperation(operation: Operation, uri?: vscode.Uri): Promise<void> {
    if (!vscode.workspace.isTrusted) {
        throw new Error('Trust this workspace to run Atom commands.');
    }

    const document = vscode.window.activeTextEditor?.document;
    const source = uri ?? document?.uri;
    const folder = (source && vscode.workspace.getWorkspaceFolder(source)) ??
        (operation === 'runProject' || !source ? folderFor(source) : undefined);
    const config = vscode.workspace.getConfiguration('atom', folder?.uri);
    const toolchain = await discover(folder);
    if (!toolchain.runtime) {
        throw new Error('The Atom runtime was not found. Check atom.toolchainPath or atom.runtimePath.');
    }

    const activeFile = source?.scheme === 'file' && source.fsPath.endsWith('.atom') ? source.fsPath : undefined;
    const root = folder?.uri.fsPath;
    const activeDir = activeFile && path.dirname(activeFile);
    const project = activeDir || root ? await projectConfig(activeDir || root!, root) : undefined;
    const cwd = project ? path.dirname(project) : root || activeDir;
    let file = activeFile;
    if (operation === 'runProject') {
        if (!cwd) {
            throw new Error('Open an Atom project before running it.');
        }
        file = path.resolve(cwd, config.get('projectEntry', 'main.atom'));
        if (!await exists(file)) {
            throw new Error('Project entry point was not found at ' + file + '. Check atom.projectEntry.');
        }
    }
    const args: string[] = [];
    if (operation === 'repl') {
        args.push('repl');
    } else {
        if (!file) {
            throw new Error('Open an Atom source file before running this command.');
        }
        const openSource = vscode.workspace.textDocuments.find(item => item.uri.fsPath === file);
        if (openSource?.isDirty && !await openSource.save()) {
            throw new Error('Save the Atom source file before running this command.');
        }
        const runs = operation.startsWith('run');
        args.push(runs ? 'run' : operation, file);
        if (runs) {
            let mode = config.get<string>('executionMode', 'vm');
            if (operation === 'runVM') {
                mode = 'vm';
            } else if (operation === 'runJIT') {
                mode = 'jit';
            }

            if (mode === 'jit' && !toolchain.help?.includes('--jit')) {
                throw new Error('This Atom toolchain has no JIT backend. Select VM mode or install a JIT-enabled build.');
            }
            args.push(mode === 'jit' ? '--jit' : '--vm');
        }
        if (runs || operation === 'build' || operation === 'publish') {
            if (!runs && !toolchain.help?.includes('atom ' + operation + ' FILE')) {
                throw new Error('This Atom toolchain does not support atom ' + operation + '.');
            }
            if (project) {
                args.push('--project', project);
            }
            for (const directory of config.get<string[]>('modulePaths', [])) {
                args.push('--module-path', path.resolve(cwd || path.dirname(file), directory));
            }
        }
        if (runs) {
            args.push('--', ...config.get<string[]>('programArguments', []));
        }
        if (operation === 'compile' || operation === 'build' || operation === 'publish') {
            const base = path.basename(file, '.atom');
            const suffix = operation === 'compile' ? '.atomb' : process.platform === 'win32' ? '.exe' : '';
            const fallback = base + (operation === 'publish' && !suffix ? '-standalone' : '') + suffix;
            const setting = operation === 'publish' ? 'publish.output' : operation === 'build' ? 'build.output' : 'build.bytecodeOutput';
            args.push('-o', path.resolve(cwd || path.dirname(file), config.get<string>(setting) || fallback));
            if (operation === 'build') {
                const profile = config.get<string>('build.profile', 'default');
                if (profile === 'strip' || profile === 'debug') {
                    args.push('--' + profile);
                }
            }
            if (operation === 'build' || operation === 'publish') {
                const resources = config.get<Record<string, string>>(operation + '.resources', {});
                for (const [name, resource] of Object.entries(resources)) {
                    args.push('--resource', name + '=' + path.resolve(cwd || path.dirname(file), resource));
                }
            }
        }
    }
    const execution = new vscode.ProcessExecution(toolchain.runtime, args, { cwd });
    const task = new vscode.Task({ type: 'atom', operation }, folder ?? vscode.TaskScope.Global,
        operation, 'Atom', execution);
    task.presentationOptions = { reveal: vscode.TaskRevealKind.Always, panel: vscode.TaskPanelKind.Dedicated };
    await vscode.tasks.executeTask(task);
}

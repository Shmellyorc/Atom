import { access, realpath, stat } from 'node:fs/promises';
import { constants } from 'node:fs';
import { execFile } from 'node:child_process';
import { homedir } from 'node:os';
import * as path from 'node:path';
import { promisify } from 'node:util';
import * as vscode from 'vscode';

const execute = promisify(execFile);
const binary = (name: string) => name + (process.platform === 'win32' ? '.exe' : '');
const installPage = vscode.Uri.parse('https://atom-lang.com/install/');

export interface Toolchain {
    server?: string;
    runtime?: string;
    serverVersion?: string;
    runtimeVersion?: string;
    help?: string;
    debugger?: { command: string; args: string[] };
    debuggerProblem?: string;
    problem?: string;
}

function configured(value: string | undefined, folder: vscode.WorkspaceFolder | undefined): string | undefined {
    if (!value) {
        return undefined;
    }
    const resolved = value.replace(/^~(?=[/\\])/, homedir());
    if (path.isAbsolute(resolved)) {
        return resolved;
    }
    return folder && path.resolve(folder.uri.fsPath, resolved);
}

async function executable(file: string): Promise<string | undefined> {
    try {
        await access(file, process.platform === 'win32' ? constants.F_OK : constants.X_OK);
        if ((await stat(file)).isFile()) {
            return await realpath(file);
        }
    } catch {
        return undefined;
    }
    return undefined;
}

function installDirectories(): string[] {
    const home = homedir();
    const env = process.env;
    const dirs = [path.join(home, '.local', 'bin'), path.join(home, '.atom-lang', 'bin')];
    if (process.platform === 'win32') {
        for (const root of [env.LOCALAPPDATA, env.ProgramW6432, env.ProgramFiles, env['ProgramFiles(x86)']]) {
            if (root) {
                dirs.push(path.join(root, 'Atom', 'bin'), path.join(root, 'Atom'));
            }
        }
        if (env.LOCALAPPDATA) {
            dirs.push(path.join(env.LOCALAPPDATA, 'Programs', 'Atom', 'bin'));
        }
    } else {
        const data = env.XDG_DATA_HOME && path.isAbsolute(env.XDG_DATA_HOME)
            ? env.XDG_DATA_HOME : path.join(home, '.local', 'share');
        dirs.push(path.join(data, 'atom-lang', 'bin'), path.join(home, '.local', 'opt', 'atom', 'bin'),
            '/usr/local/bin', '/usr/bin', '/opt/atom/bin');
        if (process.platform === 'darwin') {
            dirs.push('/opt/homebrew/bin', '/opt/local/bin', '/Applications/Atom/bin',
                path.join(home, 'Applications', 'Atom', 'bin'),
                path.join(home, 'Library', 'Application Support', 'Atom', 'bin'));
        }
    }
    return dirs;
}

export async function showInstallationProblem(message: string): Promise<void> {
    if (await vscode.window.showWarningMessage(message, 'Install Atom') === 'Install Atom') {
        await vscode.env.openExternal(installPage);
    }
}

async function probe(file: string, argument: string): Promise<string | undefined> {
    try {
        const result = await execute(file, [argument], { timeout: 2500, windowsHide: true, cwd: path.dirname(file) });
        return result.stdout.trim();
    } catch {
        return undefined;
    }
}

export async function discover(folder?: vscode.WorkspaceFolder): Promise<Toolchain> {
    const config = vscode.workspace.getConfiguration('atom', folder?.uri);
    function machineSetting(key: string): string | undefined {
        if (vscode.workspace.isTrusted) {
            return config.get<string>(key);
        }
        // A workspace executable override can run arbitrary programs during probing.
        return config.inspect<string>(key)?.globalValue;
    }
    const toolchain = configured(machineSetting('toolchainPath'), folder);
    const configuredServer = machineSetting('languageServerPath');
    const configuredRuntime = machineSetting('runtimePath');
    const configuredDebugger = machineSetting('debuggerPath');
    const serverPath = configured(configuredServer, folder);
    const runtimePath = configured(configuredRuntime, folder);
    const directories = [
        toolchain && path.join(toolchain, 'bin'), toolchain,
        process.env.ATOM_HOME && path.join(process.env.ATOM_HOME, 'bin'), process.env.ATOM_HOME,
        ...(process.env.PATH || '').split(path.delimiter)
            .map(directory => process.platform === 'win32' ? directory.replace(/^"(.*)"$/, '$1') : directory),
        ...installDirectories()
    ].filter((dir): dir is string => !!dir && path.isAbsolute(dir));
    const candidateServers = serverPath ? [serverPath] :
        [...new Set(directories)].map(dir => path.join(dir, binary('atomls')));
    const result: Toolchain = {};
    if (configuredServer && !serverPath) {
        result.problem = 'Use an absolute Atom language server path outside a workspace.';
    } else {
        for (const candidate of candidateServers) {
            const candidateFile = await executable(candidate);
            if (!candidateFile) {
                continue;
            }

            const version = await probe(candidateFile, '--version');
            const match = /^atomls (\S+) \(tooling API (\d+)\)$/.exec(version || '');
            if (match && match[2] === '1') {
                result.server = candidateFile;
                result.serverVersion = version;
                result.problem = undefined;
                break;
            }

            result.problem = 'Incompatible Atom language server at ' + candidateFile +
                '. Install a toolchain with tooling API 1 or update atom.languageServerPath.';
        }
    }
    if (!result.server && !result.problem) {
        result.problem = configuredServer
            ? 'AtomLS was not found at the configured atom.languageServerPath.'
            : 'AtomLS was not found. Install the Atom SDK to enable language features.';
    }
    const runtimeDirs = [...new Set([result.server && path.dirname(result.server), ...directories])];
    let runtimeCandidates: string[] = [];
    if (runtimePath) {
        runtimeCandidates = [runtimePath];
    } else if (!configuredRuntime) {
        runtimeCandidates = runtimeDirs
            .filter((directory): directory is string => !!directory)
            .map(directory => path.join(directory, binary('atom')));
    }

    for (const candidate of runtimeCandidates) {
        const file = await executable(candidate);
        const version = file && await probe(file, '--version');
        if (file && version && /^Atom \d+\.\d+\.\d+\S*$/.test(version)) {
            result.runtime = file;
            result.runtimeVersion = version;
            result.help = await probe(file, '--help');
            break;
        }
    }
    if (configuredDebugger) {
        const file = configured(configuredDebugger, folder);
        const command = file && await executable(file);
        if (command) {
            result.debugger = { command, args: ['--stdio'] };
        } else {
            result.debuggerProblem = 'The Atom debugger was not found at the configured atom.debuggerPath.';
        }
    } else if (result.runtime && result.help?.includes('atom debug --stdio')) {
        result.debugger = { command: result.runtime, args: ['debug', '--stdio'] };
    } else {
        result.debuggerProblem = result.runtime
            ? 'This Atom SDK has no debugger. Install an Atom SDK with debugger support.'
            : 'The Atom SDK was not found. Install Atom to debug this program.';
    }
    return result;
}

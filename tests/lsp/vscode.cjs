const assert = require('node:assert/strict');
const vscode = require('vscode');

async function retry(check) {
    for (let attempt = 0; attempt < 100; ++attempt) {
        const value = await check();
        if (value) return value;
        await new Promise(resolve => setTimeout(resolve, 50));
    }
    throw new Error('The Atom language client did not provide a result.');
}

exports.run = async function () {
    const root = vscode.workspace.workspaceFolders[0].uri;
    const uri = vscode.Uri.joinPath(root, 'editor.atom');
    const source = "use math\nplayer = { name = 'Bob', health = 100 }\nprint(math.clamp(10, 0, 100))\nplayer.\n";
    await vscode.workspace.fs.writeFile(uri, Buffer.from(source));
    const doc = await vscode.workspace.openTextDocument(uri);
    const editor = await vscode.window.showTextDocument(doc);
    assert.equal(doc.languageId, 'atom');
    const extension = vscode.extensions.getExtension('shmellyorc.atom-language');
    assert.ok(extension);
    const completion = await retry(() => vscode.commands.executeCommand('vscode.executeCompletionItemProvider',
        uri, new vscode.Position(3, 7), '.').then(result =>
        result?.items.find(item => item.label === 'health')));
    assert.equal(completion.label, 'health');
    await retry(() => vscode.languages.getDiagnostics(uri).some(item => item.source === 'atomls'));
    const hover = await vscode.commands.executeCommand('vscode.executeHoverProvider', uri, new vscode.Position(2, 13));
    assert.match(hover[0].contents[0].value, /clamp\(value, lower, upper\)/);
    const signature = await vscode.commands.executeCommand('vscode.executeSignatureHelpProvider', uri, new vscode.Position(2, 25));
    assert.ok(signature.signatures.length);
    const definition = await vscode.commands.executeCommand('vscode.executeDefinitionProvider', uri, new vscode.Position(3, 2));
    assert.equal(definition[0].range.start.line, 1);

    await editor.edit(edit => edit.replace(new vscode.Range(3, 0, 3, 7), 'health=player.health'));
    await retry(() => !vscode.languages.getDiagnostics(uri).some(item => item.severity === vscode.DiagnosticSeverity.Error));
    const formatting = await vscode.commands.executeCommand('vscode.executeFormatDocumentProvider', uri,
        { tabSize: 4, insertSpaces: true });
    assert.ok(formatting.length);
    const formatted = new vscode.WorkspaceEdit();
    formatted.set(uri, formatting);
    assert.ok(await vscode.workspace.applyEdit(formatted));
    assert.match(doc.getText(), /health = player.health/);
    const rename = await vscode.commands.executeCommand('vscode.executeDocumentRenameProvider',
        uri, new vscode.Position(3, 9), 'hero');
    assert.equal(rename.get(uri).length, 2);
    assert.ok((await vscode.commands.getCommands()).includes('atom.runProject'));
    const exitCode = await new Promise((resolve, reject) => {
        const timer = setTimeout(() => {
            listener.dispose();
            reject(new Error('The Atom bytecode task did not finish.'));
        }, 8000);
        const listener = vscode.tasks.onDidEndTaskProcess(event => {
            if (event.execution.task.definition.type !== 'atom' ||
                event.execution.task.definition.operation !== 'compile') return;
            clearTimeout(timer);
            listener.dispose();
            resolve(event.exitCode);
        });
        vscode.commands.executeCommand('atom.compile', uri).then(undefined, reject);
    });
    assert.equal(exitCode, 0);
    assert.ok((await vscode.workspace.fs.stat(vscode.Uri.joinPath(root, 'editor.atomb'))).size > 0);
    await debugCurrentFile(root);
    await vscode.workspace.fs.writeFile(vscode.Uri.joinPath(root, 'editor-tested'), Buffer.from(vscode.version));
};

async function debugCurrentFile(root) {
    const uri = vscode.Uri.joinPath(root, 'debug.atom');
    await vscode.workspace.fs.writeFile(uri, Buffer.from(
        'func calculate(n):\n    x = n + 1\n    return x * 2\nresult = calculate(20)\nprint(result)\n'));
    await vscode.window.showTextDocument(await vscode.workspace.openTextDocument(uri));
    const breakpoint = new vscode.SourceBreakpoint(new vscode.Location(uri, new vscode.Position(3, 0)));
    const messages = [];
    let session;
    const tracker = vscode.debug.registerDebugAdapterTrackerFactory('atom', {
        createDebugAdapterTracker(active) {
            session = active;
            return { onDidSendMessage(message) { messages.push(message); } };
        }
    });
    try {
        vscode.debug.addBreakpoints([breakpoint]);
        // This is the command behind F5. These workspaces have no launch.json.
        await vscode.commands.executeCommand('workbench.action.debug.start');
        const take = (event, predicate = () => true) => retry(() => {
            const index = messages.findIndex(item => item.type === 'event' && item.event === event && predicate(item));
            return index >= 0 && messages.splice(index, 1)[0];
        });
        const stopped = await take('stopped');
        assert.equal(stopped.body.reason, 'breakpoint');
        const trace = () => session.customRequest('stackTrace', { threadId: 1 });
        assert.equal((await trace()).stackFrames[0].line, 4);
        await session.customRequest('stepIn', { threadId: 1 });
        assert.equal((await take('stopped')).body.reason, 'step');
        const frame = (await trace()).stackFrames[0];
        assert.equal(frame.name, 'calculate');
        const { scopes } = await session.customRequest('scopes', { frameId: frame.id });
        const locals = await session.customRequest('variables', { variablesReference: scopes[0].variablesReference });
        assert.equal(locals.variables.find(item => item.name === 'n').value, '20');
        const watch = await session.customRequest('evaluate', {
            frameId: frame.id, context: 'watch', expression: 'n + 2'
        });
        assert.equal(watch.result, '22');
        await session.customRequest('next', { threadId: 1 });
        assert.equal((await take('stopped')).body.reason, 'step');
        assert.equal((await trace()).stackFrames[0].line, 3);
        await session.customRequest('stepOut', { threadId: 1 });
        assert.equal((await take('stopped')).body.reason, 'step');
        assert.equal((await trace()).stackFrames[0].name, '<module>');
        await session.customRequest('continue', { threadId: 1 });
        assert.match((await take('output', message => /42/.test(message.body.output))).body.output, /42/);
        await take('terminated');

        await retry(() => !vscode.debug.activeDebugSession);
        vscode.debug.removeBreakpoints([breakpoint]);
        const loop = vscode.Uri.joinPath(root, 'debug-loop.atom');
        await vscode.workspace.fs.writeFile(loop, Buffer.from('while true:\n    pass\n'));
        await vscode.window.showTextDocument(await vscode.workspace.openTextDocument(loop));
        messages.length = 0;
        await vscode.commands.executeCommand('workbench.action.debug.start');
        await retry(() => messages.some(item => item.command === 'configurationDone' && item.success));
        await session.customRequest('pause', { threadId: 1 });
        assert.equal((await take('stopped')).body.reason, 'pause');
        assert.equal((await trace()).stackFrames[0].name, '<module>');
        await vscode.debug.stopDebugging(session);
        await take('terminated');
    } catch (error) {
        const evidence = { error: String(error?.stack ?? error), messages };
        await vscode.workspace.fs.writeFile(vscode.Uri.joinPath(root, 'debug-test-failure.json'),
            Buffer.from(JSON.stringify(evidence, null, 2)));
        throw error;
    } finally {
        if (vscode.debug.activeDebugSession) {
            await vscode.debug.stopDebugging().then(undefined, () => undefined);
        }
        vscode.debug.removeBreakpoints([breakpoint]);
        tracker.dispose();
    }
}

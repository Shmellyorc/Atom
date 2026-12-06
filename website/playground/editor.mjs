import { defaultKeymap, history, historyKeymap } from "@codemirror/commands";
import { HighlightStyle, StreamLanguage, indentService, syntaxHighlighting } from "@codemirror/language";
import { EditorState } from "@codemirror/state";
import { EditorView, keymap, lineNumbers } from "@codemirror/view";
import { tags } from "@lezer/highlight";
import grammar from "../../editors/vscode/syntaxes/atom.tmLanguage.json";

const keywordStyles = new Map([
  ["constant.language.atom", "bool"],
  ["keyword.control.atom", "keyword"],
  ["keyword.declaration.atom", "keyword"],
  ["storage.type.atom", "typeName"],
  ["support.function.atom", "builtin"],
]);
const words = grammar.patterns
  .filter(({ name }) => keywordStyles.has(name))
  .map(({ name, match }) => [new RegExp(`^(?:${match})`), keywordStyles.get(name)]);
const number = new RegExp("^" + grammar.patterns.find(({ name }) => name === "constant.numeric.atom").match);

const language = StreamLanguage.define({
  startState: () => ({ commentDepth: 0, tripleString: false }),
  token(stream, state) {
    if (state.commentDepth) {
      if (stream.match("/*")) state.commentDepth++;
      else if (stream.match("*/")) state.commentDepth--;
      else stream.eatWhile(/[^*/]/) || stream.next();
      return "comment";
    }
    if (state.tripleString) {
      if (stream.match("'''")) state.tripleString = false;
      else if (stream.eat("\\")) stream.next();
      else stream.eatWhile(/[^'\\]/) || stream.next();
      return "string";
    }
    if (stream.eatSpace()) return null;
    if (stream.match("//")) {
      stream.skipToEnd();
      return "comment";
    }
    if (stream.match("/*")) {
      state.commentDepth = 1;
      return "comment";
    }
    if (stream.match("'''")) {
      state.tripleString = true;
      return "string";
    }
    if (stream.match(/'(?:\\.|[^'\\])*'?/u)) return "string";
    if (stream.match(number)) return "number";
    if (stream.match(/^[\p{L}_][\p{L}\p{N}_]*/u)) {
      const word = stream.current();
      const context = word + stream.string.slice(stream.pos);
      if (/^(?:and|or|not)$/.test(word)) return "operator";
      return words.find(([pattern]) => pattern.exec(context)?.[0] === word)?.[1] ?? null;
    }
    if (stream.match(/^(?:\?\?|\?\.|\.{2,3}|\*\*|<<|>>|[-+*/%=!<>]=?|[&|^~])/)) return "operator";
    stream.next();
    return null;
  },
  tokenTable: { builtin: tags.standard(tags.name) },
  languageData: { commentTokens: { line: "//", block: { open: "/*", close: "*/" } } },
});

const highlighting = HighlightStyle.define([
  { tag: [tags.keyword, tags.operator], color: "#a4380a", fontWeight: "700" },
  { tag: [tags.typeName, tags.standard(tags.name)], color: "#54408e" },
  { tag: [tags.bool, tags.number], color: "#80386a" },
  { tag: tags.string, color: "#21613c" },
  { tag: tags.comment, color: "#5d6672", fontStyle: "italic" },
]);

export function mountEditor(parent, source, run) {
  const extensions = [
    language,
    syntaxHighlighting(highlighting),
    lineNumbers(),
    history(),
    keymap.of([{ key: "Mod-Enter", run }, ...defaultKeymap, ...historyKeymap]),
    EditorView.contentAttributes.of({ "aria-label": "Atom source code", spellcheck: "false" }),
    EditorView.lineWrapping,
    indentService.of((context, position) => {
      const line = context.state.doc.lineAt(position);
      if (line.number === 1) return 0;
      const previous = context.state.doc.line(line.number - 1);
      return context.lineIndent(previous.from) + (previous.text.trimEnd().endsWith(":") ? 4 : 0);
    }),
  ];
  const state = (doc) => EditorState.create({ doc, extensions });
  const editor = new EditorView({ state: state(source), parent });
  return {
    read: () => editor.state.doc.toString(),
    replace: (doc) => editor.setState(state(doc)),
  };
}

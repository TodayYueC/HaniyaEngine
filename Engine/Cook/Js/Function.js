// The body of the function that starts at a line and column, as QuickJS reports them, in UTF-8 bytes;
// null when there is none. Gets { text, line, column }.
(argument) => {
  "use strict";
  const { text, line, column } = JSON.parse(argument);
  const tree = globalThis.acorn.Parser.parse(text, { ecmaVersion: "latest", sourceType: "module" });
  let at = 0;
  for (let n = 1; n < line; n++) at = text.indexOf("\n", at) + 1;
  for (let n = 1; n < column; n++) at += text.codePointAt(at) > 0xffff ? 2 : 1;
  const bytes = (end) => {
    let out = 0;
    for (let i = 0; i < end; i++) {
      const c = text.charCodeAt(i);
      out += c < 0x80 ? 1 : c < 0x800 ? 2 : c >= 0xd800 && c < 0xe000 ? 2 : 3;
    }
    return out;
  };
  let found = null;
  const visit = (node) => {
    if (at < node.start || at >= node.end) return;
    // The place is somewhere before the body: at the name, the parameters or the arrow.
    if (node.type === "FunctionExpression" || node.type === "FunctionDeclaration" || node.type === "ArrowFunctionExpression") if (at < node.body.start) found = node.body;
    for (const key in node) for (const child of Array.isArray(node[key]) ? node[key] : [node[key]]) if (child?.type) visit(child);
  };
  visit(tree);
  return JSON.stringify(found && [bytes(found.start), bytes(found.end)]);
}

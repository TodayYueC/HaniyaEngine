// The calls around places in a module, for taking static content out of it. Gets { text, places } with
// places as [line, column], both from 1, and gives for each the calls that contain it, from the outside
// in, as [from, to, functions around it, whether it is a whole statement, whether running its arguments
// assigns something]. Offsets are UTF-8 bytes.
(argument) => {
  "use strict";
  const { text, places } = JSON.parse(argument);
  const tree = globalThis.acorn.Parser.parse(text, { ecmaVersion: "latest", sourceType: "module" });
  const lines = [0];
  for (let i = 0; i < text.length; i++) if (text[i] === "\n") lines.push(i + 1);
  const at = ([line, column]) => {
    let i = lines[line - 1];
    for (let n = 1; n < column; n++) i += text.codePointAt(i) > 0xffff ? 2 : 1;
    return i;
  };
  const ascii = !/[^\x00-\x7f]/.test(text), bytes = [0];
  if (!ascii)
    for (let i = 0; i < text.length; i++) {
      const c = text.charCodeAt(i);
      bytes.push(bytes[i] + (c < 0x80 ? 1 : c < 0x800 ? 2 : c >= 0xd800 && c < 0xe000 ? 2 : 3));
    }
  const offset = (i) => (ascii ? i : bytes[i]);
  const isFunction = (node) => node.type === "FunctionDeclaration" || node.type === "FunctionExpression" || node.type === "ArrowFunctionExpression";
  const nodes = (node) => Object.values(node).flat().filter((child) => child?.type);
  const assigns = (node) => node.type === "AssignmentExpression" || node.type === "UpdateExpression" || (!isFunction(node) && nodes(node).some(assigns));
  return JSON.stringify(places.map((place) => {
    const wanted = at(place), out = [];
    const visit = (node, inside, statement) => {
      if (wanted < node.start || wanted >= node.end) return;
      if (node.type === "CallExpression" || node.type === "NewExpression" || node.type === "TaggedTemplateExpression")
        out.push([offset(node.start), offset(node.end), inside, statement === node, assigns(node)]);
      const whole = node.type === "ExpressionStatement" ? node.expression : undefined;
      for (const child of nodes(node)) visit(child, inside + isFunction(node), whole);
    };
    for (const node of tree.body) visit(node, 0, undefined);
    return out;
  }));
}

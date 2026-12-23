// What the build needs to know about one transpiled module: its top-level statements, the names they
// declare, use and change, and the calls that run while the module loads. acorn does the parsing;
// Modules.cpp decides what follows from it. Offsets are UTF-8 bytes, columns are code points from 1.
(text) => {
  "use strict";
  const { Parser } = globalThis.acorn;
  let tree;
  try {
    tree = Parser.parse(text, { ecmaVersion: "latest", sourceType: "module", locations: true });
  } catch (error) {
    return JSON.stringify({ error: error.message, line: error.loc?.line ?? 0, column: (error.loc?.column ?? 0) + 1 });
  }

  const ascii = !/[^\x00-\x7f]/.test(text);
  const bytes = [0];
  if (!ascii)
    for (let i = 0; i < text.length; i++) {
      const c = text.charCodeAt(i);
      // The two halves of a pair count 4 together.
      bytes.push(bytes[i] + (c < 0x80 ? 1 : c < 0x800 ? 2 : c >= 0xd800 && c < 0xe000 ? 2 : 3));
    }
  const offset = (at) => (ascii ? at : bytes[at]);
  const place = (at, loc) => {
    const start = at - loc.column;
    return [loc.line, (ascii ? loc.column : [...text.slice(start, at)].length) + 1];
  };
  const range = (node) => ({ from: offset(node.start), to: offset(node.end), start: place(node.start, node.loc.start), end: place(node.end, node.loc.end) });

  const isFunction = (node) => node.type === "FunctionDeclaration" || node.type === "FunctionExpression" || node.type === "ArrowFunctionExpression";
  const isClass = (node) => node.type === "ClassDeclaration" || node.type === "ClassExpression";
  const children = function* (node) {
    for (const key in node) {
      if (key === "type" || key === "loc" || key === "start" || key === "end") continue;
      const value = node[key];
      if (Array.isArray(value)) { for (const each of value) if (each?.type) yield [key, each]; }
      else if (value?.type) yield [key, value];
    }
  };
  // The names a pattern binds.
  const bound = (pattern, out = []) => {
    if (!pattern) return out;
    if (pattern.type === "Identifier") out.push(pattern.name);
    else if (pattern.type === "ObjectPattern") for (const p of pattern.properties) bound(p.type === "RestElement" ? p.argument : p.value, out);
    else if (pattern.type === "ArrayPattern") for (const p of pattern.elements) bound(p, out);
    else if (pattern.type === "RestElement") bound(pattern.argument, out);
    else if (pattern.type === "AssignmentPattern") bound(pattern.left, out);
    return out;
  };
  // The variable at the start of a.b[c].d; none for f().x.
  const root = (node) => {
    while (node.type === "MemberExpression" || node.type === "ChainExpression") node = node.object ?? node.expression;
    return node.type === "Identifier" ? node.name : undefined;
  };

  const hoisted = (node, out = []) => {  // var in blocks belongs to the function or module around them.
    if (isFunction(node) || isClass(node)) return out;
    if (node.type === "VariableDeclaration" && node.kind === "var") for (const d of node.declarations) bound(d.id, out);
    for (const [, child] of children(node)) hoisted(child, out);
    return out;
  };
  // Names that a block, loop or switch declares for itself.
  const lexical = (node) => {
    const out = [];
    const list = node.type === "BlockStatement" || node.type === "StaticBlock" ? node.body : node.type === "SwitchStatement" ? node.cases.flatMap((c) => c.consequent)
      : node.type === "ForStatement" ? [node.init] : node.type === "ForInStatement" || node.type === "ForOfStatement" ? [node.left] : [];
    for (const s of list) {
      if (s?.type === "VariableDeclaration" && s.kind !== "var") for (const d of s.declarations) bound(d.id, out);
      if (s?.type === "FunctionDeclaration" || s?.type === "ClassDeclaration") out.push(s.id.name);
    }
    return out;
  };

  // Names of the outside used below a node, which members of them, and those whose values change there.
  const used = (node) => {
    const names = new Set(), members = new Map(), assigned = new Set();
    const see = (name, member) => {
      names.add(name);
      if (!members.has(name)) members.set(name, new Set());
      members.get(name).add(member);  // undefined: used as a whole.
    };
    const visit = (at, key, parent, own) => {
      const local = (name) => own.some((scope) => scope.has(name));
      if (at.type === "Identifier") {
        const named = parent && ((parent.type === "MemberExpression" && key === "property" && !parent.computed) ||
          ((parent.type === "Property" || parent.type === "MethodDefinition" || parent.type === "PropertyDefinition") && key === "key" && !parent.computed && !parent.shorthand) ||
          parent.type === "LabeledStatement" || parent.type === "BreakStatement" || parent.type === "ContinueStatement" || parent.type === "MetaProperty");
        if (!named && !local(at.name)) see(at.name, parent?.type === "MemberExpression" && key === "object" && !parent.computed ? parent.property.name : undefined);
        return;
      }
      let scope = [];
      if (isFunction(at)) {
        for (const p of at.params) bound(p, scope);
        hoisted(at.body, scope);
        if (at.type === "FunctionExpression" && at.id) scope.push(at.id.name);
        if (at.type !== "ArrowFunctionExpression") scope.push("arguments");
      } else if (at.type === "ClassExpression" && at.id) scope = [at.id.name];
      else if (at.type === "CatchClause") bound(at.param, scope);
      else scope = lexical(at);
      if (scope.length) own = [...own, new Set(scope)];
      const changes = at.type === "AssignmentExpression" ? at.left : at.type === "UpdateExpression" || (at.type === "UnaryExpression" && at.operator === "delete") ? at.argument
        : (at.type === "ForInStatement" || at.type === "ForOfStatement") && at.left.type !== "VariableDeclaration" ? at.left : undefined;
      if (changes) {
        const name = root(changes);
        for (const each of name ? [name] : bound(changes)) if (!own.some((s) => s.has(each))) assigned.add(each);
      }
      for (const [inner, child] of children(at)) visit(child, inner, at, own);
    };
    visit(node, undefined, undefined, []);
    return { uses: [...names], assigns: [...assigned],
             members: Object.fromEntries([...members].map(([name, all]) => [name, all.has(undefined) ? null : [...all]])) };
  };

  // Whether running the node, not the functions in it, can do anything but make a value.
  const quiet = (node) => {
    if (isFunction(node)) return true;
    if (isClass(node)) return !node.superClass && node.body.body.every((m) => m.type !== "StaticBlock" && !m.static && !m.computed);
    switch (node.type) {
      case "CallExpression": case "NewExpression": case "TaggedTemplateExpression": case "AwaitExpression": case "YieldExpression":
      case "AssignmentExpression": case "UpdateExpression": case "ImportExpression": case "MemberExpression": case "SpreadElement": return false;
      case "UnaryExpression": if (node.operator === "delete") return false;
    }
    for (const [, child] of children(node)) if (!quiet(child)) return false;
    return true;
  };
  // Functions that come straight from the text see only what the module sees.
  const plainFunctions = (node) => {
    if (isFunction(node)) return true;
    if (isClass(node)) return quiet(node);
    if (node.type === "CallExpression" || node.type === "NewExpression" || node.type === "TaggedTemplateExpression" || node.type === "AwaitExpression") return false;
    for (const [, child] of children(node)) if (!plainFunctions(child)) return false;
    return true;
  };

  const statements = [], names = {}, imports = [], exports = [], calls = [];
  // Calls that run with the statement, and the names of its own blocks.
  const running = (node, index) => {
    const inside = new Set(), found = [];
    const visit = (at) => {
      if (isFunction(at)) return;
      if (isClass(at)) {
        if (at.superClass) visit(at.superClass);
        for (const member of at.body.body) if (member.type === "StaticBlock" || (member.static && member.value && !isFunction(member.value))) visit(member.value ?? { type: "BlockStatement", body: member.body });
        return;
      }
      if (at.type === "VariableDeclaration" && at !== node && at.kind !== "var") for (const d of at.declarations) for (const name of bound(d.id)) inside.add(name);
      if (at.type === "CatchClause") for (const name of bound(at.param)) inside.add(name);
      if (at.type === "BlockStatement" || at.type === "SwitchStatement") for (const s of at.body ?? at.cases.flatMap((c) => c.consequent)) if (s.type === "FunctionDeclaration" || s.type === "ClassDeclaration") inside.add(s.id.name);
      if (at.type === "CallExpression" || at.type === "NewExpression" || at.type === "TaggedTemplateExpression") found.push(at);
      for (const [, child] of children(at)) visit(child);
    };
    visit(node);
    for (const call of found) {
      const facts = used(call);
      calls.push({ ...range(call), statement: index, uses: facts.uses, members: facts.members, local: facts.uses.some((name) => inside.has(name)) });
    }
    return found.length > 0;
  };
  for (const outer of tree.body) {
    const index = statements.length;
    const entry = { ...range(outer), kind: "other", names: [], quiet: false, calls: false };
    statements.push(entry);
    const declare = (name, facts) => {
      entry.names.push(name);
      names[name] = { statement: index, code: false, functions: false, constant: false, ...facts };
    };
    if (outer.type === "ImportDeclaration") {
      entry.kind = "import";
      entry.module = outer.source.value;
      for (const s of outer.specifiers) {
        const name = s.type === "ImportDefaultSpecifier" ? "default" : s.type === "ImportNamespaceSpecifier" ? "*" : s.imported.name ?? s.imported.value;
        imports.push({ local: s.local.name, module: outer.source.value, name, statement: index, ...range(s) });
      }
      Object.assign(entry, { uses: [], assigns: [], members: {}, quiet: false });
      continue;
    }
    if (outer.type === "ExportAllDeclaration") {
      entry.kind = "exportFrom";
      entry.module = outer.source.value;
      exports.push({ name: outer.exported ? outer.exported.name ?? outer.exported.value : "*", module: outer.source.value, from: "*", statement: index });
      Object.assign(entry, { uses: [], assigns: [], members: {} });
      continue;
    }
    if (outer.type === "ExportNamedDeclaration" && !outer.declaration) {
      entry.kind = outer.source ? "exportFrom" : "exports";
      if (outer.source) entry.module = outer.source.value;
      for (const s of outer.specifiers) {
        const name = s.exported.name ?? s.exported.value, local = s.local.name ?? s.local.value;
        exports.push(outer.source ? { name, module: outer.source.value, from: local, statement: index } : { name, local, statement: index, ...range(s) });
      }
      Object.assign(entry, { uses: [], assigns: [], members: {}, quiet: true });
      continue;
    }
    const exported = outer.type === "ExportNamedDeclaration" || outer.type === "ExportDefaultDeclaration";
    const node = exported ? outer.declaration : outer;
    entry.exported = exported;
    if (outer.type === "ExportDefaultDeclaration") {
      const name = node.id?.name ?? "*default*";
      entry.kind = "default";
      declare(name, { code: isFunction(node) || (isClass(node) && quiet(node)) });
      exports.push({ name: "default", local: name, statement: index });
      entry.quiet = quiet(node);
    } else if (node.type === "FunctionDeclaration" || node.type === "ClassDeclaration") {
      entry.kind = node.type === "FunctionDeclaration" ? "function" : "class";
      entry.quiet = quiet(node);
      declare(node.id.name, { code: entry.quiet });
      if (exported) exports.push({ name: node.id.name, local: node.id.name, statement: index });
    } else if (node.type === "VariableDeclaration") {
      entry.kind = "variables";
      entry.keyword = node.kind;
      entry.quiet = node.declarations.every((d) => d.id.type === "Identifier" && (!d.init || quiet(d.init)));
      for (const d of node.declarations)
        for (const name of bound(d.id)) {
          const simple = d.id.type === "Identifier" && d.init;
          declare(name, { constant: node.kind === "const", code: Boolean(simple && (isFunction(d.init) || (isClass(d.init) && quiet(d.init)))),
                          functions: Boolean(simple && plainFunctions(d.init)) });
          if (exported) exports.push({ name, local: name, statement: index });
        }
    } else {
      for (const name of hoisted(node)) if (!names[name]) declare(name, {});
      entry.quiet = node.type === "EmptyStatement" || (node.type === "ExpressionStatement" && Boolean(node.directive));
    }
    Object.assign(entry, used(node));
    entry.calls = running(node, index);
  }
  return JSON.stringify({ statements, names, imports, exports, calls });
}

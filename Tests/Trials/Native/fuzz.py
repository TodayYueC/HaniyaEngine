"""Writes random scripts for compare.py: many small functions of numbers, objects, arrays, strings, classes, patterns,
   loops and exceptions, each called with values of many kinds.   fuzz.py folder first-seed count"""
import pathlib, random, sys

BIN = ["+", "-", "*", "/", "%", "&", "|", "^", "<<", ">>", ">>>", "+", "-", "*"]
CMP = ["<", "<=", ">", ">=", "===", "!==", "==", "!="]
MATH1 = ["floor", "ceil", "round", "abs", "sqrt", "trunc", "sign", "sin", "cos", "fround", "clz32", "log2", "cbrt"]
MATH2 = ["min", "max", "imul", "atan2", "pow"]
VALUES = ["0", "-0", "1", "-1", "2", "7", "0.5", "-2.25", "2147483647", "-2147483648", "4294967295", "1e21", "NaN", "Infinity", "-Infinity",
          "'5'", "'ab'", "''", "true", "false", "null", "undefined", "[]", "[3,1,2]", "[1.5,,3]", "{a:1,b:2}", "{a:'x',b:[1]}", "{get a(){return 4},b:1}",
          "{valueOf(){return 3}}", "10n", "new Float32Array([1,2.5,3])", "new Uint8Array([250,251,9])", "new Int32Array(3)", "(x)=>x+1", "Symbol.iterator"]


class Fn:
    def __init__(self, r, others):
        self.r, self.others, self.depth, self.vars, self.loops, self.n = r, others, 0, ["p", "q", "o"], 0, 0

    def expr(self, d=0):
        r = self.r
        k = r.random()
        if d > 3 or k < 0.22: return r.choice(self.vars)
        if k < 0.32: return r.choice(["0", "1", "2", "3", "-1", "0.5", "7", "255", "1e9", "-0", "'s'", "true", "null", "undefined", "2147483647"])
        if k < 0.55: return f"({self.expr(d+1)} {r.choice(BIN)} {self.expr(d+1)})"
        if k < 0.62: return f"({self.expr(d+1)} {r.choice(CMP)} {self.expr(d+1)})"
        if k < 0.66: return f"({self.expr(d+1)} ? {self.expr(d+1)} : {self.expr(d+1)})"
        if k < 0.69: return f"({self.expr(d+1)} {r.choice(['&&','||','??'])} {self.expr(d+1)})"
        if k < 0.73: return f"{r.choice(['-','+','~','!','typeof ', 'void '])}({self.expr(d+1)})"
        if k < 0.78: return f"Math.{r.choice(MATH1)}({self.expr(d+1)})"
        if k < 0.81: return f"Math.{r.choice(MATH2)}({self.expr(d+1)}, {self.expr(d+1)})"
        if k < 0.86: return f"{r.choice(self.vars)}{r.choice(['?.', '.'])}{r.choice(['a','b','length','c'])}"
        if k < 0.89: return f"{r.choice(self.vars)}?.[{self.expr(d+1)}]"
        if k < 0.91: return f"[{self.expr(d+1)}, {self.expr(d+1)}]"
        if k < 0.93: return f"{{a: {self.expr(d+1)}, b: {self.expr(d+1)}}}".join("()")
        if k < 0.95: return f"((x) => {self.sub('x', d)})({self.expr(d+1)})"
        if k < 0.96: return f"[...{r.choice(['p','q','o'])}]"
        if k < 0.965: return f"`${{{self.expr(d+1)}}}-`"
        if k < 0.985: return self.rare(d)
        if self.others: return f"{r.choice(self.others)}({self.expr(d+1)}, {self.expr(d+1)}, {self.expr(d+1)})"
        return r.choice(self.vars)

    # What programs use now and then.
    def rare(self, d):
        r, v, e = self.r, self.r.choice(self.vars), lambda: self.expr(d + 1)
        return r.choice([
            lambda: f"({e()}, {e()})", lambda: f"({r.choice(['a', 'b', '0', '2']).__repr__()} in Object({v}))", lambda: f"(Object({v}) instanceof {r.choice(['Array', 'Function', 'Point', 'Object'])})",
            lambda: f"Math.max(...[{e()}, {e()}].map(Number))", lambda: f"new Point({e()}, {e()}).sum({e()})", lambda: f"new Point({e()}, ...[{e()}, {e()}]).twice", lambda: f"Point.of({e()})?.sum?.({e()})",
            lambda: f"{v}?.map?.((x, i) => {self.sub('x', d)})", lambda: f"{v}?.a?.b?.[{e()}]", lambda: f"{{ ...{v}, a: {e()}, [{r.choice(['1', chr(39) + 'k' + chr(39)])}]: {e()} }}".join("()"),
            lambda: f"tag`x${{{e()}}}y${{{e()}}}`", lambda: f"((x = {e()}, ...more) => [{self.sub('x', d)}, more.length])({r.choice(['', 'undefined', e(), e() + ', ' + e()])})",
            lambda: f"(({{ a: x = {e()}, ...more }}) => [{self.sub('x', d)}, more])(Object({v}))", lambda: f"[...count({r.randint(0, 5)})]", lambda: f"(function () {{ return arguments.length + {e()}; }})({e()}, {e()})",
            lambda: f"({v}?.[{e()}] ?? {e()})", lambda: f"delete ({{ a: {e()} }}).a", lambda: f"(o.a ??= {e()})", lambda: f"(o.b ||= {e()})", lambda: f"(o.{r.choice('abc')} {r.choice(['+=', '-=', '*=', '&='])} {e()})", lambda: f"o.{r.choice('abc')}{r.choice(['++', '--'])}"])()

    # A pattern, and the names it makes.
    def pattern(self, d=0):
        r, names, parts = self.r, [], []
        def target():
            if d < 2 and r.random() < 0.2:
                text, more = self.pattern(d + 1)
                names.extend(more)
                return text + (f" = {r.choice(['[1, 2]', '{ a: 1 }', '[]', '[[3], { b: 4 }]'])}" if r.random() < 0.8 else "")
            self.n += 1
            names.append(f"v{self.n}")
            return names[-1] + (f" = {self.expr(3)}" if r.random() < 0.4 else "")
        if r.random() < 0.5:
            parts = [target() if r.random() < 0.9 else "" for _ in range(r.randint(1, 3))]
            if r.random() < 0.25:
                self.n += 1
                names.append(f"v{self.n}")
                parts.append(f"...{names[-1]}")
            return "[" + ", ".join(parts) + "]", names
        return "{ " + ", ".join(f"{key}: {target()}" for key in r.sample(["a", "b", "c", "length", "0", "['a' + 1]"], r.randint(1, 3))) + " }", names

    def source(self):
        r = self.r
        v = r.choice(self.vars)
        return r.choice([v, f"{v} ?? [1, 0]", f"{v}?.[{self.expr(2)}] ?? {{ a: [1, 2], b: 3 }}", f"[{self.expr(1)}, {self.expr(1)}]", f"({self.expr(1)} ? {v} : [{self.expr(2)}])", f"({{ a: {self.expr(1)}, b: {self.expr(1)} }})",
                         f"({v} || [[1, 2], {{ a: 5 }}])", f"new Point({self.expr(2)}, 2)", "count(3)"])

    def sub(self, name, d):
        self.vars.append(name)
        e = self.expr(d + 1)
        self.vars.remove(name)
        return e

    def body(self, d):
        kept = list(self.vars)
        out = "".join(self.stat(d) for _ in range(self.r.randint(1, 4)))
        self.vars = kept
        return "{ " + out + "}"

    def stat(self, d=0):
        r = self.r
        k = r.random()
        assignable = [v for v in self.vars if not v.startswith("c")]
        if k < 0.25 or d > 3:
            self.n += 1
            name = f"{r.choice('vvvc')}{self.n}"
            e = self.expr()
            self.vars.append(name)
            return f"{'const' if name[0] == 'c' else 'let'} {name} = {e}; "
        if k < 0.30:
            pattern, names = self.pattern()
            text = f"let {pattern} = {self.source()}; "
            if names and r.random() < 0.25:  # Into variables that there are.
                text = f"let {', '.join(names)}; (" + f"{pattern} = {self.source()}); "
            self.vars += names
            return text
        if k < 0.42: return f"{r.choice(assignable)} {r.choice(['=','=','+=','-=','*=','|=','^=', '>>>=', '??='])} {self.expr()}; "
        if k < 0.47: return f"{r.choice(assignable)}{r.choice(['++','--'])}; "
        if k < 0.53: return f"o.{r.choice('abc')} = {self.expr()}; "
        if k < 0.57: return f"if (Array.isArray({(v := r.choice(self.vars))})) {{ {r.choice([f'{v}.push({self.expr()})', f'{v}[{r.randint(0, 4)}] = {self.expr()}'])}; }} "
        if k < 0.70: return f"if ({self.expr()}) {self.body(d+1)}" + (f" else {self.body(d+1)} " if r.random() < 0.4 else " ")
        if k < 0.72:
            kept = list(self.vars)
            cases = "".join(f"{r.choice(['case 1: ', 'case 2: case 3: ', 'case ' + chr(34) + 's' + chr(34) + ': ', 'case ' + self.expr(3) + ': ', 'default: '] if n == 1 else ['case 1: ', 'case 0.5: ', 'case ' + self.expr(3) + ': '])}{self.body(d + 1)} {r.choice(['', 'break; '])}" for n in range(3))
            self.vars = kept
            return f"switch ({self.expr(1)}) {{ {cases}}} "
        if k < 0.74:
            self.n += 2
            pattern, names = self.pattern()
            turns, outer = f"t{self.n}", f"l{self.n}"
            self.vars += names
            inner = self.body(d + 1)
            self.loops += 1
            leave = f"if ({self.expr()}) {r.choice(['continue', 'break'])} {outer}; "
            self.loops -= 1
            for n in names: self.vars.remove(n)
            return (f"{outer}: for (const {pattern} of [[{self.expr(2)}, [1, 2]], {{ a: {self.expr(2)} }}, {self.source()}]) {{ let {turns} = 0; "
                    f"do {{ {inner[1:-1]}{leave}}} while ({turns}++ < 2 && {self.expr(1)}); }} ")
        if k < 0.80:
            self.n += 1
            i = f"c{self.n}"
            self.vars.append(i)
            self.loops += 1
            b = self.body(d + 1)
            self.loops -= 1
            self.vars.remove(i)
            head = r.choice([f"for (let {i} = 0; {i} < {r.randint(1, 6)}; {i}++)", f"for (const {i} of {r.choice(['[1,2,3]', '[p,q,1.5]', '[[1],[2]]', 'new Set([4,5])', '[p,q].values()'])})",
                             f"for (let {i} = {r.randint(2,5)}; {i} > 0; {i} -= 0.75)", f"for (const {i} in {{a:1,b:2}})"])
            return f"{head} {b} "
        if k < 0.84 and self.loops: return f"if ({self.expr()}) {r.choice(['break', 'continue'])}; "
        if k < 0.88: return f"log({self.expr()}); "
        if k < 0.94:
            b = self.body(d + 1)
            self.n += 1
            caught = f"c{self.n}"
            self.vars.append(caught)
            c = self.body(d + 1)
            self.vars.pop()
            return f"try {b} catch ({caught}) {{ log({caught}); " + c[1:] + (f" finally {self.body(d+1)} " if r.random() < 0.4 else " ")
        if k < 0.96: return f"throw {self.expr()}; " if d and r.random() < 0.4 else f"if ({self.expr()}) throw {self.expr()}; "
        if k < 0.98:
            self.n += 1
            v = r.choice(assignable)
            return f"const c{self.n} = () => {{ {v} = {self.expr()}; return {v}; }}; log(c{self.n}()); "
        return f"return {self.expr()}; " if d else f"log({self.expr()}); "


HEAD = """let budget = 0;
const show = (v, d = 0) => { try { return typeof v === "number" ? (Object.is(v, -0) ? "-0" : String(v)) : typeof v === "bigint" ? v + "n" : typeof v === "string" ? JSON.stringify(v.length > 200 ? v.length + v.slice(0, 200) : v)
  : typeof v === "function" ? "f" : typeof v === "symbol" ? "symbol" : v === null || typeof v !== "object" ? String(v) : v instanceof RangeError && v.message.includes("stack") ? "too deep" : v instanceof Error ? v.name + ":" + v.message + (v.stack ?? "").split("\\n").slice(0, 3).join("|")
  : d > 3 ? "..." : Array.isArray(v) || ArrayBuffer.isView(v) ? "[" + Array.from(v).slice(0, 20).map((x) => show(x, d + 1)).join() + "]" : "{" + Object.keys(v).map((k) => k + ":" + show(v[k], d + 1)).join() + "}"; } catch (e) { return "?" + e; } };
let lines = 0;
class Base { constructor(x) { this.a = x; } get twice() { return this.a * 2; } sum(more) { return this.a + more; } }
class Point extends Base { #y; static made = 0; constructor(x = 1, y = x) { super(x); this.#y = y; Point.made = (Point.made + 1) % 5; } sum(more) { return super.sum(this.#y) + more; } get b() { return this.#y; } set b(v) { this.#y = v; } static of(x) { return x ? new Point(x) : undefined; } }
function* count(n) { for (let i = 0; i < n; i++) yield i; }
const tag = (texts, ...values) => texts.join("|") + values.length;
const log = (v) => { if (++lines < 60) print(" ", show(v)); };
"""


def script(seed):
    r = random.Random(seed)
    out, names = [HEAD], []
    for i in range(40):
        f = Fn(r, names[-6:])
        text = "".join(f.stat() for _ in range(r.randint(2, 7)))
        name = f"f{i}"
        out.append(f"function {name}(p, q, o) {{ {text}return {f.expr()}; }}")
        names.append(name)
    sets = [f"() => [{r.choice(VALUES)}, {r.choice(VALUES)}, {r.choice(VALUES)}]" for _ in range(24)] + ["() => [1, 2, {a:1,b:2}]", "() => [0.5, 3, {a:1,b:2}]", "() => [3, 4.5, [1,2]]"]
    out.append("const sets = [" + ", ".join(sets) + "];")
    out.append("for (const f of [" + ", ".join(names) + "]) for (let i = 0; i < sets.length; i++) { lines = 0; let v; try { v = show(f(...sets[i]())); } catch (e) { v = \"!\" + show(e); } print(f.name, i, v); }")
    return "\n".join(out) + "\n"


folder = pathlib.Path(sys.argv[1])
folder.mkdir(parents=True, exist_ok=True)
for seed in range(int(sys.argv[2]), int(sys.argv[2]) + int(sys.argv[3])):
    (folder / f"fuzz{seed}.js").write_text(script(seed), encoding="utf8")

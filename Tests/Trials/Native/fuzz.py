"""Writes random scripts for compare.py: many small functions of numbers, objects, arrays, strings, loops and
   exceptions, each called with values of many kinds.   fuzz.py folder first-seed count"""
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
        if k < 0.97: return f"`${{{self.expr(d+1)}}}-`"
        if self.others: return f"{r.choice(self.others)}({self.expr(d+1)}, {self.expr(d+1)}, {self.expr(d+1)})"
        return r.choice(self.vars)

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
        if k < 0.42: return f"{r.choice(assignable)} {r.choice(['=','=','+=','-=','*=','|=','^=', '>>>=', '??='])} {self.expr()}; "
        if k < 0.47: return f"{r.choice(assignable)}{r.choice(['++','--'])}; "
        if k < 0.53: return f"o.{r.choice('abc')} = {self.expr()}; "
        if k < 0.57: return f"if (Array.isArray({(v := r.choice(self.vars))})) {{ {r.choice([f'{v}.push({self.expr()})', f'{v}[{r.randint(0, 4)}] = {self.expr()}'])}; }} "
        if k < 0.70: return f"if ({self.expr()}) {self.body(d+1)}" + (f" else {self.body(d+1)} " if r.random() < 0.4 else " ")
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

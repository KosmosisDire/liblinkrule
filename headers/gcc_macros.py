"""The value of __cplusplus and the __cpp_... macros that GCC defines without further flags, worked out from its c-cppbuiltin: python -I headers/gcc_macros.py <dir with g5 ... g16>.
Prints the rows of headers/gcc_macros.hpp. gN/cppbuiltin.txt is gcc/c-family/c-cppbuiltin.cc (.c before 12) of the branch releases/gcc-N, only read here, and init.txt
beside it libcpp/init.cc (.c before 12).
What the flags are without being asked is in `names` below, from c-opts.cc beside it."""
import collections, pathlib, re, sys
STDS = (11, 14, 17, 20, 23, 26)
def tokens(text):
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    text = re.sub(r"^\s*#.*$", " ", text, flags=re.M)
    return re.findall(r'"(?:[^"\\]|\\.)*"|\w+|&&|\|\||[<>=!]=|[^\s\w]', text)
class Block:
    def __init__(self, text, version, std):
        self.t, self.i, self.version, self.std, self.out = tokens(text), 0, version, std, {}
        d = lambda n: {"cxx98": 3, "cxx0x": 11, "cxx11": 11, "cxx1y": 14, "cxx14": 14, "cxx1z": 17, "cxx17": 17, "cxx2a": 20, "cxx20": 20, "cxx23": 23, "cxx26": 26}[n]
        self.names = {n: d(n) for n in ("cxx98", "cxx0x", "cxx11", "cxx1y", "cxx14", "cxx1z", "cxx17", "cxx2a", "cxx20", "cxx23", "cxx26")}
        self.names.update(cxx_dialect=std, pedantic=0, warn_vla=-1, warn_deprecated=1, flag_rtti=1, flag_exceptions=1, flag_weak=1, SUPPORTS_ONE_ONLY=1, flag_threadsafe_statics=1,
            flag_concepts=version >= 10 and std >= 20, flag_concepts_ts=0, flag_contracts=version >= 16 and std >= 26, flag_modules=0, flag_coroutines=version >= 11 and std >= 20, flag_tm=0,
            flag_sized_deallocation=std >= 14, aligned_new_threshold=std >= 17, flag_new_ttp=std >= 17, flag_char8_t=std >= 20, flag_new_inheriting_ctors=version >= 7,
            flag_range_for_ext_temps=std >= 23, flag_reflection=0, flag_implicit_constexpr=0, thread_model=0, flag_immediate_escalation=1)
    def condition(self):
        assert self.t[self.i] == "("; depth, start = 0, self.i
        while True:
            depth += {"(": 1, ")": -1}.get(self.t[self.i], 0); self.i += 1
            if not depth: break
        words = " ".join(self.t[start:self.i])
        if "strcmp" in words: return False
        words = re.sub(r"cpp_get_options \( parse_in \) -> extended_numbers|cpp_get_options \( parse_in \) - > extended_numbers", "1", words).replace("c_dialect_cxx ( )", "1")
        m = re.fullmatch(r"(.*)\( pedantic \? (.*?) : (.*?) \)(.*)", words)
        if m: words = f"{m[1]}({m[3]}){m[4]}"
        words = re.sub(r"!(?!=)", " not ", words.replace("&&", " and ").replace("||", " or "))
        try: return bool(eval(words, {"__builtins__": {}}, self.names))
        except NameError as e: raise SystemExit(f"GCC {self.version}: {e} in {words}")
    def statement(self, on):
        w = self.t[self.i]
        if w == "{":
            self.i += 1
            while self.t[self.i] != "}": self.statement(on)
            self.i += 1
        elif w == "if":
            self.i += 1; here = self.condition(); self.statement(on and here)
            if self.i < len(self.t) and self.t[self.i] == "else": self.i += 1; self.statement(on and not here)
        else:
            start = self.i
            while self.t[self.i] != ";": self.i += 1
            text = self.t[start:self.i]; self.i += 1
            if on and text[0].startswith("cpp_define") and text[0] != "cpp_define_formatted":
                name, _, value = text[text.index(",") + 1].strip('"').partition("=")
                if name.startswith("__cpp_"): self.out[name] = value.rstrip("L")
base, table = pathlib.Path(sys.argv[1]), collections.defaultdict(dict)
for version in range(5, 17):
    text = (base / f"g{version}" / "cppbuiltin.txt").read_text(encoding="utf-8", errors="replace")
    at = text.rindex("if (flag_weak", 0, text.index("__cpp_rtti")); end = text.index("__cpp_threadsafe_static_init", at)
    end = min(e for e in (text.find("#ifndef THREAD_MODEL_SPEC", end), text.find("/* Note that we define this", end), text.find("if (flag_abi_version", end)) if e > 0)
    part = "{" + text[at:end]
    part += "}" * (len(re.findall(r"[{]", re.sub(r'"[^"]*"|/\*.*?\*/', "", part, flags=re.S))) - len(re.findall(r"[}]", re.sub(r'"[^"]*"|/\*.*?\*/', "", part, flags=re.S))))
    for std in STDS:
        b = Block(part, version, std); b.statement(True)
        b.out["__cpp_exceptions"] = "199711"
        for name, value in b.out.items(): table[name][version, std] = value
    # if (... == CLK_CXX23 || ...) _cpp_define_builtin (pfile, "__cplusplus 202100L");
    before = 0
    text = (base / f"g{version}" / "init.txt").read_text(encoding="utf-8", errors="replace")
    for m in re.finditer(r'"__cplusplus (\d+)L"', text):
        for name in re.findall(r"CLK_CXX(\w+)", text[max(before, m.start() - 400):m.start()]):
            std = {"1Z": 17, "2A": 20, "2B": 23, "2C": 26}.get(name) or int(name)
            if std != 98: table["__cplusplus"][version, std] = m[1]
        before = m.end()
rows = []
for name in sorted(table):  # the last row that fits counts: from this version and this standard on
    grid = table[name]; own = []
    said = lambda v, s: next((x for a, b, x in reversed(own) if a <= v and b <= s), None)
    for version in range(5, 17):
        for std in STDS:
            want = grid.get((version, std))
            if said(version, std) != want: own.append((version, std, want))
    bad = [(v, s) for v in range(5, 17) for s in STDS if said(v, s) != grid.get((v, s))]
    if bad: print("NOT EXACT", name, bad, own, file=sys.stderr)
    rows += [(re.sub('^__cpp_', '', name), *o) for o in own]
for r in rows: print(f'    {{"{r[0]}", {r[1]}, {r[2]}, {r[3] or 0}}},')
print(len(rows), "rows,", len(table), "names", file=sys.stderr)

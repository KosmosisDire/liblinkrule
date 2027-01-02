"""c_names.py [BUILD]: whether the C interface leaves out anything of the public C++ headers without a reason. Every field has to be read by the
view() of its struct in src/c_api.cpp or headers/c_api.cpp, and where the host gives the struct, to be set by the function that takes it; every
enumerator to be compared there, and every function to be asked. The compiler sees to it that what those two name is in linkrule.h, too.
Then mistakes are planted, which it has to notice. With a folder in which linkrule-c was built as a shared library: whether that gives out the
functions of linkrule.h and nothing else.

And whether a model in a file (src/saved_model.cpp) still is what its version says: what is listed in src/fields.hpp, and the enumerators that
stand in it as numbers."""
import hashlib, pathlib, re, struct, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
HEADERS = ["target", "model", "abi", "evidence", "declarations", "headers", "wrappers"]
SOURCES = ["src/c_api.cpp", "src/c_api.hpp", "headers/c_api.cpp"]

# What C does not have, and why. A struct or enumeration alone stands for all that is in it. Nothing here may be missing in C++.
LEFT_OUT = {
    "AbiFacts change with every release; lr_char_is_signed() is the one that a host needs":
        "AbiFacts facts_for CxxAbi FloatFormat CallRules ConstUnion AbstractRule InheritedPure SpannedBases BitFields ConstClass EmptyBases "
        "BaseInField DeducedResults AutoArgs HomogeneousAlign ConstructionBase ArrayCookies",
    "only the rules of the library read it, and the reader fills it in":
        "TemplateArg::deduced_type TemplateArg::unlike_param TemplateArg::tag TemplateArg::abi_tags Scope::abi_tags Function::pattern "
        "Function::deduced_result Function::abi_tags Function::link_name Variable::no_thread_wrapper Variable::abi_tags Variable::link_name "
        "Field::align Field::no_unique_address Field::has_initializer Special CopyFunction OtherCtors MemberPointersNeeded Vtordisps EarlierName "
        "Record::abi_tags Record::earlier_names Record::friends Record::has_other_ctors Record::other_ctors Record::has_explicit_ctor "
        "Record::copy_ctor_explicit Record::move_ctor_explicit Record::more_copy_ctors Record::more_assigns Record::has_qualified_assign "
        "Record::packed Record::pack Record::align Record::empty_bases Record::vtordisps Record::member_pointers_needed Record::trivial_abi "
        "Record::copies_defined_early Enum::abi_tags",
    "lr_record_traits_of() says what becomes of it":
        "Record::default_ctor Record::copy_ctor Record::move_ctor Record::copy_assign Record::move_assign Record::dtor Record::default_ctor_access "
        "Record::copy_ctor_access Record::move_ctor_access Record::copy_assign_access Record::move_assign_access Record::dtor_access",
    "describing declarations by hand, which waits for a host without headers":
        "Context::unsized_array Context::complex Context::atomic Context::vector Context::template_param Context::pack_expansion Context::new_record "
        "Context::new_enum Context::new_function Context::new_variable Context::new_scope Context::scope_of Context::find_record",
    "the session keeps it": "VirtualTables::owned Allocation::owned TypeInfo::owned",
    "lr_how_seen()": "Abi::seen",
    "the host gave the target, and the facts are left out above": "Abi::target Abi::facts",
    "a number that C says with 0, or need not know": "QualNone kQuestions",
}


# What the host gives, and the function that has to set each field of it. Most of them go the other way, too.
GIVEN = {"Target": "lr_open", "Flags": "lr_open", "HeaderRequest": "lr_read_headers", "ResultLayout": "given_result", "SpecialSymbol": "given_symbol",
         "FunctionType": "lr_function_type_of", "WrapperItem": "lr_write_wrappers", "QualType": "given_type"}
# Structs without a view() of their own: the struct whose view() shows them, and the field there.
INSIDE = {"Declaration::Model": ("Declaration", "model"), "LlvmType": ("LlvmValue", "type"), "Flags": ("Confirmed", "flags")}


def without_comments(text):
    return re.sub(r'//[^\n]*|/\*.*?\*/|("(?:\\.|[^"\\])*")', lambda m: m.group(1) or "", text, flags=re.S)


def block(text, at):
    """What is between the { at `at` and its }."""
    depth = 0
    for i in range(at, len(text)):
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        if not depth:
            return text[at + 1:i]
    raise SystemExit("braces that do not match")


def read(text, inside=""):
    """(kind, name) of everything that is declared in the text: `field Struct::name`, `value Enum::Name`, `function name`."""
    found, i = [], 0
    while m := re.compile(r"\s*(?:#[^\n]*|public:|private:|;|\})").match(text, i):
        i = m.end()
    while i < len(text):
        end = re.compile(r"[;{]").search(text, i)
        if not end:
            break
        head, i = text[i:end.end()].strip(), end.end()
        head = re.sub(r"^(?:\s*(?:#[^\n]*\n|public:|private:|\}))*\s*", "", head)
        if end.group() == "{":
            body = block(text, end.start())
            i = end.start() + len(body) + 2
            if m := re.match(r"namespace\b|extern\b", head):
                found += read(body, inside)
            elif m := re.match(r"(?:struct|class) (\w+)[^(]*\{$", head):
                if head.startswith("struct"):
                    found += read(body, f"{inside}{m[1]}::")
                elif m[1] == "Context":  # the one class that a host uses itself
                    found += [("function", f"Context::{n}") for n in re.findall(r"(\w+)\([^()]*\)(?: const)?;", body.split("private:")[0]) if n != "Context"]
                behind = text[i:text.index(";", i)].strip()
                if behind:
                    found.append(("field", inside + behind))
                i = text.index(";", i) + 1
            elif m := re.match(r"enum (class )?(\w*)[^{]*\{$", head):
                scope = inside + (m[2] + "::" if m[1] else "")
                found += [("value", scope + v.split("=")[0].strip()) for v in re.sub(r"\([^()]*\)|<[^<>]*>", "", body).split(",") if v.strip()]
                behind = text[i:text.index(";", i)].split("=")[0].strip()
                if behind:
                    found.append(("field", inside + behind))
                i = text.index(";", i) + 1
            elif "(" not in head and inside:  # a field with { } behind it
                found.append(("field", inside + re.search(r"(\w+)(?:\[\w+\])?\s*=?\s*\{$", head)[1]))
                i = text.index(";", i) + 1
            continue  # a function with its body asks others
        head = head[:-1]
        if not head or re.match(r"(struct|class|enum|typedef|using|template|static|friend)\b", head):
            continue
        plain = re.sub(r"<[^<>]*(?:<[^<>]*>)?[^<>]*>", "", head)
        call = plain.split("=")[0]
        if "(" in call:
            if not inside:
                found.append(("function", re.search(r"(\w+)\s*\(", call)[1]))
        elif inside:
            for part in re.sub(r"\([^()]*\)", "", plain).split(","):
                found.append(("field", inside + re.search(r"(\w+)(?:\[\w+\])?\s*$", part.split("=")[0])[1]))
    return found


def missing(declared, sources):
    compared = set(re.findall(r"SAME\(\w+, ([\w:]+)\)", sources))
    views = {m[1]: (m[2], block(sources, m.end() - 1))
             for m in re.finditer(r"lr_\w+ (?:view\(Kept&(?: \w+)?, const (?=\w)(?:Result<)?|id\()([\w:]+)>?&? (\w+)\) \{", sources)}
    for of, (outer, field) in INSIDE.items():
        views[of] = (rf"{views[outer][0]}[.]{field}", views[outer][1])
    takes = {}
    for of, function in GIVEN.items():
        m = re.search(rf"^[\w*<>:& ]*\b{function}\([^;{{]*\) \{{", sources, re.M)
        takes[of] = block(sources, m.end() - 1) if m else ""
    lost = []
    for kind, name in declared:
        of, _, last = name.rpartition("::")
        if kind == "value":
            there = name in compared
        elif kind == "function":
            there = re.search(rf"\b{'context[.]' if of else ''}{last}\(", sources)
        else:
            there = of in views or of in takes
            if of in views:
                shown, body = views[of]
                there = re.search(rf"\b{shown}(?:\.|->){last}\b", body)
            if of in takes and there:  # assigned, one after the other, or by the constructor
                there = re.search(rf"[.]{last}(?:[.]\w+)* = |[.]{last}[.]push_back\(|\b{of}(?: \w+)?\([^;]*[.]{last}\b", takes[of])
        if not there:
            lost.append((kind, name))
    return lost


def found_out(declared, sources):
    """What to say of it, one line each."""
    left_out = {n: why for why, names in LEFT_OUT.items() for n in names.split()}
    lines = [f"the C interface lacks the {k} {n}" for k, n in missing(declared, sources) if n not in left_out and n.split("::")[0] not in left_out]
    return lines + [f"{n} is left out with a reason, and the headers do not have it" for n in left_out if not any(d == n or d.startswith(n + "::") for _, d in declared)]


PLANTED = [  # in the text of the sources: what is taken away, and what has to be missed
    ("    v.vbptr_offset = l.vbptr_offset;\n", "field RecordLayout::vbptr_offset"),
    ("SAME(LR_OP_COMMA, Operator::Comma);", "value Operator::Comma"),
    ("type_info_of(s->session", "function type_info_of"),
    ("s->context.member_pointer(", "function Context::member_pointer"),
    ("r.clang_headers = from.clang_headers;", "field HeaderRequest::clang_headers"),
    ("    r.align = v.align;\n", "field ResultLayout::align"),
    ("        r.flags = given_texts(from.flags, from.flag_count);\n", "field HeaderRequest::flags"),
    ("    v.function = id(w->function);\n", "field Wrapper::function"),
]


# In the headers, in fields.hpp: what makes another format.
FORMAT_PLANTED = [(0, "Thiscall, Vectorcall", "Vectorcall, Thiscall"), (1, "(is_virtual)(is_pure)", "(is_pure)(is_virtual)"), (1, "(record)(is_virtual)(access))", "(record)(is_virtual))")]


def wrong_format(structs, fields, source):
    """What to say if the fields or enumerators in a model are others than when kFormat got its number. `structs`: the headers that have them."""
    lists = re.findall(r"^LINKRULE_FIELDS\((.*?)\)$", fields, re.M | re.S)
    values = [name for kind, name in read(structs) if kind == "value"]
    digits = hashlib.sha256(" ".join("".join(lists).split() + values).encode()).hexdigest()[:16]
    number = re.search(r"^const unsigned kFormat = (\d+); // (\w+)$", source, re.M)
    if not (lists and values and number):
        return ["the format of a model was not found"]
    return [] if number[2] == digits else [f"a model has other fields or enumerators than format {number[1]}: kFormat in src/saved_model.cpp needs the next number, if that one was "
                                           f"ever in a release or on main, and behind it {digits}"]


def dll_exports(data):
    """The names that a DLL gives out: the export directory of the file."""
    pe = struct.unpack_from("<I", data, 60)[0]
    sections, optional = struct.unpack_from("<H", data, pe + 6)[0], struct.unpack_from("<H", data, pe + 20)[0]
    table = [struct.unpack_from("<III", data, pe + 24 + optional + 40 * i + 12) for i in range(sections)]  # address, size in the file, place in the file

    def place(address):
        return next(address - at + where for at, size, where in table if at <= address < at + size)
    directory = struct.unpack_from("<I", data, pe + 24 + 112)[0]  # of a PE32+
    if not directory:
        return set()
    count, _, names = struct.unpack_from("<III", data, place(directory) + 24)
    starts = [place(a) for a in struct.unpack_from(f"<{count}I", data, place(names))]
    return {data[s:data.index(b"\0", s)].decode() for s in starts}


def given_out(build):
    """The names that the one shared library linkrule-c in this folder gives out."""
    found = [f for f in pathlib.Path(build).rglob("*linkrule-c.*") if f.suffix in (".so", ".dylib", ".dll")]
    if len(found) != 1:
        raise SystemExit(f"{len(found)} shared libraries linkrule-c in {build}")
    if found[0].suffix == ".dll":
        return dll_exports(found[0].read_bytes())
    mac = found[0].suffix == ".dylib"
    said = subprocess.run(["nm", *(["-gU"] if mac else ["-D", "--defined-only"]), str(found[0])], stdout=subprocess.PIPE, check=True, text=True).stdout
    return {line.split()[-1][mac:] for line in said.splitlines()}


def wrong_exports(names):
    """Compared with linkrule.h, one line each."""
    header = without_comments((ROOT / "include/linkrule/linkrule.h").read_text(encoding="utf-8"))
    declared = set(re.findall(r"^LR_API [^;(]*?(\w+)\(", header, re.M))
    return ([f"the library does not give out {n}" for n in sorted(declared - names)] + [f"the library gives out {n}, which is not in linkrule.h" for n in sorted(names - declared)]
            + ["no function found in linkrule.h"] * (not declared))


def main():
    declared = []
    for h in HEADERS:
        these = read(without_comments((ROOT / f"include/linkrule/{h}.hpp").read_text(encoding="utf-8")))
        if not these:
            raise SystemExit(f"nothing found in {h}.hpp")
        declared += these
    sources = "".join(without_comments((ROOT / s).read_text(encoding="utf-8")) for s in SOURCES)
    lines = found_out(declared, sources)
    for taken, wanted in PLANTED:
        if sources.count(taken) != 1:
            lines.append(f"the planted mistake has no place any more: {taken.strip()}")
        elif f"the C interface lacks the {wanted}" not in found_out(declared, sources.replace(taken, "")):
            lines.append(f"not noticed: without `{taken.strip()}`")
    if "the C interface lacks the field Headers::planted" not in found_out(declared + read("struct Headers { int a = 0, planted; };"), sources):
        lines.append("not noticed: a new field of a struct")
    parts = ["".join(without_comments((ROOT / f"include/linkrule/{h}.hpp").read_text(encoding="utf-8")) for h in ("target", "model", "declarations", "result")),
             *((ROOT / "src" / f).read_text(encoding="utf-8") for f in ("fields.hpp", "saved_model.cpp"))]
    lines += wrong_format(*parts)
    for at, taken, instead in FORMAT_PLANTED:
        other = [p.replace(taken, instead) if i == at else p for i, p in enumerate(parts)]
        if other == parts or not wrong_format(*other):
            lines.append(f"not noticed: another format, with `{instead}` for `{taken}`")
    count = {k: sum(d[0] == k for d in declared) for k in ("field", "value", "function")}
    print(*lines, sep="\n", end="\n" if lines else "")
    if sys.argv[1:]:
        names = given_out(sys.argv[1])
        wrong = wrong_exports(names)
        print(*wrong[:20], f"the shared library gives out {len(names)} names, {len(wrong)} wrong", sep="\n")
        lines += wrong
        if len(wrong_exports(names - {"lr_open"} | {"_ZN8linkrule8make_abiE"})) < 2:
            lines.append("not noticed: a function that is not given out, and one that is not declared")
            print(lines[-1])
    print(", ".join(f"{n} {k}s" for k, n in count.items()) + f" of the C++ headers looked for, {len(PLANTED) + 1 + len(FORMAT_PLANTED)} planted mistakes, {len(lines)} wrong")
    return bool(lines)


if __name__ == "__main__":
    sys.exit(main())

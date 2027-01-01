"""c_names.py: whether the C interface leaves out anything of the public C++ headers without a reason. Every field has to be read or
set by src/c_api.cpp or headers/c_api.cpp, every enumerator to be compared there, and every function to be asked. The compiler sees to it that
what those two name is in linkrule.h, too. Then mistakes are planted, which it has to notice."""
import pathlib, re, sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
HEADERS = ["target", "model", "abi", "evidence", "headers", "wrappers"]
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
    "in C the same type has the same address": "same_type same_parameters",
    "the session keeps it": "VirtualTables::owned Allocation::owned TypeInfo::owned",
    "lr_how_seen()": "Abi::seen",
    "a number that C says with 0, or need not know": "QualNone kQuestions",
}


GIVEN = ("Target", "Flags", "HeaderRequest", "ResultLayout")  # by the host: each field has to be set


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
    views = {}
    for m in re.finditer(r"\w+ view\(Kept&(?: \w+)?, const ([\w:]+)& (\w+)\) \{", sources):
        struct = re.sub(r"^Result<(\w+)>$", r"\1", m[1])
        views[struct] = (m[2], block(sources, m.end() - 1))
    lost = []
    for kind, name in declared:
        struct, _, last = name.rpartition("::")
        if kind == "value":
            there = name in compared
        elif kind == "function":
            there = re.search(rf"\b{'context[.]' if struct else ''}{last}\(", sources)
        elif struct in views:
            of, body = views[struct]
            there = re.search(rf"\b{of}(?:\.|->){last}\b", body)
        elif struct in GIVEN:
            there = re.search(rf"[.]{last}\b(?:[.]\w+)* = ", sources)
        else:
            there = re.search(rf"[.>]{last}\b", sources)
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
]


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
    count = {k: sum(d[0] == k for d in declared) for k in ("field", "value", "function")}
    print(*lines, sep="\n", end="\n" if lines else "")
    print(", ".join(f"{n} {k}s" for k, n in count.items()) + f" of the C++ headers looked for, {len(PLANTED) + 1} planted mistakes, {len(lines)} wrong")
    return bool(lines)


if __name__ == "__main__":
    sys.exit(main())

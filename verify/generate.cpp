#include "verify/generate.hpp"

#include "verify/check.hpp"

#include <string>

using namespace linkrule;

namespace verify {

namespace {
Special Record::*const kSpecials[] = {&Record::default_ctor, &Record::copy_ctor,   &Record::move_ctor,
                                      &Record::copy_assign,  &Record::move_assign, &Record::dtor};
const Special kWritten[] = {Special::Defaulted, Special::UserProvided, Special::Deleted};

const Record* class_of(QualType t) {
    while (t.type->kind == TypeKind::Array) t = t.type->element;
    return t.type->kind == TypeKind::Record ? t.type->record : nullptr;
}
} // namespace

Generator::Generator(Context& context, const Abi& abi, uint64_t seed) : context_(context), abi_(abi), random_(seed) {
    const TypeKind kinds[] = {TypeKind::Bool,   TypeKind::Char,     TypeKind::SChar,     TypeKind::UChar,
                              TypeKind::WChar,  TypeKind::Char16,   TypeKind::Char32,    TypeKind::Short,
                              TypeKind::UShort, TypeKind::Int,      TypeKind::UInt,      TypeKind::Long,
                              TypeKind::ULong,  TypeKind::LongLong, TypeKind::ULongLong, TypeKind::Int128,
                              TypeKind::Float,  TypeKind::Double,   TypeKind::LongDouble, TypeKind::NullPtr};
    for (TypeKind k : kinds)
        if (layout_of(abi, context.scalar(k))) scalars_.push_back(context.scalar(k));
    scalars_.push_back(context.pointer(context.scalar(TypeKind::Void)));
    FunctionType callback;
    callback.result = context.scalar(TypeKind::Int);
    callback.params.push_back(context.scalar(TypeKind::Double));
    scalars_.push_back(context.pointer(context.function(callback)));
    for (TypeKind k : {TypeKind::UChar, TypeKind::Int, TypeKind::LongLong}) {
        Enum* e = context.new_enum();
        e->name = "E" + std::to_string(enums_.size());
        e->scoped = k == TypeKind::UChar;
        e->underlying = context.scalar(k);
        enums_.push_back(e);
        scalars_.push_back(context.enumeration(e));
    }
}

Record* Generator::start(Tag tag) {
    Record* r = context_.new_record();
    r->name = "R" + std::to_string(names_++);
    r->tag = tag;
    r->complete = true;
    return r;
}

void Generator::add_field(Record& r, QualType type) {
    Field f;
    f.name = "f" + std::to_string(r.fields.size());
    f.type = type;
    r.fields.push_back(f);
}

bool Generator::finish(Record* r) {
    Result<RecordTraits> traits = record_traits(abi_, *r);
    if (!traits) return false;
    // A constructor or destructor written by the user needs every part to have a usable one. Whether the parts do is what
    // the compiler would decide for the same class with nothing written.
    Record plain = *r;
    for (Special Record::*s : kSpecials) plain.*s = Special::Implicit;
    plain.has_other_ctors = false;
    const Result<RecordTraits> parts = record_traits(abi_, plain);
    // A union's own constructor and destructor may leave its members alone.
    const bool is_union = r->tag == Tag::Union;
    if (!is_union && parts->dtor.state != RecordTraits::Member::Usable &&
        (r->default_ctor == Special::UserProvided || r->dtor == Special::UserProvided))
        return false;
    if (!is_union && parts->default_ctor.state != RecordTraits::Member::Usable && r->default_ctor == Special::UserProvided)
        return false;
    records_.push_back(r);
    return true;
}

void Generator::every_small_record() {
    std::vector<QualType> types;
    const TypeKind kinds[] = {TypeKind::Char, TypeKind::Short, TypeKind::Int, TypeKind::Double, TypeKind::LongDouble};
    for (TypeKind k : kinds) types.push_back(context_.scalar(k));
    Record* empty = start(Tag::Struct);
    finish(empty);
    types.push_back(context_.record(empty));
    Record* padded = start(Tag::Struct); // has tail padding
    add_field(*padded, context_.scalar(TypeKind::Int));
    add_field(*padded, context_.scalar(TypeKind::Char));
    finish(padded);
    types.push_back(context_.record(padded));
    types.push_back(context_.array(context_.scalar(TypeKind::Short), 3));

    const size_t n = types.size();
    for (Tag tag : {Tag::Struct, Tag::Union})
        for (size_t code = 1; code < (n + 1) * (n + 1) * (n + 1); ++code) {
            // The digits of `code` in base n + 1 are the fields; zero ends the list.
            Record* r = nullptr;
            bool ended = false, skip = false;
            for (size_t rest = code; rest; rest /= n + 1) {
                const size_t digit = rest % (n + 1);
                if (!digit) ended = true;
                else if (ended) skip = true;
            }
            if (skip || code % (n + 1) == 0) continue;
            r = start(tag);
            for (size_t rest = code; rest; rest /= n + 1) add_field(*r, types[rest % (n + 1) - 1]);
            finish(r);
        }
}

void Generator::every_special_member() {
    const QualType integer = context_.scalar(TypeKind::Int);
    const auto wrap = [&](const Record* inner) {
        for (Tag tag : {Tag::Struct, Tag::Union}) {
            Record* outer = start(tag);
            add_field(*outer, context_.record(inner));
            add_field(*outer, context_.scalar(TypeKind::Char));
            finish(outer);
            Record* array = start(tag);
            add_field(*array, context_.array(context_.record(inner), 2));
            finish(array);
        }
    };
    for (size_t i = 0; i < 6; ++i)
        for (Special a : kWritten) {
            for (size_t j = i; j < 6; ++j)
                for (Special b : kWritten) {
                    if (i == j && a != b) continue;
                    Record* r = start(Tag::Struct);
                    r->*kSpecials[i] = a;
                    r->*kSpecials[j] = b;
                    add_field(*r, integer);
                    if (finish(r)) wrap(r);
                }
        }
    // What a field alone does to them.
    const QualType types[] = {QualType(integer.type, QualConst), context_.lvalue_ref(integer), context_.rvalue_ref(integer)};
    for (QualType t : types)
        for (bool initialized : {false, true})
            for (Tag tag : {Tag::Struct, Tag::Union}) {
                const bool reference = t.type->kind != TypeKind::Int;
                if (reference && (initialized || tag == Tag::Union)) continue;
                Record* r = start(tag);
                add_field(*r, t);
                r->fields[0].has_initializer = initialized;
                if (finish(r)) wrap(r);
            }
}

QualType Generator::random_type(unsigned depth) {
    if (depth < 2 && random_.chance(15)) {
        const QualType element = random_type(depth + 1);
        return context_.array(element, 1 + random_.below(4));
    }
    if (!records_.empty() && random_.chance(30)) {
        const Record* r = random_.pick(records_);
        const Result<RecordTraits> t = record_traits(abi_, *r);
        const Result<RecordLayout> l = record_layout(abi_, *r);
        // Mostly classes that leave the outer one usable, and never ones that grow without end.
        const bool easy = t && t->dtor.state == RecordTraits::Member::Usable &&
                          t->default_ctor.state == RecordTraits::Member::Usable;
        if (t && !t->abstract && l && l->size < 256 && (easy || random_.chance(10))) return context_.record(r);
    }
    return random_.pick(scalars_);
}

void Generator::random_record(const Features& features) {
    Record* r = start(random_.chance(15) ? Tag::Union : random_.chance(50) ? Tag::Struct : Tag::Class);
    const unsigned fields = random_.below(6);
    for (unsigned i = 0; i < fields; ++i) {
        add_field(*r, random_type(0));
        Field& f = r->fields.back();
        if (features.access && r->tag != Tag::Union && random_.chance(15))
            f.access = random_.chance(50) ? Access::Private : Access::Protected;
        if (features.specials && r->tag != Tag::Union && !class_of(f.type) && random_.chance(5)) f.has_initializer = true;
    }
    if (features.specials) {
        for (Special Record::*s : kSpecials)
            if (random_.chance(10)) r->*s = kWritten[random_.below(s == &Record::dtor ? 2 : 3)];
        r->has_other_ctors = random_.chance(5);
    }
    finish(r);
}

void Generator::random_records(unsigned count, const Features& features) {
    const size_t goal = records_.size() + count;
    while (records_.size() < goal) random_record(features);
}

const char* Declarations::keyword(Tag tag) {
    return tag == Tag::Struct ? "struct " : tag == Tag::Class ? "class " : "union ";
}
TemplateArg Declarations::type_arg(QualType t) {
    TemplateArg a;
    a.type = t;
    return a;
}
const Scope* Declarations::add_scope(const Scope* parent, const std::string& name, bool is_inline, const std::string& tag) {
    Scope* s = c_.new_scope();
    s->kind = is_inline ? ScopeKind::InlineNamespace : ScopeKind::Namespace;
    s->parent = parent;
    s->name = name;
    if (!tag.empty()) s->abi_tags.push_back(tag);
    const std::string mark = tag.empty() ? "" : " LR_ABI_TAG(\"" + tag + "\")";
    world_ += in_namespaces(parent, (is_inline ? "inline namespace " : "namespace ") + name + mark + " {}");
    return s;
}
Record* Declarations::new_record(const Scope* scope, Tag tag, const std::string& name, const std::vector<std::string>& tags) {
    Record* r = c_.new_record();
    r->name = name;
    r->scope = scope;
    r->tag = tag;
    r->complete = true;
    r->abi_tags = tags;
    return r;
}
Function* Declarations::new_function(const Scope* scope, FunctionKind kind, const std::string& name, const FunctionType& type) {
    Function* f = c_.new_function();
    f->scope = scope;
    f->kind = kind;
    f->name = name;
    f->type = c_.function(type)->function;
    return f;
}
const Scope* Declarations::inside(const Function& f) {
    Scope* s = c_.new_scope();
    s->kind = ScopeKind::Function;
    s->parent = f.scope;
    s->function = &f;
    return s;
}

} // namespace verify

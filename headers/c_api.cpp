// The C interface to the headers module. Built without Clang it says so.
#include "src/c_api.hpp"

#ifdef LINKRULE_HEADERS
#include "linkrule/headers.hpp"

namespace linkrule {

#define SAME(c, cpp) static_assert(static_cast<int>(c) == static_cast<int>(cpp), #c " is not " #cpp)
SAME(LR_VALUE_UNKNOWN, Value::Unknown); SAME(LR_VALUE_INTEGER, Value::Integer); SAME(LR_VALUE_FLOATING, Value::Floating); SAME(LR_VALUE_STRING, Value::String);
SAME(LR_VALUE_ADDRESS, Value::Address);
SAME(LR_DECLARATION_CLASS, Declaration::Class); SAME(LR_DECLARATION_ENUMERATION, Declaration::Enumeration); SAME(LR_DECLARATION_TYPEDEF, Declaration::Typedef);
SAME(LR_DECLARATION_FUNCTION, Declaration::Function); SAME(LR_DECLARATION_VARIABLE, Declaration::Variable); SAME(LR_DECLARATION_TEMPLATE, Declaration::Template);
SAME(LR_DECLARATION_OTHER, Declaration::Other);
SAME(LR_SYMBOL_IN_LIBRARY, Declaration::InLibrary); SAME(LR_SYMBOL_IN_USERS, Declaration::InUsers); SAME(LR_SYMBOL_IN_EVERYBODY, Declaration::InEverybody);
SAME(LR_SYMBOL_IN_NOBODY, Declaration::InNobody);
#undef SAME

lr_value view(Kept&, const Value& o) {
    lr_value v = {};
    v.kind = static_cast<lr_value_kind>(o.kind);
    v.integer = o.integer;
    v.floating = o.floating;
    v.text = o.text.c_str();
    v.text_length = o.text.size();
    v.size = o.size;
    v.is_signed = o.is_signed;
    return v;
}
lr_constant view(Kept&, const Declaration::Constant& c) { return lr_constant{c.name.c_str(), c.value}; }
lr_default_argument view(Kept& k, const Declaration::Default& d) { return lr_default_argument{d.parameter, d.written.c_str(), view(k, d.value)}; }
lr_header_message view(Kept&, const Message& m) { return lr_header_message{m.is_error, m.text.c_str()}; }
lr_macro view(Kept& k, const Macro& m) { return lr_macro{m.name.c_str(), m.file.c_str(), m.line, m.written.c_str(), view(k, m.value)}; }

lr_declaration view(Kept& k, const Declaration& d) {
    lr_declaration v = {};
    v.kind = static_cast<lr_declaration_kind>(d.kind);
    v.name = d.name.c_str();
    v.file = d.file.c_str();
    v.line = d.line;
    v.dll_import = d.dll_import;
    v.is_public = d.is_public;
    v.members_left_out = d.members_left_out;
    v.symbol = static_cast<lr_symbol>(d.symbol);
    k.list(d.constants, v.constants, v.constant_count);
    v.value = view(k, d.value);
    k.list(d.defaults, v.defaults, v.default_count);
    v.message = "";
    if (!d.model) {
        v.status = status_of(d.model.error().code);
        v.message = d.model.error().message.c_str();
        return v;
    }
    v.record = id(d.model->record);
    v.enumeration = id(d.model->enumeration);
    v.function = id(d.model->function);
    v.variable = id(d.model->variable);
    v.type = id(d.model->type);
    return v;
}

lr_headers view(Kept& k, const Headers& h) {
    lr_headers v = {};
    k.list(h.declarations, v.declarations, v.declaration_count);
    k.list(h.macros, v.macros, v.macro_count);
    k.list(h.messages, v.messages, v.message_count);
    v.has_errors = h.has_errors();
    return v;
}

} // namespace linkrule

using namespace linkrule;

lr_status lr_read_headers(lr_session* s, const lr_header_request* request, const char* saved, const lr_headers** out) {
    return answer(s, out, [&] {
        const lr_header_request& from = given(request, "request");
        HeaderRequest r;
        r.target = s->session.abi().target;
        r.headers = given_texts(from.headers, from.header_count);
        if (from.code) r.code = from.code;
        r.c = from.c;
        r.c_std = from.c_std;
        r.macros = from.macros;
        r.include_paths = given_texts(from.include_paths, from.include_path_count);
        r.cxx_library_paths = given_texts(from.cxx_library_paths, from.cxx_library_path_count);
        r.system_include_paths = given_texts(from.system_include_paths, from.system_include_path_count);
        r.defines = given_texts(from.defines, from.define_count);
        r.flags = given_texts(from.flags, from.flag_count);
        if (from.clang_headers) r.clang_headers = from.clang_headers;
        const Headers& kept = *s->made.keep(Headers(need(read_headers(s->context, r, saved ? saved : ""))));
        return static_cast<const lr_headers*>(s->made.keep(view(s->made, kept)));
    });
}

#else

lr_status lr_read_headers(lr_session* s, const lr_header_request* request, const char*, const lr_headers**) {
    using namespace linkrule;
    Why& why = s ? s->why : why_without_session();
    const lr_status status = guarded(why, [&] { given(s, "session"), given(request, "request"); });
    if (status != LR_OK) return status;
    why.set("this library was built without the headers module (CMake: LINKRULE_HEADERS)");
    return LR_UNSUPPORTED;
}

#endif

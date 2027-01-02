// The C interface to the headers module. Built without Clang it says so.
#include "src/c_api.hpp"

#ifdef LINKRULE_HEADERS
#include "linkrule/headers.hpp"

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
        return shown_headers(*s, read_headers(s->context, r, saved ? saved : ""));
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

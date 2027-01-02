// Internal: what both files of the C interface need. A handle is the address of the C++ object, cast. The session keeps each C++ answer and
// beside it the struct for C, which points into it. Nothing here decides anything about a target or a type.
#pragma once
#include <exception>
#include <memory>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

#include "linkrule/abi.hpp"
#include "linkrule/declarations.hpp"
#include "linkrule/linkrule.h"

namespace linkrule {

// Owns things of any type, each of which stays where it is.
class Kept {
public:
    template <class T> T* keep(T value) {
        const std::shared_ptr<T> owned = std::make_shared<T>(std::move(value));
        all_.push_back(owned);
        return owned.get();
    }
    // A list for C. Each element is made by the view() for it.
    template <class To, class From> void list(const std::vector<From>& from, const To*& to, size_t& count) {
        std::vector<To> all;
        all.reserve(from.size());
        for (const From& f : from) all.push_back(view(*this, f));
        count = all.size();
        to = all.empty() ? nullptr : keep(std::move(all))->data();
    }
    // One that C can read as it is.
    template <class T> void same_list(const std::vector<T>& from, const T*& to, size_t& count) {
        count = from.size();
        to = from.data();
    }
    void clear() { all_.clear(); }

private:
    std::vector<std::shared_ptr<const void>> all_;
};

// ---- Handles

#define LR_HANDLE(Cpp, C)                                                              \
    inline const C* id(const Cpp* p) { return reinterpret_cast<const C*>(p); }         \
    inline const Cpp* behind(const C* p) { return reinterpret_cast<const Cpp*>(p); }   \
    inline const C* view(Kept&, const Cpp* p) { return id(p); }
LR_HANDLE(Type, lr_type_id)
LR_HANDLE(Record, lr_record_id)
LR_HANDLE(Enum, lr_enumeration_id)
LR_HANDLE(Function, lr_function_id)
LR_HANDLE(FunctionType, lr_function_type_id)
LR_HANDLE(Variable, lr_variable_id)
LR_HANDLE(Scope, lr_scope_id)
LR_HANDLE(VtableEntry, lr_vtable_entry_id)
LR_HANDLE(MemberPointerValue, lr_member_pointer_value_id)
#undef LR_HANDLE

inline lr_qual_type id(QualType t) { return lr_qual_type{id(t.type), t.quals}; }
inline lr_qual_type view(Kept&, QualType t) { return id(t); }

// ---- Errors. Inside, a reason is thrown; guarded() is the one place where every exception ends.

struct Stop {
    Error error;
};
template <class T> const T& need(const Result<T>& r) {
    if (!r) throw Stop{r.error()};
    return *r;
}
// What the host has to give.
template <class T> const T& given(const T* p, const char* what) {
    if (!p) throw Stop{invalid(std::string("no ") + what + " given")};
    return *p;
}
template <class To, class From> To one_of(From value, To last, const char* what) {
    if (static_cast<int>(value) < 0 || static_cast<int>(value) > static_cast<int>(last)) throw Stop{invalid(std::string("no such ") + what)};
    return static_cast<To>(value);
}
inline QualType given_type(lr_qual_type t) {
    if (t.quals > (QualConst | QualVolatile | QualRestrict | QualUnaligned)) throw Stop{invalid("no such qualifiers")};
    return QualType(&given(behind(t.type), "type"), t.quals);
}
inline std::vector<std::string> given_texts(const char* const* texts, size_t count) {
    std::vector<std::string> all;
    for (size_t i = 0; i < count; ++i) all.push_back(&given(given(texts, "list") ? texts[i] : nullptr, "text"));
    return all;
}

struct Why {
    std::string text;
    const char* fixed = nullptr; // instead of `text`, if there was no memory for one
    void set(const std::string& why) noexcept;
};
Why& why_without_session(); // of this thread

inline lr_status status_of(Errc code) {
    return code == Errc::Unsupported ? LR_UNSUPPORTED : code == Errc::Unverified ? LR_UNVERIFIED : LR_INVALID_INPUT;
}
template <class F> lr_status guarded(Why& why, const F& work) noexcept {
    try {
        why.set("");
        work();
        return LR_OK;
    } catch (const Stop& s) {
        why.set(s.error.message);
        return status_of(s.error.code);
    } catch (const std::bad_alloc&) {
        why.fixed = "there is not enough memory";
        return LR_NO_MEMORY;
    } catch (const std::exception& e) {
        why.fixed = "a mistake in the library";
        try {
            why.set(std::string(why.fixed) + ": " + e.what());
        } catch (...) {
        }
    } catch (...) {
        why.fixed = "a mistake in the library";
    }
    return LR_INTERNAL;
}

} // namespace linkrule

struct lr_session {
    explicit lr_session(const linkrule::Abi& abi) : session(abi) {}
    linkrule::Context context;
    linkrule::Session session;
    linkrule::Why why;
    linkrule::Kept made;    // until lr_close()
    linkrule::Kept answers; // until lr_forget()
    std::unordered_map<const void*, const void*> views; // of declarations, in `answers`
    std::unordered_map<const lr_call_plan*, const linkrule::CallPlan*> plans;
    std::unordered_map<const lr_headers*, const linkrule::Headers*> headers; // in `made`
};

namespace linkrule {

// Keeps them in the session, however they came.
const lr_headers* shown_headers(lr_session& s, const Result<Headers>& r);

// `*out` becomes what `work` returns, if it returns.
template <class T, class F> lr_status answer(lr_session* s, T* out, const F& work) {
    return guarded(s ? s->why : why_without_session(), [&] {
        given(s, "session");
        given(out, "place for the answer");
        *out = work();
    });
}
// The same for a function that returns an address.
template <class T, class F> const T* address(lr_session* s, const F& work) {
    const T* p = nullptr;
    answer(s, &p, work);
    return p;
}

} // namespace linkrule

// What the programs share that call member functions of real objects, as text: a log of who was called with which `this`, values
// and results, and walking a PointerWay.
#pragma once
#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "src/overriders.hpp"
#include "verify/check.hpp"

namespace verify {

const char* const kObjects = R"LR(
#ifdef _MSC_VER
#include <excpt.h>
#endif
#include <stdlib.h>
#include <string.h>
#if defined(_MSC_VER) && !defined(__clang__)
#define LR_NOINLINE __declspec(noinline)
#else
#define LR_NOINLINE __attribute__((noinline))
#endif
enum { LrFreed = -1, LrDestroyed = -2, LrDeleted = -3, LrDeletedArray = -4, LrNobody = -5 };
struct LrEvent { int who; const void* self; };
struct LrLog { int count; LrEvent events[1000]; };
static LrLog lr_log;
static void lr_note(int who, const volatile void* self) {
    if (lr_log.count < 1000) lr_log.events[lr_log.count] = LrEvent{who, const_cast<const void*>(self)};
    ++lr_log.count;
}
static bool lr_same(const LrLog& a, const LrLog& b) {
    if (a.count + LR_OFF(note_count) != b.count || a.count > 1000) return false;
    const int wrong = lr_pick(LR_ALONE == LR_note_kind || LR_ALONE == LR_note_place, a.count);
    for (int i = 0; i < a.count; ++i)
        if (a.events[i].who != b.events[i].who + (i == wrong && LR_ALONE == LR_note_kind) ||
            a.events[i].self != static_cast<const char*>(b.events[i].self) + (i == wrong && LR_ALONE == LR_note_place)) return false;
    lr_unseen(wrong);
    return true;
}
// The objects that functions return pointers to.
template <class T> T* lr_result() {
    alignas(64) static unsigned char at[sizeof(T)];
    static T* const made = new (LrPlace{at}) T;
    return made;
}
extern const int lr_result_of[]; // by function, the class it returns a pointer to; or -1
extern void* (*const lr_converted[])(); // C++ makes a pointer to one class of the result of another, for each two
extern const int lr_result_classes;
// What C++ makes of the result of the function `ran` for a caller of the function `asked`; null if there is no such thing.
inline void* lr_right(int asked, int ran) {
    if (asked < 0 || ran < 0 || lr_result_of[asked] < 0 || lr_result_of[ran] < 0) return nullptr;
    return lr_converted[lr_result_of[ran] * lr_result_classes + lr_result_of[asked]]();
}
// Which function of an object a call of `asked` has to run, and where its class is, as C++ converts to it; null if it is there twice.
struct LrFinal { int asked, who; void* (*to)(void*); };
// Whether the log has that one, with the `this` it has to get, and nothing else.
inline bool lr_is_final(const LrFinal& f, const LrLog& log, void* object) {
    return log.count == 1 && log.events[0].who == f.who && f.to && static_cast<const char*>(log.events[0].self) + LR_SHIFT == f.to(object);
}
// Whether cl's own call ran anything else: the wrong slot of cl (docs/verification.md). Behind the end of the table can also be a thunk to
// the right function out of another table, which takes `this` elsewhere.
inline bool lr_misses(const LrFinal& f, const LrLog& log, void* object) {
#if defined(_MSC_VER) && !defined(__clang__)
    return f.to && !lr_is_final(f, log, object);
#else
    (void)f, (void)log, (void)object;
    return false;
#endif
}
// A class by value, all of whose bytes must arrive and come back, each one higher.
template <class V> V lr_value() {
    V v;
    for (size_t i = 0; i < sizeof v; ++i) reinterpret_cast<unsigned char*>(&v)[i] = static_cast<unsigned char>(i * 7 + 1);
    return v;
}
template <class V> V lr_next(V v) {
    for (size_t i = 0; i < sizeof v; ++i) ++reinterpret_cast<unsigned char*>(&v)[i];
    return v;
}
template <class V> void* lr_sum(V v) {
    unsigned long long sum = 1;
    for (size_t i = 0; i < sizeof v; ++i) sum = sum * 31 + reinterpret_cast<unsigned char*>(&v)[i];
    return reinterpret_cast<void*>(sum | 1);
}
// How a function is called: with nothing, with a number, or with a class by value, which it returns, too. The rest is for a
// destructor.
enum LrShape { LrPlain, LrNumber, LrValue, LrDestroy, LrDelete, LrDeleteArray };
// Microsoft's member functions get the place of the result behind `this`; everywhere else it is as for other functions.
#ifdef _MSC_VER
template <class V> void* lr_said(void* function, void* self) {
    V v;
    reinterpret_cast<V* (*)(void*, V*, V)>(function)(self, &v, lr_value<V>());
    return lr_sum(v);
}
#else
template <class V> void* lr_said(void* function, void* self) { return lr_sum(reinterpret_cast<V (*)(void*, V)>(function)(self, lr_value<V>())); }
#endif
LR_NOINLINE static void* lr_call(LrShape shape, void* function, void* self, void* (*said)(void*, void*)) {
    if (shape == LrValue) return said(function, self);
    if (shape == LrNumber) return reinterpret_cast<void* (*)(void*, int)>(function)(self, 7);
    return reinterpret_cast<void* (*)(void*)>(function)(self);
}

struct LrStep { int kind; long long offset; int size, field; }; // PointerStep; 3 ends a way
extern const LrStep lr_steps[];
// `fields` are the numbers of a pointer to member, for steps that name one.
LR_NOINLINE static void* lr_walk(void* from, int way, const long long* fields = nullptr) {
    char* p = static_cast<char*>(from);
    for (const LrStep* s = lr_steps + way; s->kind != 3; ++s) {
        char* at = p;
        const long long offset = s->offset + (s->field >= 0 ? fields[s->field] : 0);
        if (s->kind == 1) memcpy(&at, p, sizeof at);
        if (s->kind == 0) { p += offset; continue; }
        long long wide = 0;
        int narrow = 0;
        if (s->size == 8) memcpy(&wide, at + offset, 8);
        else memcpy(&narrow, at + offset, 4), wide = narrow;
        p += s->kind == 1 ? wide : -wide;
    }
    return p;
}
)LR";

// The body of a function that writes down who was called, and returns something that lr_result() or lr_next() makes.
inline std::string noting_body(int id, const linkrule::Function& f) {
    const linkrule::QualType result = f.type->result;
    std::string returns;
    if (f.kind != linkrule::FunctionKind::Destructor && result.type->kind == linkrule::TypeKind::Pointer)
        returns = "return lr_result<" + spell(result.type->element) + ">(); ";
    if (result.type->kind == linkrule::TypeKind::Record) returns = "return lr_next(p0); ";
    return "{ lr_note(" + std::to_string(id) + ", &reinterpret_cast<const volatile char&>(*this)); " + returns + "}";
}

// What lr_right() needs to know: the class that each function returns a pointer to.
class Results {
public:
    void add(int id, const linkrule::Function& f) {
        if (of_.size() <= static_cast<size_t>(id)) of_.resize(static_cast<size_t>(id) + 1, -1);
        if (f.type->result.type->kind != linkrule::TypeKind::Pointer) return;
        const std::string name = spell(f.type->result.type->element);
        const auto at = std::find(classes_.begin(), classes_.end(), name);
        of_[static_cast<size_t>(id)] = static_cast<int>(at - classes_.begin());
        if (at == classes_.end()) classes_.push_back(name);
    }
    // To be written behind the classes.
    std::string table() const {
        std::string of, converted;
        for (int c : of_) of += std::to_string(c) + ", ";
        for (const std::string& from : classes_)
            for (const std::string& to : classes_) converted += "    lr_convert<" + from + ", " + to + ">,\n";
        return "template <class T> void* lr_as(T* p) { return p; }\ntemplate <class T> void* lr_as(...) { return nullptr; }\n"
               "template <class From, class To> void* lr_convert() { return lr_as<To>(lr_result<From>()); }\n"
               "const int lr_result_of[] = {" + of + "-1};\nvoid* (*const lr_converted[])() = {\n" + converted + "    nullptr};\nconst int lr_result_classes = " +
               std::to_string(classes_.size()) + ";\n";
    }

private:
    std::vector<int> of_;
    std::vector<std::string> classes_;
};

// An LrFinal: for a call of `f` of the class at `node`. `id` numbers the functions, `to` names the conversion to a class.
template <class Id, class To>
std::string final_of(const linkrule::Subobjects& all, size_t node, const linkrule::Function& f, bool compare_classes, Id id, To to) {
    const linkrule::Overrider last = linkrule::final_overriders(all, node, f, compare_classes)[0];
    const linkrule::Record* const owner = all.nodes[last.node].record;
    return "{" + std::to_string(id(f)) + ", " + std::to_string(id(*last.function)) + ", " + (all.copies().at(owner) == 1 ? to(*owner) : "nullptr") + "}";
}

// The ways of a program, each written once.
class Ways {
public:
    // Where it starts in lr_steps.
    int add(const linkrule::PointerWay& way) {
        std::string rows;
        for (const linkrule::PointerStep& s : way)
            rows += "{" + std::to_string(static_cast<int>(s.kind)) + ", " + std::to_string(s.offset) + ", " + std::to_string(s.size) + ", " + std::to_string(s.field) + "}, ";
        const auto known = known_.insert(std::make_pair(rows, steps_));
        if (known.second) {
            text_ += "    " + rows + "{3, 0, 0, -1},\n";
            steps_ += static_cast<int>(way.size()) + 1;
        }
        return known.first->second;
    }
    std::string table() const { return "const LrStep lr_steps[] = {\n" + text_ + "    {3, 0, 0, -1}};\n"; }

private:
    std::map<std::string, int> known_;
    std::string text_;
    int steps_ = 0;
};

} // namespace verify

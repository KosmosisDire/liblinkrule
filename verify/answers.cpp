#include "verify/answers.hpp"

#include <algorithm>
#include <fstream>
#include <iostream>

#include "linkrule/wrappers.hpp"

namespace verify {

using namespace linkrule;

namespace {

class Text {
public:
    Text(const Session& session, Context& context) : session_(session), context_(context) {}

    std::string take() {
        std::string all;
        all.swap(text_);
        return all;
    }

    void declaration(const Declaration& d) {
        say(d.name + ":");
        if (!d.model) return say(d.model.error().message);
        if (d.kind == Declaration::Class && d.model->record->complete) record(*d.model->record);
        else if (d.kind == Declaration::Function) function(*d.model->function);
        else if (d.kind == Declaration::Variable) say(symbol_name(session_, *d.model->variable)), type(d.model->variable->type);
        else if (d.kind != Declaration::Class) type(d.model->type);
    }
    void wrappers(const Headers& headers, size_t part) {
        std::vector<WrapperItem> items;
        for (const Declaration& d : headers.declarations) {
            if (!d.model || !d.is_public) continue;
            if (d.model->function) items.push_back(d.model->function);
            if (d.model->variable) items.push_back(d.model->variable);
        }
        for (size_t at = 0; at < items.size(); at += part) {
            const std::vector<WrapperItem> some(items.begin() + static_cast<std::ptrdiff_t>(at), items.begin() + static_cast<std::ptrdiff_t>(std::min(at + part, items.size())));
            const Result<Wrappers> text = write_wrappers(session_, context_, "lr", {"all.hpp"}, some);
            if (!text) return say(text.error().message);
            say(text->source);
            for (const Result<Wrapper>& w : text->items) {
                if (w) function(*w->function), numbers({w->result.size, w->result.align, w->result.state_offset, w->result.value_offset, w->result.text_offset, w->result.length_offset});
                else say(w.error().message);
            }
        }
    }

private:
    const Session& session_;
    Context& context_;
    std::string text_;
    unsigned derived_ = 0;

    void say(const std::string& s) { text_ += s + " "; }
    void say(const Result<std::string>& s) { say(s ? *s : s.error().message); }
    void numbers(std::initializer_list<uint64_t> all) {
        for (const uint64_t n : all) say(std::to_string(static_cast<int64_t>(n)));
    }
    template <class T> void numbers(const std::vector<T>& all) {
        say("[");
        for (const T& n : all) numbers({static_cast<uint64_t>(n)});
        say("]");
    }
    void name(const Record* r) { say(r ? r->name : "-"); }
    void way(const PointerWay& way) {
        for (const PointerStep& s : way) say("->"), numbers({static_cast<uint64_t>(s.kind), static_cast<uint64_t>(s.offset), s.size});
    }

    void type(QualType t) {
        say(type_name(t));
        const Result<SizeAlign> size = layout_of(session_, t);
        if (size) numbers({size->size, size->align});
        else say(size.error().message);
        type_info(t);
    }
    void type_info(QualType t) {
        const Result<TypeInfo> info = type_info_of(session_, t);
        if (!info) return say(info.error().message);
        for (const TypeInfoObject& o : info->objects) {
            say(symbol_name(session_, o.symbol));
            say(o.text.c_str());
            numbers({static_cast<uint64_t>(o.linking)});
            for (const TypeInfoField& f : o.fields) numbers({static_cast<uint64_t>(f.kind), f.offset, f.size, static_cast<uint64_t>(f.value)});
        }
    }
    void part(const Part& p) {
        numbers({static_cast<uint64_t>(p.place), p.place == Part::Register ? static_cast<uint64_t>(p.reg_class) : 0, p.place == Part::Register ? p.reg : p.stack_offset, p.value_offset, p.size,
                 static_cast<uint64_t>(p.extend)});
    }
    void argument(const ArgPlan& a) {
        say("|");
        numbers({static_cast<uint64_t>(a.mode), a.temporary_align, a.temporary_size, a.callee_destroys});
        for (const Part& p : a.parts) part(p);
    }
    void llvm(const std::vector<LlvmValue>& values) {
        say("|");
        for (const LlvmValue& v : values)
            numbers({static_cast<uint64_t>(v.what), v.arg, static_cast<uint64_t>(v.type.kind), v.type.bits, v.count, v.offset, v.size, v.align, static_cast<uint64_t>(v.extend), v.inreg, v.sret, v.byval});
    }
    void call(const Function& f, StructorVariant variant) {
        say(symbol_name(session_, f, variant));
        const Result<CallPlan> plan = call_plan(session_, f, variant, {});
        if (!plan) return say(plan.error().message);
        for (const CallPlan::HiddenArg& h : plan->hidden) numbers({static_cast<uint64_t>(h.what)}), part(h.part);
        for (const ArgPlan& a : plan->args) argument(a);
        argument(plan->result);
        numbers({plan->returns_this, plan->stack_size, plan->stack_used, plan->stack_align, plan->callee_pops, plan->set_vector_count});
        const Result<LlvmCall> how = llvm_call(session_, *f.type, *plan);
        if (!how) return say(how.error().message);
        numbers({static_cast<uint64_t>(how->conv), how->variadic, how->fixed});
        llvm(how->params);
        llvm(how->result);
    }
    void function(const Function& f) {
        call(f, StructorVariant::Complete);
        if (f.kind == FunctionKind::Constructor || f.kind == FunctionKind::Destructor) call(f, StructorVariant::Base);
        if (f.kind == FunctionKind::Destructor) call(f, StructorVariant::Deleting);
    }
    void table(const Vtable& t) {
        say("table");
        say(symbol_name(session_, t.symbol));
        numbers({t.vptr_offset, t.address_point});
        for (const VtableEntry& e : t.entries) {
            numbers({static_cast<uint64_t>(e.kind), static_cast<uint64_t>(e.offset), static_cast<uint64_t>(e.value), static_cast<uint64_t>(e.variant)});
            if (e.base) name(e.base);
            if (e.kind >= VtableEntry::TypeInfo) say(symbol_name(session_, e));
            way(e.this_way), way(e.result_way);
        }
    }
    void tables(const VirtualTables& all) {
        for (const Vtable& t : all.vtables) table(t);
        for (const VbTable& t : all.vbtables) say(symbol_name(session_, t.symbol)), numbers({t.vbptr_offset}), numbers(t.entries);
        for (const VtorDisp& v : all.vtordisps) name(v.base), numbers({v.offset});
        for (const ConstructionVtables& c : all.constructions) {
            say(symbol_name(session_, c.symbol)), numbers({c.offset});
            for (const Vtable& t : c.tables) table(t);
        }
        for (const VttEntry& v : all.vtt) numbers({static_cast<uint64_t>(v.construction), v.table});
        for (const SubVtt& v : all.sub_vtts) name(v.base), numbers({v.offset, v.first});
    }
    void record(const Record& r) {
        const QualType itself(context_.record(&r));
        type(itself);
        const Result<RecordLayout> layout = record_layout(session_, r);
        if (!layout) return say(layout.error().message);
        numbers({layout->data_size, static_cast<uint64_t>(layout->vptr_offset), static_cast<uint64_t>(layout->vbptr_offset)});
        numbers(layout->field_bit_offsets), numbers(layout->base_offsets);
        for (const RecordLayout::VirtualBase& b : layout->virtual_bases) name(b.record), numbers({b.offset});
        const Result<RecordTraits> t = record_traits(session_, r);
        if (!t) return say(t.error().message);
        for (const RecordTraits::Member& m : {t->default_ctor, t->copy_ctor, t->move_ctor, t->copy_assign, t->move_assign, t->dtor}) numbers({static_cast<uint64_t>(m.state), m.trivial});
        numbers({t->empty, t->polymorphic, t->dynamic, t->abstract, t->standard_layout, t->trivially_copyable, t->abi_pod, t->trivial_for_calls});
        for (const FunctionKind kind : {FunctionKind::Constructor, FunctionKind::Destructor}) {
            const Result<const Function*> f = unwritten_structor(session_, context_, r, kind);
            if (f) function(**f);
            else say(f.error().message);
            const Result<StructorCall> how = structor_call(session_, r, kind, ObjectRole::Complete);
            if (how) numbers({static_cast<uint64_t>(how->variant), static_cast<uint64_t>(how->this_offset), static_cast<uint64_t>(how->most_derived)});
            else say(how.error().message);
        }
        const Result<ArrayCookie> cookie = array_cookie(session_, itself);
        if (cookie) numbers({cookie->size});
        else say(cookie.error().message);
        const Result<Allocation> memory = allocation(session_, itself, Operator::New);
        if (memory) function(*memory->function);
        else say(memory.error().message);
        if (!t->dynamic) return;
        const Result<VirtualTables> all = virtual_tables(session_, r);
        if (!all) return say(all.error().message);
        tables(*all);
        for (const Function* f : r.methods) {
            if (!f->is_virtual || f->kind == FunctionKind::Destructor) continue;
            const Result<VirtualCall> to = virtual_call(session_, r, f);
            if (to) way(to->to_vptr), numbers({static_cast<uint64_t>(to->slot)}), way(to->to_this);
            else say(to.error().message);
            const Result<DerivedClass> mine = derived_class(session_, context_, "Mine" + std::to_string(derived_++), r, {f});
            if (!mine) {
                say(mine.error().message);
                continue;
            }
            const Result<VirtualTables> own = virtual_tables(session_, *mine->record);
            if (own) tables(*own);
            else say(own.error().message);
            break; // one is enough to see whether deriving works
        }
    }
};

} // namespace

std::vector<std::string> answers_about(const Session& session, Context& context, const Headers& headers) {
    std::vector<std::string> all;
    Text text(session, context);
    for (const Declaration& d : headers.declarations) {
        text.declaration(d);
        all.push_back(text.take());
    }
    text.wrappers(headers, 200);
    std::string source = text.take();
    for (size_t at = 0; at < source.size();) { // line by line
        const size_t end = std::min(source.find('\n', at), source.size());
        all.push_back(source.substr(at, end - at));
        at = end + 1;
    }
    return all;
}

void write_with_answers(const std::string& file, const Session& session, Context& context, const Headers& headers) {
    const Result<std::string> model = save_model(headers, session.abi().target);
    if (!model) std::cerr << model.error().message << "\n"; // whoever opens it finds nothing
    std::ofstream(file, std::ios::binary) << (model ? *model : "");
    std::ofstream answers(file + ".txt", std::ios::binary);
    for (const std::string& line : answers_about(session, context, headers)) answers << line << "\n";
}

} // namespace verify

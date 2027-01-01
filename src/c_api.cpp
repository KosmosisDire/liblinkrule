// The C interface. Each function asks one public C++ function and shows its answer. A decision about a target, a compiler or a kind of type
// belongs into the C++ function, never here.
#include "src/c_api.hpp"

#include "linkrule/wrappers.hpp"

namespace linkrule {

// The C enumerations have the values of the C++ ones, so that a cast is all it takes.
#define SAME(c, cpp) static_assert(static_cast<int>(c) == static_cast<int>(cpp), #c " is not " #cpp)
SAME(LR_ARCH_X86_64, Arch::X86_64); SAME(LR_ARCH_AARCH64, Arch::AArch64); SAME(LR_ARCH_WASM32, Arch::Wasm32); SAME(LR_ARCH_X86, Arch::X86);
SAME(LR_ARCH_ARM, Arch::Arm); SAME(LR_ARCH_RISCV64, Arch::RiscV64);
SAME(LR_OS_WINDOWS, OS::Windows); SAME(LR_OS_LINUX, OS::Linux); SAME(LR_OS_MACOS, OS::MacOS); SAME(LR_OS_ANDROID, OS::Android); SAME(LR_OS_IOS, OS::IOS);
SAME(LR_OS_WASI, OS::Wasi);
SAME(LR_ENV_MSVC, Env::Msvc); SAME(LR_ENV_GNU, Env::Gnu); SAME(LR_ENV_MUSL, Env::Musl); SAME(LR_ENV_NONE, Env::None);
SAME(LR_COMPILER_MSVC, Compiler::Msvc); SAME(LR_COMPILER_CLANG, Compiler::Clang); SAME(LR_COMPILER_GCC, Compiler::Gcc);
SAME(LR_COMPILER_APPLE_CLANG, Compiler::AppleClang);
SAME(LR_FLAG_DEFAULT, Flag::Default); SAME(LR_FLAG_OFF, Flag::Off); SAME(LR_FLAG_ON, Flag::On);
SAME(LR_QUAL_CONST, QualConst); SAME(LR_QUAL_VOLATILE, QualVolatile); SAME(LR_QUAL_RESTRICT, QualRestrict); SAME(LR_QUAL_UNALIGNED, QualUnaligned);
SAME(LR_TYPE_VOID, TypeKind::Void); SAME(LR_TYPE_BOOL, TypeKind::Bool); SAME(LR_TYPE_CHAR, TypeKind::Char); SAME(LR_TYPE_SCHAR, TypeKind::SChar);
SAME(LR_TYPE_UCHAR, TypeKind::UChar); SAME(LR_TYPE_WCHAR, TypeKind::WChar); SAME(LR_TYPE_CHAR8, TypeKind::Char8); SAME(LR_TYPE_CHAR16, TypeKind::Char16);
SAME(LR_TYPE_CHAR32, TypeKind::Char32); SAME(LR_TYPE_SHORT, TypeKind::Short); SAME(LR_TYPE_USHORT, TypeKind::UShort); SAME(LR_TYPE_INT, TypeKind::Int);
SAME(LR_TYPE_UINT, TypeKind::UInt); SAME(LR_TYPE_LONG, TypeKind::Long); SAME(LR_TYPE_ULONG, TypeKind::ULong); SAME(LR_TYPE_LONG_LONG, TypeKind::LongLong);
SAME(LR_TYPE_ULONG_LONG, TypeKind::ULongLong); SAME(LR_TYPE_INT128, TypeKind::Int128); SAME(LR_TYPE_UINT128, TypeKind::UInt128);
SAME(LR_TYPE_FLOAT16, TypeKind::Float16); SAME(LR_TYPE_FLOAT, TypeKind::Float); SAME(LR_TYPE_DOUBLE, TypeKind::Double);
SAME(LR_TYPE_LONG_DOUBLE, TypeKind::LongDouble); SAME(LR_TYPE_FLOAT128, TypeKind::Float128); SAME(LR_TYPE_NULLPTR, TypeKind::NullPtr);
SAME(LR_TYPE_NULLPTR, TypeKind::LastScalar); SAME(LR_TYPE_COMPLEX, TypeKind::Complex); SAME(LR_TYPE_ATOMIC, TypeKind::Atomic);
SAME(LR_TYPE_VECTOR, TypeKind::Vector); SAME(LR_TYPE_POINTER, TypeKind::Pointer); SAME(LR_TYPE_LVALUE_REF, TypeKind::LValueRef);
SAME(LR_TYPE_RVALUE_REF, TypeKind::RValueRef); SAME(LR_TYPE_ARRAY, TypeKind::Array); SAME(LR_TYPE_FUNCTION, TypeKind::FunctionProto);
SAME(LR_TYPE_MEMBER_POINTER, TypeKind::MemberPointer); SAME(LR_TYPE_RECORD, TypeKind::Record); SAME(LR_TYPE_ENUMERATION, TypeKind::Enum);
SAME(LR_TYPE_TEMPLATE_PARAM, TypeKind::TemplateParam); SAME(LR_TYPE_PACK_EXPANSION, TypeKind::PackExpansion); SAME(LR_TYPE_AUTO, TypeKind::Auto);
SAME(LR_TYPE_DECLTYPE_AUTO, TypeKind::DecltypeAuto);
SAME(LR_CONV_DEFAULT, CallConv::Default); SAME(LR_CONV_CDECL, CallConv::Cdecl); SAME(LR_CONV_STDCALL, CallConv::Stdcall);
SAME(LR_CONV_FASTCALL, CallConv::Fastcall); SAME(LR_CONV_THISCALL, CallConv::Thiscall); SAME(LR_CONV_VECTORCALL, CallConv::Vectorcall);
SAME(LR_CONV_SYSV64, CallConv::SysV64); SAME(LR_CONV_WIN64, CallConv::Win64);
SAME(LR_REF_NONE, RefQual::None); SAME(LR_REF_LVALUE, RefQual::LValue); SAME(LR_REF_RVALUE, RefQual::RValue);
SAME(LR_TAG_STRUCT, Tag::Struct); SAME(LR_TAG_CLASS, Tag::Class); SAME(LR_TAG_UNION, Tag::Union);
SAME(LR_ACCESS_PUBLIC, Access::Public); SAME(LR_ACCESS_PROTECTED, Access::Protected); SAME(LR_ACCESS_PRIVATE, Access::Private);
SAME(LR_SCOPE_NAMESPACE, ScopeKind::Namespace); SAME(LR_SCOPE_INLINE_NAMESPACE, ScopeKind::InlineNamespace); SAME(LR_SCOPE_RECORD, ScopeKind::Record);
SAME(LR_SCOPE_ENUMERATION, ScopeKind::Enum); SAME(LR_SCOPE_FUNCTION, ScopeKind::Function);
SAME(LR_ARG_TYPE, TemplateArg::TypeArg); SAME(LR_ARG_INTEGRAL, TemplateArg::Integral); SAME(LR_ARG_FUNCTION_ADDRESS, TemplateArg::FunctionAddress);
SAME(LR_ARG_VARIABLE_ADDRESS, TemplateArg::VariableAddress); SAME(LR_ARG_NULL_POINTER, TemplateArg::NullPointer); SAME(LR_ARG_TEMPLATE, TemplateArg::Template);
SAME(LR_ARG_PACK, TemplateArg::Pack); SAME(LR_ARG_PARAM_VALUE, TemplateArg::ParamValue);
SAME(LR_OP_NONE, Operator::None); SAME(LR_OP_NEW, Operator::New); SAME(LR_OP_NEW_ARRAY, Operator::NewArray); SAME(LR_OP_DELETE, Operator::Delete);
SAME(LR_OP_DELETE_ARRAY, Operator::DeleteArray); SAME(LR_OP_PLUS, Operator::Plus); SAME(LR_OP_MINUS, Operator::Minus); SAME(LR_OP_STAR, Operator::Star);
SAME(LR_OP_SLASH, Operator::Slash); SAME(LR_OP_PERCENT, Operator::Percent); SAME(LR_OP_CARET, Operator::Caret); SAME(LR_OP_AMP, Operator::Amp);
SAME(LR_OP_PIPE, Operator::Pipe); SAME(LR_OP_TILDE, Operator::Tilde); SAME(LR_OP_EXCLAIM, Operator::Exclaim); SAME(LR_OP_EQUAL, Operator::Equal);
SAME(LR_OP_LESS, Operator::Less); SAME(LR_OP_GREATER, Operator::Greater); SAME(LR_OP_PLUS_EQUAL, Operator::PlusEqual);
SAME(LR_OP_MINUS_EQUAL, Operator::MinusEqual); SAME(LR_OP_STAR_EQUAL, Operator::StarEqual); SAME(LR_OP_SLASH_EQUAL, Operator::SlashEqual);
SAME(LR_OP_PERCENT_EQUAL, Operator::PercentEqual); SAME(LR_OP_CARET_EQUAL, Operator::CaretEqual); SAME(LR_OP_AMP_EQUAL, Operator::AmpEqual);
SAME(LR_OP_PIPE_EQUAL, Operator::PipeEqual); SAME(LR_OP_LESS_LESS, Operator::LessLess); SAME(LR_OP_GREATER_GREATER, Operator::GreaterGreater);
SAME(LR_OP_LESS_LESS_EQUAL, Operator::LessLessEqual); SAME(LR_OP_GREATER_GREATER_EQUAL, Operator::GreaterGreaterEqual);
SAME(LR_OP_EQUAL_EQUAL, Operator::EqualEqual); SAME(LR_OP_EXCLAIM_EQUAL, Operator::ExclaimEqual); SAME(LR_OP_LESS_EQUAL, Operator::LessEqual);
SAME(LR_OP_GREATER_EQUAL, Operator::GreaterEqual); SAME(LR_OP_SPACESHIP, Operator::Spaceship); SAME(LR_OP_AMP_AMP, Operator::AmpAmp);
SAME(LR_OP_PIPE_PIPE, Operator::PipePipe); SAME(LR_OP_PLUS_PLUS, Operator::PlusPlus); SAME(LR_OP_MINUS_MINUS, Operator::MinusMinus);
SAME(LR_OP_COMMA, Operator::Comma); SAME(LR_OP_ARROW_STAR, Operator::ArrowStar); SAME(LR_OP_ARROW, Operator::Arrow); SAME(LR_OP_CALL, Operator::Call);
SAME(LR_OP_SUBSCRIPT, Operator::Subscript); SAME(LR_OP_COAWAIT, Operator::Coawait);
SAME(LR_FUNCTION_FREE, FunctionKind::Free); SAME(LR_FUNCTION_METHOD, FunctionKind::Method); SAME(LR_FUNCTION_STATIC_METHOD, FunctionKind::StaticMethod);
SAME(LR_FUNCTION_CONSTRUCTOR, FunctionKind::Constructor); SAME(LR_FUNCTION_DESTRUCTOR, FunctionKind::Destructor);
SAME(LR_FUNCTION_CONVERSION, FunctionKind::Conversion); SAME(LR_FUNCTION_LITERAL, FunctionKind::Literal);
SAME(LR_REG_INT, RegClass::Int); SAME(LR_REG_FLOAT, RegClass::Float); SAME(LR_REG_X87, RegClass::X87);
SAME(LR_PLACE_REGISTER, Part::Register); SAME(LR_PLACE_STACK, Part::Stack);
SAME(LR_EXTEND_NONE, Part::None); SAME(LR_EXTEND_ZERO, Part::Zero); SAME(LR_EXTEND_SIGN, Part::Sign);
SAME(LR_MODE_IGNORE, ArgPlan::Ignore); SAME(LR_MODE_DIRECT, ArgPlan::Direct); SAME(LR_MODE_POINTER, ArgPlan::Pointer);
SAME(LR_HIDDEN_RETURN_SLOT, CallPlan::ReturnSlot); SAME(LR_HIDDEN_THIS, CallPlan::This); SAME(LR_HIDDEN_VTT, CallPlan::Vtt);
SAME(LR_HIDDEN_MOST_DERIVED, CallPlan::MostDerived); SAME(LR_HIDDEN_DELETING_FLAGS, CallPlan::DeletingFlags);
SAME(LR_COMPLETE, StructorVariant::Complete); SAME(LR_BASE, StructorVariant::Base); SAME(LR_DELETING, StructorVariant::Deleting);
SAME(LR_VECTOR_DELETING, StructorVariant::VectorDeleting);
SAME(LR_LLVM_INTEGER, LlvmType::Integer); SAME(LR_LLVM_FLOAT, LlvmType::Float); SAME(LR_LLVM_VECTOR, LlvmType::Vector); SAME(LR_LLVM_POINTER, LlvmType::Pointer);
SAME(LR_LLVM_VALUE, LlvmValue::Value); SAME(LR_LLVM_ADDRESS, LlvmValue::Address); SAME(LR_LLVM_RETURN_SLOT, LlvmValue::ReturnSlot);
SAME(LR_LLVM_THIS, LlvmValue::This); SAME(LR_LLVM_VTT, LlvmValue::Vtt); SAME(LR_LLVM_MOST_DERIVED, LlvmValue::MostDerived);
SAME(LR_LLVM_DELETING_FLAGS, LlvmValue::DeletingFlags); SAME(LR_LLVM_UNUSED, LlvmValue::Unused);
SAME(LR_LLVM_C, LlvmCall::C); SAME(LR_LLVM_SYSV64, LlvmCall::SysV64); SAME(LR_LLVM_WIN64, LlvmCall::Win64); SAME(LR_LLVM_VECTORCALL, LlvmCall::Vectorcall);
SAME(LR_SPECIAL_VTABLE, SpecialKind::Vtable); SAME(LR_SPECIAL_VTT, SpecialKind::Vtt); SAME(LR_SPECIAL_CONSTRUCTION_VTABLE, SpecialKind::ConstructionVtable);
SAME(LR_SPECIAL_VIRTUAL_BASE_TABLE, SpecialKind::VirtualBaseTable); SAME(LR_SPECIAL_BASE_DESCRIPTOR, SpecialKind::BaseDescriptor);
SAME(LR_SPECIAL_BASE_ARRAY, SpecialKind::BaseArray); SAME(LR_SPECIAL_CLASS_HIERARCHY, SpecialKind::ClassHierarchy);
SAME(LR_SPECIAL_OBJECT_LOCATOR, SpecialKind::ObjectLocator); SAME(LR_SPECIAL_TYPE_INFO, SpecialKind::TypeInfo);
SAME(LR_SPECIAL_TYPE_INFO_NAME, SpecialKind::TypeInfoName); SAME(LR_SPECIAL_GUARD, SpecialKind::Guard);
SAME(LR_SPECIAL_REFERENCE_TEMPORARY, SpecialKind::ReferenceTemporary); SAME(LR_SPECIAL_REFERENCE_TEMPORARY_GUARD, SpecialKind::ReferenceTemporaryGuard);
SAME(LR_SPECIAL_THREAD_WRAPPER, SpecialKind::ThreadWrapper); SAME(LR_SPECIAL_THREAD_INIT, SpecialKind::ThreadInit); SAME(LR_SPECIAL_THUNK, SpecialKind::Thunk);
SAME(LR_SPECIAL_VIRTUAL_CALL_THUNK, SpecialKind::VirtualCallThunk); SAME(LR_SPECIAL_PURE_VIRTUAL, SpecialKind::PureVirtual);
SAME(LR_SPECIAL_DELETED_VIRTUAL, SpecialKind::DeletedVirtual);
SAME(LR_STEP_ADD, PointerStep::Add); SAME(LR_STEP_ADD_LOADED, PointerStep::AddLoaded); SAME(LR_STEP_SUB_STORED, PointerStep::SubStored);
SAME(LR_ENTRY_VCALL_OFFSET, VtableEntry::VcallOffset); SAME(LR_ENTRY_VBASE_OFFSET, VtableEntry::VbaseOffset); SAME(LR_ENTRY_OFFSET_TO_TOP, VtableEntry::OffsetToTop);
SAME(LR_ENTRY_TYPE_INFO, VtableEntry::TypeInfo); SAME(LR_ENTRY_FUNCTION, VtableEntry::Function); SAME(LR_ENTRY_PURE, VtableEntry::Pure);
SAME(LR_ENTRY_DELETED, VtableEntry::Deleted); SAME(LR_ENTRY_ZERO, VtableEntry::Zero);
SAME(LR_ROLE_COMPLETE, ObjectRole::Complete); SAME(LR_ROLE_BASE, ObjectRole::Base);
SAME(LR_WAY_CALLS, WrapperItem::Calls); SAME(LR_WAY_DEFINES, WrapperItem::Defines); SAME(LR_WAY_DEFINES_OWN, WrapperItem::DefinesOwn);
SAME(LR_WAY_CALLS_FOR_PART, WrapperItem::CallsForPart);
#undef SAME

void Why::set(const std::string& why) noexcept {
    fixed = nullptr;
    try {
        text = why;
    } catch (...) {
        fixed = "there is a reason, and not enough memory to say it";
    }
}

Why& why_without_session() {
    static thread_local Why why;
    return why;
}

// ---- What C sees of each struct

lr_function_type view(Kept& k, const FunctionType& f) {
    lr_function_type v = {};
    v.id = id(&f);
    v.result = id(f.result);
    k.list(f.params, v.params, v.param_count);
    v.variadic = f.variadic;
    v.is_noexcept = f.is_noexcept;
    v.conv = static_cast<lr_call_conv>(f.conv);
    v.this_quals = f.this_quals;
    v.ref_qual = static_cast<lr_ref_qual>(f.ref_qual);
    return v;
}

lr_type_view view(Kept& k, const Type& t) {
    lr_type_view v = {};
    v.kind = static_cast<lr_type_kind>(t.kind);
    v.element = id(t.element);
    v.count = t.count;
    v.unsized = t.unsized;
    if (t.function) v.function = k.keep(view(k, *t.function));
    v.member_of = id(t.member_of);
    v.record = id(t.record);
    v.enumeration = id(t.enumeration);
    return v;
}

lr_scope_view view(Kept&, const Scope& s) {
    lr_scope_view v = {};
    v.kind = static_cast<lr_scope_kind>(s.kind);
    v.parent = id(s.parent);
    v.name = s.name.c_str();
    v.record = id(s.record);
    v.enumeration = id(s.enumeration);
    v.function = id(s.function);
    return v;
}

lr_template_arg view(Kept& k, const TemplateArg& a) {
    lr_template_arg v = {};
    v.kind = static_cast<lr_template_arg_kind>(a.kind);
    v.type = id(a.type);
    v.value = a.value;
    v.function = id(a.function);
    v.variable = id(a.variable);
    v.name = a.name.c_str();
    v.scope = id(a.scope);
    k.list(a.pack, v.pack, v.pack_count);
    return v;
}

lr_function_view view(Kept& k, const Function& f) {
    lr_function_view v = {};
    v.name = f.name.c_str();
    v.scope = id(f.scope);
    v.kind = static_cast<lr_function_kind>(f.kind);
    v.op = static_cast<lr_operator>(f.op);
    if (f.type) v.type = view(k, *f.type);
    v.extern_c = f.extern_c;
    v.access = static_cast<lr_access>(f.access);
    v.is_virtual = f.is_virtual;
    v.is_pure = f.is_pure;
    v.is_deleted = f.is_deleted;
    v.is_final = f.is_final;
    v.is_inline = f.is_inline;
    v.is_implicit = f.is_implicit;
    v.friend_of = id(f.friend_of);
    v.is_template = f.is_template;
    k.list(f.template_args, v.template_args, v.template_arg_count);
    return v;
}

lr_variable_view view(Kept&, const Variable& o) {
    lr_variable_view v = {};
    v.name = o.name.c_str();
    v.scope = id(o.scope);
    v.type = id(o.type);
    v.extern_c = o.extern_c;
    v.access = static_cast<lr_access>(o.access);
    v.is_thread_local = o.is_thread_local;
    return v;
}

lr_field view(Kept&, const Field& f) {
    lr_field v = {};
    v.name = f.name.c_str();
    v.type = id(f.type);
    v.access = static_cast<lr_access>(f.access);
    v.is_bitfield = f.is_bitfield;
    v.bit_width = f.bit_width;
    return v;
}

lr_base view(Kept&, const Base& b) {
    lr_base v = {};
    v.record = id(b.record);
    v.is_virtual = b.is_virtual;
    v.access = static_cast<lr_access>(b.access);
    return v;
}

lr_record_view view(Kept& k, const Record& r) {
    lr_record_view v = {};
    v.name = r.name.c_str();
    v.scope = id(r.scope);
    v.access = static_cast<lr_access>(r.access);
    v.tag = static_cast<lr_tag>(r.tag);
    v.complete = r.complete;
    v.is_final = r.is_final;
    v.is_template = r.is_template;
    k.list(r.template_args, v.template_args, v.template_arg_count);
    k.list(r.bases, v.bases, v.base_count);
    k.list(r.fields, v.fields, v.field_count);
    k.list(r.methods, v.methods, v.method_count);
    return v;
}

lr_enumeration_view view(Kept&, const Enum& e) {
    lr_enumeration_view v = {};
    v.name = e.name.c_str();
    v.scope = id(e.scope);
    v.access = static_cast<lr_access>(e.access);
    v.scoped = e.scoped;
    v.underlying = id(e.underlying);
    return v;
}

lr_virtual_base view(Kept&, const RecordLayout::VirtualBase& b) { return lr_virtual_base{id(b.record), b.offset}; }

lr_record_layout view(Kept& k, const RecordLayout& l) {
    lr_record_layout v = {};
    v.size = l.size;
    v.align = l.align;
    v.data_size = l.data_size;
    k.same_list(l.field_bit_offsets, v.field_bit_offsets, v.field_count);
    k.same_list(l.base_offsets, v.base_offsets, v.base_count);
    k.list(l.virtual_bases, v.virtual_bases, v.virtual_base_count);
    v.vptr_offset = l.vptr_offset;
    v.vbptr_offset = l.vbptr_offset;
    return v;
}

lr_part view(Kept&, const Part& p) {
    lr_part v = {};
    v.place = static_cast<lr_place>(p.place);
    v.reg_class = static_cast<lr_reg_class>(p.reg_class);
    v.reg = p.reg;
    v.stack_offset = p.stack_offset;
    v.value_offset = p.value_offset;
    v.size = p.size;
    v.extend = static_cast<lr_extend>(p.extend);
    v.extend_to = p.extend_to;
    return v;
}

lr_arg_plan view(Kept& k, const ArgPlan& a) {
    lr_arg_plan v = {};
    v.mode = static_cast<lr_arg_mode>(a.mode);
    k.list(a.parts, v.parts, v.part_count);
    v.temporary_align = a.temporary_align;
    v.temporary_size = a.temporary_size;
    v.callee_destroys = a.callee_destroys;
    return v;
}

lr_hidden_arg view(Kept& k, const CallPlan::HiddenArg& h) { return lr_hidden_arg{static_cast<lr_hidden>(h.what), view(k, h.part)}; }

lr_call_plan view(Kept& k, const CallPlan& p) {
    lr_call_plan v = {};
    k.list(p.hidden, v.hidden, v.hidden_count);
    k.list(p.args, v.args, v.arg_count);
    v.result = view(k, p.result);
    v.returns_this = p.returns_this;
    v.stack_size = p.stack_size;
    v.stack_used = p.stack_used;
    v.stack_align = p.stack_align;
    v.callee_pops = p.callee_pops;
    v.set_vector_count = p.set_vector_count;
    return v;
}

lr_llvm_value view(Kept&, const LlvmValue& l) {
    lr_llvm_value v = {};
    v.what = static_cast<lr_llvm_what>(l.what);
    v.arg = l.arg;
    v.type.kind = static_cast<lr_llvm_kind>(l.type.kind);
    v.type.bits = l.type.bits;
    v.count = l.count;
    v.offset = l.offset;
    v.size = l.size;
    v.align = l.align;
    v.extend = static_cast<lr_extend>(l.extend);
    v.inreg = l.inreg;
    v.sret = l.sret;
    v.byval = l.byval;
    return v;
}

lr_llvm_call view(Kept& k, const LlvmCall& c) {
    lr_llvm_call v = {};
    v.conv = static_cast<lr_llvm_conv>(c.conv);
    k.list(c.params, v.params, v.param_count);
    v.variadic = c.variadic;
    v.fixed = c.fixed;
    k.list(c.result, v.result, v.result_count);
    return v;
}

lr_special_symbol view(Kept& k, const SpecialSymbol& s) {
    lr_special_symbol v = {};
    v.kind = static_cast<lr_special_kind>(s.kind);
    v.record = id(s.record);
    k.list(s.path, v.path, v.path_count);
    v.type = id(s.type);
    v.variable = id(s.variable);
    v.index = s.index;
    v.function = id(s.function);
    v.variant = static_cast<lr_structor_variant>(s.variant);
    v.offset = s.offset;
    v.vcall_offset = s.vcall_offset;
    v.result_offset = s.result_offset;
    v.result_vbase_offset = s.result_vbase_offset;
    v.adjusted_result = id(s.adjusted_result);
    v.vtordisp_offset = s.vtordisp_offset;
    v.unknown = s.unknown;
    v.vbptr_offset = s.vbptr_offset;
    v.vbtable_offset = s.vbtable_offset;
    v.attributes = s.attributes;
    return v;
}

lr_pointer_step view(Kept&, const PointerStep& s) { return lr_pointer_step{static_cast<lr_step_kind>(s.kind), s.offset, s.size, s.field}; }

lr_virtual_call view(Kept& k, const VirtualCall& c) {
    lr_virtual_call v = {};
    k.list(c.to_vptr, v.to_vptr, v.to_vptr_count);
    v.slot = c.slot;
    k.list(c.to_this, v.to_this, v.to_this_count);
    v.flags = c.flags;
    v.this_in_class = c.this_in_class;
    return v;
}

lr_vtable_entry view(Kept& k, const VtableEntry& e) {
    lr_vtable_entry v = {};
    v.id = id(&e);
    v.kind = static_cast<lr_vtable_entry_kind>(e.kind);
    v.offset = e.offset;
    v.value = e.value;
    v.base = id(e.base);
    v.function = id(e.function);
    v.variant = static_cast<lr_structor_variant>(e.variant);
    k.list(e.this_way, v.this_way, v.this_way_count);
    k.list(e.result_way, v.result_way, v.result_way_count);
    v.symbol = view(k, e.symbol);
    return v;
}

lr_vtable view(Kept& k, const Vtable& t) {
    lr_vtable v = {};
    v.vptr_offset = t.vptr_offset;
    v.symbol = view(k, t.symbol);
    v.address_point = t.address_point;
    k.list(t.entries, v.entries, v.entry_count);
    return v;
}

lr_vbtable view(Kept& k, const VbTable& t) {
    lr_vbtable v = {};
    v.vbptr_offset = t.vbptr_offset;
    v.symbol = view(k, t.symbol);
    k.list(t.bases, v.bases, v.base_count);
    k.same_list(t.entries, v.entries, v.entry_count);
    return v;
}

lr_vtordisp view(Kept&, const VtorDisp& d) { return lr_vtordisp{id(d.base), d.offset}; }
lr_vtt_entry view(Kept&, const VttEntry& e) { return lr_vtt_entry{e.construction, e.table}; }
lr_sub_vtt view(Kept&, const SubVtt& s) { return lr_sub_vtt{id(s.base), s.offset, s.first}; }

lr_construction_vtables view(Kept& k, const ConstructionVtables& c) {
    lr_construction_vtables v = {};
    v.base = id(c.base);
    v.offset = c.offset;
    v.symbol = view(k, c.symbol);
    k.list(c.tables, v.tables, v.table_count);
    return v;
}

lr_virtual_tables view(Kept& k, const VirtualTables& t) {
    lr_virtual_tables v = {};
    k.list(t.vtables, v.vtables, v.vtable_count);
    k.list(t.vbtables, v.vbtables, v.vbtable_count);
    k.list(t.vtordisps, v.vtordisps, v.vtordisp_count);
    k.list(t.constructions, v.constructions, v.construction_count);
    k.list(t.vtt, v.vtt, v.vtt_count);
    k.list(t.sub_vtts, v.sub_vtts, v.sub_vtt_count);
    return v;
}

lr_derived_class view(Kept& k, const DerivedClass& d) {
    lr_derived_class v = {};
    v.record = id(d.record);
    k.list(d.functions, v.functions, v.function_count);
    return v;
}

lr_result_layout view(Kept&, const ResultLayout& r) {
    lr_result_layout v = {};
    v.size = r.size;
    v.align = r.align;
    v.state_offset = r.state_offset;
    v.state_size = r.state_size;
    v.value_state = r.value_state;
    v.exception_state = r.exception_state;
    v.other_state = r.other_state;
    v.value_offset = r.value_offset;
    v.text_offset = r.text_offset;
    v.length_offset = r.length_offset;
    return v;
}

lr_wrapper view(Kept& k, const Result<Wrapper>& w) {
    lr_wrapper v = {};
    v.message = "";
    if (!w) {
        v.status = status_of(w.error().code);
        v.message = w.error().message.c_str();
        return v;
    }
    v.function = id(w->function);
    v.defined = id(w->defined);
    v.result = view(k, w->result);
    return v;
}

lr_wrappers view(Kept& k, const Wrappers& w) {
    lr_wrappers v = {};
    v.source = w.source.c_str();
    v.source_length = w.source.size();
    k.list(w.items, v.items, v.item_count);
    return v;
}

namespace {

// Keeps the answer and what C sees of it.
template <class T> auto shown(Kept& k, const Result<T>& r) -> const decltype(view(k, *r))* {
    const T& kept = *k.keep(T(need(r)));
    return k.keep(view(k, kept));
}
const char* text(Kept& k, const Result<std::string>& r) { return k.keep(std::string(need(r)))->c_str(); }

// A declaration, which is looked at once.
template <class View, class Id> const View* looked_at(lr_session* s, const Id* of, const char* what) {
    return address<View>(s, [&] {
        const auto& object = given(behind(of), what);
        const void*& known = s->views[&object];
        if (!known) known = s->answers.keep(view(s->answers, object));
        return static_cast<const View*>(known);
    });
}

StructorVariant given_variant(lr_structor_variant v) { return one_of(v, StructorVariant::VectorDeleting, "variant of a constructor or destructor"); }
FunctionKind given_kind(lr_function_kind k) { return one_of(k, FunctionKind::Literal, "kind of function"); }

std::vector<QualType> given_types(const lr_qual_type* types, size_t count) {
    std::vector<QualType> all;
    for (size_t i = 0; i < count; ++i) all.push_back(given_type((&given(types, "list of types"))[i]));
    return all;
}

const lr_call_plan* shown_plan(lr_session& s, const Result<CallPlan>& r) {
    const CallPlan* const kept = s.answers.keep(CallPlan(need(r)));
    const lr_call_plan* const plan = s.answers.keep(view(s.answers, *kept));
    s.plans[plan] = kept;
    return plan;
}

ResultLayout given_result(const lr_result_layout& v) {
    ResultLayout r;
    r.size = v.size;
    r.align = v.align;
    r.state_offset = v.state_offset;
    r.state_size = v.state_size;
    r.value_state = v.value_state;
    r.exception_state = v.exception_state;
    r.other_state = v.other_state;
    r.value_offset = v.value_offset;
    r.text_offset = v.text_offset;
    r.length_offset = v.length_offset;
    return r;
}

} // namespace
} // namespace linkrule

using namespace linkrule;

// ---- Target and session

lr_status lr_parse_target(const char* name, lr_target* out) {
    return guarded(why_without_session(), [&] {
        const Target t = need(parse_target(&given(name, "name")));
        given(out, "place for the answer");
        out->arch = static_cast<lr_arch>(t.arch);
        out->os = static_cast<lr_os>(t.os);
        out->env = static_cast<lr_env>(t.env);
    });
}

lr_status lr_open(const lr_target* target, lr_session** out) {
    return guarded(why_without_session(), [&] {
        given(out, "place for the answer");
        const unsigned version = given(target, "target").version; // before anything else: with another header nothing behind it is in its place
        if (version != LR_VERSION)
            throw Stop{invalid("the host was compiled with version " + std::to_string(version) + " of linkrule.h, and this library is version " +
                               std::to_string(LR_VERSION) + ": use the header of the library, and LR_TARGET_INIT")};
        Target t;
        t.arch = one_of(target->arch, Arch::RiscV64, "processor");
        t.os = one_of(target->os, OS::Wasi, "system");
        t.env = one_of(target->env, Env::None, "environment");
        t.compiler = one_of(target->compiler, Compiler::AppleClang, "compiler");
        t.compiler_major = target->compiler_major;
        t.compiler_minor = target->compiler_minor;
        t.cxx_std = target->cxx_std;
        t.flags.permissive = one_of(target->permissive, Flag::On, "state of a flag");
        t.accept_unverified = target->accept_unverified;
        *out = new lr_session(need(make_abi(t)));
    });
}

void lr_close(lr_session* session) { delete session; }

void lr_forget(lr_session* session) {
    if (!session) return;
    session->plans.clear();
    session->views.clear();
    session->answers.clear();
}

const char* lr_message(const lr_session* session) {
    const Why& why = session ? session->why : why_without_session();
    return why.fixed ? why.fixed : why.text.c_str();
}

// ---- Declarations

const lr_type_view* lr_type(lr_session* s, const lr_type_id* type) { return looked_at<lr_type_view>(s, type, "type"); }
const lr_record_view* lr_record(lr_session* s, const lr_record_id* record) { return looked_at<lr_record_view>(s, record, "class"); }
const lr_enumeration_view* lr_enumeration(lr_session* s, const lr_enumeration_id* e) { return looked_at<lr_enumeration_view>(s, e, "enumeration"); }
const lr_function_view* lr_function(lr_session* s, const lr_function_id* function) { return looked_at<lr_function_view>(s, function, "function"); }
const lr_variable_view* lr_variable(lr_session* s, const lr_variable_id* variable) { return looked_at<lr_variable_view>(s, variable, "variable"); }
const lr_scope_view* lr_scope(lr_session* s, const lr_scope_id* scope) { return looked_at<lr_scope_view>(s, scope, "scope"); }

const lr_type_id* lr_scalar_type(lr_session* s, lr_type_kind kind) {
    return address<lr_type_id>(s, [&] { return id(s->context.scalar(one_of(kind, TypeKind::LastScalar, "scalar type"))); });
}
const lr_type_id* lr_pointer_type(lr_session* s, lr_qual_type to) {
    return address<lr_type_id>(s, [&] { return id(s->context.pointer(given_type(to))); });
}
const lr_type_id* lr_lvalue_ref_type(lr_session* s, lr_qual_type to) {
    return address<lr_type_id>(s, [&] { return id(s->context.lvalue_ref(given_type(to))); });
}
const lr_type_id* lr_rvalue_ref_type(lr_session* s, lr_qual_type to) {
    return address<lr_type_id>(s, [&] { return id(s->context.rvalue_ref(given_type(to))); });
}
const lr_type_id* lr_array_type(lr_session* s, lr_qual_type of, uint64_t count) {
    return address<lr_type_id>(s, [&] { return id(s->context.array(given_type(of), count)); });
}
const lr_type_id* lr_record_type(lr_session* s, const lr_record_id* record) {
    return address<lr_type_id>(s, [&] { return id(s->context.record(&given(behind(record), "class"))); });
}
const lr_type_id* lr_enumeration_type(lr_session* s, const lr_enumeration_id* e) {
    return address<lr_type_id>(s, [&] { return id(s->context.enumeration(&given(behind(e), "enumeration"))); });
}
const lr_type_id* lr_function_type_of(lr_session* s, const lr_function_type* signature) {
    return address<lr_type_id>(s, [&] {
        const lr_function_type& from = given(signature, "signature");
        FunctionType f;
        f.result = given_type(from.result);
        f.params = given_types(from.params, from.param_count);
        f.variadic = from.variadic;
        f.is_noexcept = from.is_noexcept;
        f.conv = one_of(from.conv, CallConv::Win64, "calling convention");
        f.this_quals = from.this_quals;
        f.ref_qual = one_of(from.ref_qual, RefQual::RValue, "qualifier");
        return id(s->context.function(f));
    });
}

lr_status lr_type_name(lr_session* s, lr_qual_type type, const char** out) {
    return answer(s, out, [&] { return text(s->answers, type_name(given_type(type))); });
}
bool lr_char_is_signed(const lr_session* s) { return s && s->session.abi().facts.char_signed; }

// ---- Layout

lr_status lr_layout_of(lr_session* s, lr_qual_type type, lr_size_align* out) {
    return answer(s, out, [&] {
        const SizeAlign l = need(layout_of(s->session, given_type(type)));
        return lr_size_align{l.size, l.align};
    });
}
lr_status lr_record_layout_of(lr_session* s, const lr_record_id* record, const lr_record_layout** out) {
    return answer(s, out, [&] { return shown(s->answers, record_layout(s->session, given(behind(record), "class"))); });
}

// ---- Calls

lr_status lr_function_call_plan(lr_session* s, const lr_function_id* function, lr_structor_variant variant, const lr_qual_type* variadic,
                                size_t variadic_count, const lr_call_plan** out) {
    return answer(s, out, [&] {
        return shown_plan(*s, call_plan(s->session, given(behind(function), "function"), given_variant(variant), given_types(variadic, variadic_count)));
    });
}
lr_status lr_type_call_plan(lr_session* s, const lr_function_type_id* type, const lr_record_id* self, const lr_qual_type* variadic,
                            size_t variadic_count, const lr_call_plan** out) {
    return answer(s, out, [&] {
        return shown_plan(*s, call_plan(s->session, given(behind(type), "function type"), behind(self), given_types(variadic, variadic_count)));
    });
}
lr_status lr_llvm_call_of(lr_session* s, const lr_function_type_id* type, const lr_call_plan* plan, const lr_llvm_call** out) {
    return answer(s, out, [&] {
        const auto known = s->plans.find(plan);
        if (known == s->plans.end()) throw Stop{invalid("the plan is none of this session")};
        return shown(s->answers, llvm_call(s->session, given(behind(type), "function type"), *known->second));
    });
}

// ---- Names

lr_status lr_function_symbol(lr_session* s, const lr_function_id* function, lr_structor_variant variant, const char** out) {
    return answer(s, out, [&] { return text(s->answers, symbol_name(s->session, given(behind(function), "function"), given_variant(variant))); });
}
lr_status lr_variable_symbol(lr_session* s, const lr_variable_id* variable, const char** out) {
    return answer(s, out, [&] { return text(s->answers, symbol_name(s->session, given(behind(variable), "variable"))); });
}

// ---- Virtual functions

lr_status lr_virtual_call_of(lr_session* s, const lr_record_id* record, const lr_function_id* function, lr_structor_variant variant,
                             const lr_virtual_call** out) {
    return answer(s, out, [&] { // without a function: the destructor that nobody wrote
        return shown(s->answers, virtual_call(s->session, given(behind(record), "class"), behind(function), given_variant(variant)));
    });
}
lr_status lr_virtual_tables_of(lr_session* s, const lr_record_id* record, const lr_virtual_tables** out) {
    return answer(s, out, [&] { return shown(s->answers, virtual_tables(s->session, given(behind(record), "class"))); });
}
lr_status lr_vtable_entry_symbol(lr_session* s, const lr_vtable_entry_id* entry, const char** out) {
    return answer(s, out, [&] { return text(s->answers, symbol_name(s->session, given(behind(entry), "entry"))); });
}
lr_status lr_derived_class_of(lr_session* s, const char* name, const lr_record_id* base, const lr_function_id* const* functions,
                              size_t function_count, const lr_derived_class** out) {
    return answer(s, out, [&] {
        std::vector<const Function*> asked;
        for (size_t i = 0; i < function_count; ++i) asked.push_back(behind((&given(functions, "list of functions"))[i]));
        return shown(s->answers, derived_class(s->session, s->context, &given(name, "name"), given(behind(base), "class"), asked));
    });
}

// ---- Constructors and destructors

lr_status lr_structor_call_of(lr_session* s, const lr_record_id* record, lr_function_kind kind, lr_object_role role, lr_structor_call* out) {
    return answer(s, out, [&] {
        const StructorCall c = need(structor_call(s->session, given(behind(record), "class"), given_kind(kind), one_of(role, ObjectRole::Base, "role")));
        return lr_structor_call{static_cast<lr_structor_variant>(c.variant), c.this_offset, c.most_derived, c.leaves_virtual_bases};
    });
}
lr_status lr_unwritten_structor(lr_session* s, const lr_record_id* record, lr_function_kind kind, const lr_function_id** out) {
    return answer(s, out, [&] { return id(need(unwritten_structor(s->session, s->context, given(behind(record), "class"), given_kind(kind)))); });
}

// ---- Wrappers

lr_status lr_write_wrappers(lr_session* s, const lr_wrapper_request* request, const lr_wrappers** out) {
    return answer(s, out, [&] {
        const lr_wrapper_request& r = given(request, "request");
        std::vector<ResultLayout> results(r.item_count); // the items hold their addresses
        std::vector<WrapperItem> items;
        for (size_t i = 0; i < r.item_count; ++i) {
            const lr_wrapper_item& from = (&given(r.items, "list of items"))[i];
            WrapperItem item(behind(from.function));
            item.variable = behind(from.variable);
            item.way = one_of(from.way, WrapperItem::CallsForPart, "way to wrap");
            if (from.result) {
                results[i] = given_result(*from.result);
                item.result = &results[i];
            }
            items.push_back(item);
        }
        return shown(s->made, write_wrappers(s->session, s->context, &given(r.unit, "unit"), given_texts(r.includes, r.include_count), items,
                                             r.error ? r.error : "::std::runtime_error"));
    });
}

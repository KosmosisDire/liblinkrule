// The C interface. Each function asks one public C++ function and shows its answer. A decision about a target, a compiler or a kind of type
// belongs into the C++ function, never here.
#include "c_api.hpp"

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
SAME(LR_QUESTION_SCALARS, Question::Scalars); SAME(LR_QUESTION_LAYOUT, Question::Layout); SAME(LR_QUESTION_CALLS, Question::Calls);
SAME(LR_QUESTION_LIFETIME, Question::Lifetime); SAME(LR_QUESTION_LLVM_VIEWS, Question::LlvmViews); SAME(LR_QUESTION_NAMES, Question::Names);
SAME(LR_QUESTION_SPECIAL_NAMES, Question::SpecialNames); SAME(LR_QUESTION_VIRTUAL_TABLES, Question::VirtualTables);
SAME(LR_QUESTION_VIRTUAL_CALLS, Question::VirtualCalls); SAME(LR_QUESTION_TYPE_INFO, Question::TypeInfo);
SAME(LR_QUESTION_MEMBER_POINTERS, Question::MemberPointers); SAME(LR_QUESTION_MEMBER_POINTER_USE, Question::MemberPointerUse);
SAME(LR_SEEN_NEVER, Seen::Never); SAME(LR_SEEN_COMPILED, Seen::Compiled); SAME(LR_SEEN_RAN, Seen::Ran);
SAME(LR_MEMBER_ABSENT, RecordTraits::Member::Absent); SAME(LR_MEMBER_DELETED, RecordTraits::Member::Deleted); SAME(LR_MEMBER_USABLE, RecordTraits::Member::Usable);
SAME(LR_MEMBER_POINTER_FUNCTION, MemberPointerField::Function); SAME(LR_MEMBER_POINTER_OFFSET, MemberPointerField::Offset);
SAME(LR_MEMBER_POINTER_VBPTR_OFFSET, MemberPointerField::VbptrOffset); SAME(LR_MEMBER_POINTER_VBTABLE_OFFSET, MemberPointerField::VbtableOffset);
SAME(LR_LINKING_SHARED, Linking::Shared); SAME(LR_LINKING_INTERNAL, Linking::Internal); SAME(LR_LINKING_RUNTIME, Linking::Runtime);
SAME(LR_TYPE_INFO_VTABLE, TypeInfoField::Vtable); SAME(LR_TYPE_INFO_NAME, TypeInfoField::Name); SAME(LR_TYPE_INFO_FLAGS, TypeInfoField::Flags);
SAME(LR_TYPE_INFO_BASE_COUNT, TypeInfoField::BaseCount); SAME(LR_TYPE_INFO_BASE_TYPE, TypeInfoField::BaseType);
SAME(LR_TYPE_INFO_BASE_OFFSET, TypeInfoField::BaseOffset); SAME(LR_TYPE_INFO_POINTEE, TypeInfoField::Pointee);
SAME(LR_TYPE_INFO_MEMBER_OF, TypeInfoField::MemberOf); SAME(LR_TYPE_INFO_SPARE, TypeInfoField::Spare); SAME(LR_TYPE_INFO_SIGNATURE, TypeInfoField::Signature);
SAME(LR_TYPE_INFO_TABLE_OFFSET, TypeInfoField::TableOffset); SAME(LR_TYPE_INFO_VTORDISP, TypeInfoField::VtorDisp); SAME(LR_TYPE_INFO_TYPE, TypeInfoField::Type);
SAME(LR_TYPE_INFO_HIERARCHY, TypeInfoField::Hierarchy); SAME(LR_TYPE_INFO_SELF, TypeInfoField::Self);
SAME(LR_TYPE_INFO_HIERARCHY_FLAGS, TypeInfoField::HierarchyFlags); SAME(LR_TYPE_INFO_BASES, TypeInfoField::Bases);
SAME(LR_TYPE_INFO_DESCRIPTOR, TypeInfoField::Descriptor); SAME(LR_TYPE_INFO_CONTAINED_BASES, TypeInfoField::ContainedBases);
SAME(LR_TYPE_INFO_OFFSET_IN_BASE, TypeInfoField::OffsetInBase); SAME(LR_TYPE_INFO_VBPTR_OFFSET, TypeInfoField::VbptrOffset);
SAME(LR_TYPE_INFO_VBTABLE_OFFSET, TypeInfoField::VbtableOffset); SAME(LR_TYPE_INFO_ATTRIBUTES, TypeInfoField::Attributes);
SAME(LR_FORM_NUMBER, TypeInfoField::Number); SAME(LR_FORM_ADDRESS, TypeInfoField::Address); SAME(LR_FORM_IMAGE_RELATIVE, TypeInfoField::ImageRelative);
SAME(LR_VALUE_UNKNOWN, Value::Unknown); SAME(LR_VALUE_INTEGER, Value::Integer); SAME(LR_VALUE_FLOATING, Value::Floating); SAME(LR_VALUE_STRING, Value::String);
SAME(LR_VALUE_ADDRESS, Value::Address);
SAME(LR_DECLARATION_CLASS, Declaration::Class); SAME(LR_DECLARATION_ENUMERATION, Declaration::Enumeration); SAME(LR_DECLARATION_TYPEDEF, Declaration::Typedef);
SAME(LR_DECLARATION_FUNCTION, Declaration::Function); SAME(LR_DECLARATION_VARIABLE, Declaration::Variable); SAME(LR_DECLARATION_TEMPLATE, Declaration::Template);
SAME(LR_DECLARATION_OTHER, Declaration::Other);
SAME(LR_SYMBOL_IN_LIBRARY, Symbol::InLibrary); SAME(LR_SYMBOL_IN_USERS, Symbol::InUsers); SAME(LR_SYMBOL_IN_EVERYBODY, Symbol::InEverybody); SAME(LR_SYMBOL_IN_EACH_FILE, Symbol::InEachFile);
SAME(LR_SYMBOL_IN_NOBODY, Symbol::InNobody);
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
    v.symbol = static_cast<lr_symbol>(f.symbol);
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
    v.symbol = static_cast<lr_symbol>(o.symbol);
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

lr_record_member view(Kept&, const RecordTraits::Member& m) { return lr_record_member{static_cast<lr_member_state>(m.state), m.trivial}; }

lr_record_traits view(Kept& k, const RecordTraits& t) {
    lr_record_traits v = {};
    v.default_ctor = view(k, t.default_ctor);
    v.copy_ctor = view(k, t.copy_ctor);
    v.move_ctor = view(k, t.move_ctor);
    v.copy_assign = view(k, t.copy_assign);
    v.move_assign = view(k, t.move_assign);
    v.dtor = view(k, t.dtor);
    v.empty = t.empty;
    v.polymorphic = t.polymorphic;
    v.dynamic = t.dynamic;
    v.abstract = t.abstract;
    v.standard_layout = t.standard_layout;
    v.trivially_copyable = t.trivially_copyable;
    v.abi_pod = t.abi_pod;
    v.trivial_for_calls = t.trivial_for_calls;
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

lr_member_pointer_field view(Kept&, const MemberPointerField& f) {
    return lr_member_pointer_field{static_cast<lr_member_pointer_field_kind>(f.kind), f.offset, f.size, f.null};
}

lr_member_pointer_layout view(Kept& k, const MemberPointerLayout& l) {
    lr_member_pointer_layout v = {};
    k.list(l.fields, v.fields, v.field_count);
    return v;
}

lr_member_pointer_use view(Kept& k, const MemberPointerUse& u) {
    lr_member_pointer_use v = {};
    v.virtual_field = u.virtual_field;
    k.list(u.way, v.way, v.way_count);
    v.skip_unless = u.skip_unless;
    v.shift = u.shift;
    return v;
}

lr_member_pointer_value view(Kept& k, const MemberPointerValue& p) {
    lr_member_pointer_value v = {};
    v.id = id(&p);
    k.same_list(p.numbers, v.numbers, v.number_count);
    v.function = id(p.function);
    v.thunk = view(k, p.thunk);
    return v;
}

lr_member_pointer_case view(Kept&, const MemberPointerConversion::Case& c) {
    return lr_member_pointer_case{c.from_vbtable_offset, c.add, c.vbptr_offset, c.vbtable_offset};
}

lr_member_pointer_conversion view(Kept& k, const MemberPointerConversion& c) {
    lr_member_pointer_conversion v = {};
    k.list(c.cases, v.cases, v.case_count);
    return v;
}

lr_size_align view(Kept&, const SizeAlign& l) { return lr_size_align{l.size, l.align}; }
lr_structor_call view(Kept&, const StructorCall& c) {
    return lr_structor_call{static_cast<lr_structor_variant>(c.variant), c.this_offset, c.most_derived, c.leaves_virtual_bases};
}
lr_array_cookie view(Kept&, const ArrayCookie& c) { return lr_array_cookie{c.size, c.count_offset, c.element_size_offset}; }
lr_allocation view(Kept&, const Allocation& a) { return lr_allocation{id(a.function), a.fixed_size, a.size_per_element, a.align}; }

lr_type_info_field view(Kept& k, const TypeInfoField& f) {
    lr_type_info_field v = {};
    v.kind = static_cast<lr_type_info_field_kind>(f.kind);
    v.form = static_cast<lr_type_info_form>(f.form);
    v.offset = f.offset;
    v.size = f.size;
    v.value = f.value;
    v.symbol = view(k, f.symbol);
    return v;
}

lr_type_info_object view(Kept& k, const TypeInfoObject& o) {
    lr_type_info_object v = {};
    v.symbol = view(k, o.symbol);
    v.linking = static_cast<lr_linking>(o.linking);
    k.list(o.fields, v.fields, v.field_count);
    v.text = o.text.c_str();
    v.text_length = o.text.size();
    return v;
}

lr_type_info view(Kept& k, const TypeInfo& t) {
    lr_type_info v = {};
    k.list(t.objects, v.objects, v.object_count);
    return v;
}

lr_question view(Kept&, Question q) { return static_cast<lr_question>(q); }

lr_confirmed view(Kept& k, const Confirmed& c) {
    lr_confirmed v = {};
    v.target = c.target;
    v.compiler = static_cast<lr_compiler>(c.compiler);
    v.first = c.first;
    v.last = c.last;
    k.same_list(c.standards, v.standards, v.standard_count);
    k.list(c.ran, v.ran, v.ran_count);
    k.list(c.compiled, v.compiled, v.compiled_count);
    v.permissive = static_cast<lr_flag>(c.flags.permissive);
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

lr_target view(Kept&, const Target& t) {
    lr_target v = LR_TARGET_INIT;
    v.arch = static_cast<lr_arch>(t.arch);
    v.os = static_cast<lr_os>(t.os);
    v.env = static_cast<lr_env>(t.env);
    v.compiler = static_cast<lr_compiler>(t.compiler);
    v.compiler_major = t.compiler_major;
    v.compiler_minor = t.compiler_minor;
    v.cxx_std = t.cxx_std;
    v.permissive = static_cast<lr_flag>(t.flags.permissive);
    v.accept_unverified = t.accept_unverified;
    return v;
}

const lr_headers* shown_headers(lr_session& s, const Result<Headers>& r) {
    const Headers* const kept = s.made.keep(Headers(need(r)));
    const lr_headers* const headers = s.made.keep(view(s.made, *kept));
    s.headers[headers] = kept;
    return headers;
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

SpecialSymbol given_symbol(const lr_special_symbol& v) {
    const auto type = [](lr_qual_type t) { return t.type ? given_type(t) : QualType(); };
    SpecialSymbol s;
    s.kind = one_of(v.kind, SpecialKind::DeletedVirtual, "kind of symbol");
    s.record = behind(v.record);
    for (size_t i = 0; i < v.path_count; ++i) s.path.push_back(&given(behind((&given(v.path, "path"))[i]), "class in the path"));
    s.type = type(v.type);
    s.variable = behind(v.variable);
    s.index = v.index;
    s.function = behind(v.function);
    s.variant = given_variant(v.variant);
    s.offset = v.offset;
    s.vcall_offset = v.vcall_offset;
    s.result_offset = v.result_offset;
    s.result_vbase_offset = v.result_vbase_offset;
    s.adjusted_result = type(v.adjusted_result);
    s.vtordisp_offset = v.vtordisp_offset;
    s.unknown = v.unknown;
    s.vbptr_offset = v.vbptr_offset;
    s.vbtable_offset = v.vbtable_offset;
    s.attributes = v.attributes;
    return s;
}

std::string given_bytes(const void* bytes, size_t size) { return size ? std::string(static_cast<const char*>(&given(static_cast<const char*>(bytes), "bytes")), size) : std::string(); }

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

// ---- What was confirmed

const lr_confirmed* lr_confirmed_rows(size_t* count) {
    const lr_confirmed* rows = nullptr;
    guarded(why_without_session(), [&] {
        struct Table {
            Kept kept;
            const lr_confirmed* rows;
            size_t count;
            Table() { kept.list(confirmed(), rows, count); }
        };
        static const Table table;
        given(count, "place for the count");
        *count = table.count;
        rows = table.rows;
    });
    return rows;
}
lr_status lr_how_seen(lr_session* s, lr_question question, lr_seen* out) {
    return answer(s, out, [&] { return static_cast<lr_seen>(how_seen(s->session.abi().target, one_of(question, Question::MemberPointerUse, "question"))); });
}
lr_status lr_target_name(lr_session* s, const char** out) {
    return answer(s, out, [&] { return text(s->answers, target_name(s->session.abi().target)); });
}
const char* lr_question_name(lr_question question) {
    const char* name = nullptr;
    guarded(why_without_session(), [&] { name = question_name(one_of(question, Question::MemberPointerUse, "question")); });
    return name;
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
const lr_type_id* lr_member_pointer_type(lr_session* s, const lr_record_id* of, lr_qual_type to) {
    return address<lr_type_id>(s, [&] { return id(s->context.member_pointer(&given(behind(of), "class"), given_type(to))); });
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

lr_status lr_same_type(lr_session* s, lr_qual_type a, lr_qual_type b, bool* out) {
    return answer(s, out, [&] { return same_type(given_type(a), given_type(b)); });
}
lr_status lr_same_parameters(lr_session* s, const lr_function_type_id* a, const lr_function_type_id* b, bool* out) {
    return answer(s, out, [&] { return same_parameters(given(behind(a), "function type"), given(behind(b), "function type")); });
}
lr_status lr_type_name(lr_session* s, lr_qual_type type, const char** out) {
    return answer(s, out, [&] { return text(s->answers, type_name(given_type(type))); });
}
bool lr_char_is_signed(const lr_session* s) { return s && s->session.abi().facts.char_signed; }

// ---- Layout

lr_status lr_layout_of(lr_session* s, lr_qual_type type, lr_size_align* out) {
    return answer(s, out, [&] { return view(s->answers, need(layout_of(s->session, given_type(type)))); });
}
lr_status lr_record_layout_of(lr_session* s, const lr_record_id* record, const lr_record_layout** out) {
    return answer(s, out, [&] { return shown(s->answers, record_layout(s->session, given(behind(record), "class"))); });
}

lr_status lr_record_traits_of(lr_session* s, const lr_record_id* record, lr_record_traits* out) {
    return answer(s, out, [&] { return view(s->answers, need(record_traits(s->session, given(behind(record), "class")))); });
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

lr_status lr_special_symbol_name(lr_session* s, const lr_special_symbol* symbol, const char** out) {
    return answer(s, out, [&] { return text(s->answers, symbol_name(s->session, given_symbol(given(symbol, "symbol")))); });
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

// ---- Pointers to members

lr_status lr_member_pointer_layout_of(lr_session* s, lr_qual_type type, const lr_member_pointer_layout** out) {
    return answer(s, out, [&] { return shown(s->answers, member_pointer_layout(s->session, given_type(type))); });
}
lr_status lr_member_pointer_use_of(lr_session* s, lr_qual_type type, const lr_member_pointer_use** out) {
    return answer(s, out, [&] { return shown(s->answers, member_pointer_use(s->session, given_type(type))); });
}
lr_status lr_member_pointer_to_function(lr_session* s, lr_qual_type type, const lr_function_id* function, const lr_member_pointer_value** out) {
    return answer(s, out, [&] { return shown(s->answers, member_pointer_to(s->session, given_type(type), given(behind(function), "function"))); });
}
lr_status lr_member_pointer_to_field(lr_session* s, lr_qual_type type, const lr_record_id* in, uint64_t offset, const lr_member_pointer_value** out) {
    return answer(s, out, [&] { return shown(s->answers, member_pointer_to(s->session, given_type(type), given(behind(in), "class"), offset)); });
}
lr_status lr_member_pointer_symbol(lr_session* s, const lr_member_pointer_value_id* value, const char** out) {
    return answer(s, out, [&] { return text(s->answers, symbol_name(s->session, given(behind(value), "pointer to a member"))); });
}
lr_status lr_member_pointer_conversion_of(lr_session* s, lr_qual_type from, lr_qual_type to, const lr_member_pointer_conversion** out) {
    return answer(s, out, [&] { return shown(s->answers, member_pointer_conversion(s->session, given_type(from), given_type(to))); });
}

// ---- Constructors, destructors and arrays

lr_status lr_structor_call_of(lr_session* s, const lr_record_id* record, lr_function_kind kind, lr_object_role role, lr_structor_call* out) {
    return answer(s, out, [&] {
        return view(s->answers, need(structor_call(s->session, given(behind(record), "class"), given_kind(kind), one_of(role, ObjectRole::Base, "role"))));
    });
}
lr_status lr_unwritten_structor(lr_session* s, const lr_record_id* record, lr_function_kind kind, const lr_function_id** out) {
    return answer(s, out, [&] { return id(need(unwritten_structor(s->session, s->context, given(behind(record), "class"), given_kind(kind)))); });
}

lr_status lr_array_cookie_of(lr_session* s, lr_qual_type element, lr_array_cookie* out) {
    return answer(s, out, [&] { return view(s->answers, need(array_cookie(s->session, given_type(element)))); });
}
lr_status lr_allocation_of(lr_session* s, lr_qual_type type, lr_operator which, const lr_allocation** out) {
    return answer(s, out, [&] { return shown(s->answers, allocation(s->session, given_type(type), one_of(which, Operator::Coawait, "operator"))); });
}

// ---- Type info

lr_status lr_type_info_of(lr_session* s, lr_qual_type type, const lr_type_info** out) {
    return answer(s, out, [&] { return shown(s->answers, type_info_of(s->session, given_type(type))); });
}

// ---- Models

lr_status lr_save_model(lr_session* s, const lr_headers* headers, const void** bytes, size_t* size) {
    return answer(s, bytes, [&] {
        given(size, "place for the size");
        const auto known = s->headers.find(&given(headers, "headers"));
        if (known == s->headers.end()) throw Stop{invalid("these headers are not from this session")};
        const std::string& model = *s->answers.keep(need(save_model(*known->second, s->session.abi().target)));
        *size = model.size();
        return static_cast<const void*>(model.data());
    });
}

lr_status lr_model_target(const void* bytes, size_t size, lr_target* out) {
    return guarded(why_without_session(), [&] {
        given(out, "place for the answer");
        Kept none;
        *out = view(none, need(model_target(given_bytes(bytes, size))));
    });
}

lr_status lr_open_model(lr_session* s, const void* bytes, size_t size, const lr_headers** out) {
    return answer(s, out, [&] { return shown_headers(*s, open_model(s->context, s->session.abi().target, given_bytes(bytes, size))); });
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

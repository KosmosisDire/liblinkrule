/* A host in C: every function of linkrule.h is asked once wrongly, which has to come back as a status with a reason, and where the library can
   read headers once rightly. Target linkrule-c-check. */
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h> /* in front of ours: it has macros with LR_, too */
#endif

#include "linkrule/linkrule.h"

static int failed = 0;

static void expect(int line, const char* what, int right, const char* message) {
    if (right) return;
    ++failed;
    printf("line %d: %s (message: %s)\n", line, what, message);
}
#define HOLDS(what) expect(__LINE__, #what, (what), lr_message(s))
#define FINE(call) expect(__LINE__, #call, (call) == LR_OK && !*lr_message(s), lr_message(s))
/* The status is the one that is wanted, and there is a reason with this word in it. */
#define WRONG(status, word, call) expect(__LINE__, #call, (call) == (status) && strstr(lr_message(s), word) != NULL, lr_message(s))
#define NO_ANSWER(word, call) expect(__LINE__, #call, (call) == NULL && strstr(lr_message(s), word) != NULL, lr_message(s))

static const char code[] =
    "namespace shop {\n"
    "struct Shape { Shape(); virtual ~Shape(); virtual int area(int scale) const = 0; virtual void last() final; int id; void plain(); };\n"
    "struct Point { int x; double y; };\n"
    "struct Made { int& bound; };\n"
    "enum Color { red, green = 7 };\n"
    "extern int counter;\n"
    "struct Held { ~Held(); void* operator new(decltype(sizeof 0) size); int n; };\n"
    "struct Under : Shape { int area(int scale) const override; int depth; };\n"
    "class Safe { struct Key { int n; }; protected: enum Kind { one }; };\n"
    "int printed(const char* format, ...);\n"
    "template <class T> struct Box { T value; };\n"
    "typedef Box<Point*> Boxed;\n"
    "typedef void (*TakesInt)(int);\n"
    "typedef void (*TakesConst)(const int);\n"
    "}\n";

static const lr_declaration* find(const lr_headers* headers, const char* name) {
    size_t i;
    for (i = 0; i < headers->declaration_count; ++i)
        if (strcmp(headers->declarations[i].name, name) == 0) return &headers->declarations[i];
    printf("no declaration %s\n", name);
    ++failed;
    return &headers->declarations[0];
}

/* What needs no declaration. */
static void without_headers(lr_session* s) {
    const lr_qual_type none = {NULL, 0};
    lr_qual_type number, odd;
    lr_function_type signature;
    const lr_call_plan* plan = NULL;
    const lr_llvm_call* llvm = NULL;
    const lr_type_view* view;
    const lr_wrappers* wrappers = NULL;
    const lr_record_layout* layout = NULL;
    const lr_virtual_call* call = NULL;
    const lr_virtual_tables* tables = NULL;
    const lr_derived_class* derived = NULL;
    const lr_function_id* function = NULL;
    lr_structor_call structor;
    lr_size_align size;
    lr_wrapper_request wrap;
    lr_wrapper_item item;
    lr_special_symbol special = LR_SPECIAL_SYMBOL_INIT;
    lr_record_traits traits;
    lr_array_cookie cookie;
    lr_seen seen;
    const lr_allocation* memory = NULL;
    const lr_type_info* info = NULL;
    const lr_member_pointer_layout* pointer = NULL;
    const lr_member_pointer_use* use = NULL;
    const lr_member_pointer_value* value = NULL;
    const lr_member_pointer_conversion* conversion = NULL;
    const lr_confirmed* rows;
    size_t i, count = 0, known = 0;
    bool same = false;
    const char* text = "kept";

    number.type = lr_scalar_type(s, LR_TYPE_LONG);
    number.quals = LR_QUAL_CONST;
    FINE(lr_layout_of(s, number, &size));
    HOLDS(size.size == 8 && size.align == 8);
    FINE(lr_type_name(s, number, &text));
    HOLDS(strcmp(text, "long const") == 0);
    HOLDS(lr_scalar_type(s, LR_TYPE_LONG) == number.type);
    WRONG(LR_INVALID_INPUT, "no type", lr_same_type(s, number, none, &same));
    WRONG(LR_INVALID_INPUT, "no function type", lr_same_parameters(s, NULL, NULL, &same));
    HOLDS(lr_char_is_signed(s));

    text = "kept";
    WRONG(LR_INVALID_INPUT, "no type", lr_layout_of(s, none, &size));
    WRONG(LR_INVALID_INPUT, "no type", lr_type_name(s, none, &text));
    HOLDS(strcmp(text, "kept") == 0); /* an error writes nothing */
    WRONG(LR_INVALID_INPUT, "no place", lr_type_name(s, number, NULL));
    odd = number;
    odd.quals = 64;
    WRONG(LR_INVALID_INPUT, "qualifiers", lr_type_name(s, odd, &text));
    FINE(lr_type_name(s, number, &text)); /* and the next one has no reason any more */

    NO_ANSWER("scalar", lr_scalar_type(s, LR_TYPE_POINTER));
    NO_ANSWER("no type", lr_pointer_type(s, none));
    NO_ANSWER("no type", lr_lvalue_ref_type(s, none));
    NO_ANSWER("no type", lr_rvalue_ref_type(s, none));
    NO_ANSWER("no type", lr_array_type(s, none, 3));
    NO_ANSWER("no class", lr_record_type(s, NULL));
    NO_ANSWER("no enumeration", lr_enumeration_type(s, NULL));
    NO_ANSWER("no class", lr_member_pointer_type(s, NULL, number));
    NO_ANSWER("no signature", lr_function_type_of(s, NULL));
    NO_ANSWER("no type", lr_type(s, NULL));
    NO_ANSWER("no class", lr_record(s, NULL));
    NO_ANSWER("no enumeration", lr_enumeration(s, NULL));
    NO_ANSWER("no function", lr_function(s, NULL));
    NO_ANSWER("no variable", lr_variable(s, NULL));
    NO_ANSWER("no scope", lr_scope(s, NULL));
    view = lr_type(s, lr_array_type(s, number, 3));
    HOLDS(view->kind == LR_TYPE_ARRAY && view->count == 3 && view->element.type == number.type && view->element.quals == LR_QUAL_CONST);

    memset(&signature, 0, sizeof signature);
    signature.result.type = lr_scalar_type(s, LR_TYPE_DOUBLE);
    signature.params = &number;
    signature.param_count = 1;
    view = lr_type(s, lr_function_type_of(s, &signature));
    HOLDS(view->function != NULL && view->function->param_count == 1 && view->function->params[0].type == number.type);
    FINE(lr_type_call_plan(s, view->function->id, NULL, NULL, 0, &plan));
    HOLDS(plan->arg_count == 1 && plan->args[0].part_count == 1 && plan->args[0].parts[0].place == LR_PLACE_REGISTER && plan->args[0].parts[0].reg == 7);
    HOLDS(plan->result.part_count == 1 && plan->result.parts[0].reg_class == LR_REG_FLOAT);
    FINE(lr_llvm_call_of(s, view->function->id, plan, &llvm));
    HOLDS(llvm->param_count == 1 && llvm->params[0].type.kind == LR_LLVM_INTEGER && llvm->params[0].type.bits == 64 && llvm->result_count == 1);
    WRONG(LR_INVALID_INPUT, "no function type", lr_type_call_plan(s, NULL, NULL, NULL, 0, &plan));
    WRONG(LR_INVALID_INPUT, "no list", lr_type_call_plan(s, view->function->id, NULL, NULL, 2, &plan));
    WRONG(LR_INVALID_INPUT, "no function type", lr_llvm_call_of(s, NULL, plan, &llvm));
    WRONG(LR_INVALID_INPUT, "none of this session", lr_llvm_call_of(s, view->function->id, NULL, &llvm));
    lr_forget(s);
    WRONG(LR_INVALID_INPUT, "none of this session", lr_llvm_call_of(s, lr_type(s, lr_function_type_of(s, &signature))->function->id, plan, &llvm));

    WRONG(LR_INVALID_INPUT, "no class", lr_record_layout_of(s, NULL, &layout));
    WRONG(LR_INVALID_INPUT, "no function", lr_function_call_plan(s, NULL, LR_COMPLETE, NULL, 0, &plan));
    WRONG(LR_INVALID_INPUT, "no function", lr_function_symbol(s, NULL, LR_COMPLETE, &text));
    WRONG(LR_INVALID_INPUT, "no variable", lr_variable_symbol(s, NULL, &text));
    WRONG(LR_INVALID_INPUT, "no class", lr_virtual_call_of(s, NULL, NULL, LR_COMPLETE, &call));
    WRONG(LR_INVALID_INPUT, "no class", lr_virtual_tables_of(s, NULL, &tables));
    WRONG(LR_INVALID_INPUT, "no entry", lr_vtable_entry_symbol(s, NULL, &text));
    WRONG(LR_INVALID_INPUT, "no class", lr_derived_class_of(s, "Own", NULL, NULL, 0, &derived));
    WRONG(LR_INVALID_INPUT, "no class", lr_structor_call_of(s, NULL, LR_FUNCTION_DESTRUCTOR, LR_ROLE_BASE, &structor));
    WRONG(LR_INVALID_INPUT, "no class", lr_unwritten_structor(s, NULL, LR_FUNCTION_DESTRUCTOR, &function));

    WRONG(LR_INVALID_INPUT, "no class", lr_record_traits_of(s, NULL, &traits));
    WRONG(LR_INVALID_INPUT, "no symbol", lr_special_symbol_name(s, NULL, &text));
    special.kind = (lr_special_kind)99;
    WRONG(LR_INVALID_INPUT, "kind of symbol", lr_special_symbol_name(s, &special, &text));
    special.kind = LR_SPECIAL_TYPE_INFO;
    special.path_count = 1;
    WRONG(LR_INVALID_INPUT, "no path", lr_special_symbol_name(s, &special, &text));
    special.path_count = 0;
    special.type = number;
    FINE(lr_special_symbol_name(s, &special, &text));
    HOLDS(strcmp(text, "_ZTIl") == 0);
    FINE(lr_array_cookie_of(s, number, &cookie));
    HOLDS(cookie.size == 0 && cookie.count_offset == -1);
    WRONG(LR_INVALID_INPUT, "no type", lr_array_cookie_of(s, none, &cookie));
    FINE(lr_allocation_of(s, number, LR_OP_DELETE, &memory));
    HOLDS(lr_function(s, memory->function)->op == LR_OP_DELETE);
    WRONG(LR_INVALID_INPUT, "operator", lr_allocation_of(s, number, (lr_operator)99, &memory));
    FINE(lr_allocation_of(s, number, LR_OP_NEW, &memory)); /* its size_t has an id of its own */
    odd.type = lr_scalar_type(s, LR_TYPE_ULONG);
    odd.quals = 0;
    FINE(lr_same_type(s, lr_function(s, memory->function)->type.params[0], odd, &same));
    HOLDS(same);
    FINE(lr_same_type(s, number, odd, &same));
    HOLDS(!same);
    WRONG(LR_INVALID_INPUT, "", lr_allocation_of(s, number, LR_OP_PLUS, &memory));
    FINE(lr_type_info_of(s, number, &info));
    HOLDS(info->object_count > 0 && info->objects[0].linking == LR_LINKING_RUNTIME && info->objects[0].symbol.kind == LR_SPECIAL_TYPE_INFO);
    WRONG(LR_INVALID_INPUT, "no type", lr_type_info_of(s, none, &info));
    WRONG(LR_INVALID_INPUT, "", lr_member_pointer_layout_of(s, number, &pointer));
    WRONG(LR_INVALID_INPUT, "", lr_member_pointer_use_of(s, number, &use));
    WRONG(LR_INVALID_INPUT, "no function", lr_member_pointer_to_function(s, number, NULL, &value));
    WRONG(LR_INVALID_INPUT, "no class", lr_member_pointer_to_field(s, number, NULL, 0, &value));
    WRONG(LR_INVALID_INPUT, "no pointer", lr_member_pointer_symbol(s, NULL, &text));
    WRONG(LR_INVALID_INPUT, "", lr_member_pointer_conversion_of(s, number, number, &conversion));

    FINE(lr_target_name(s, &text));
    HOLDS(strcmp(text, "x86_64-linux-gnu") == 0);
    FINE(lr_how_seen(s, LR_QUESTION_CALLS, &seen));
    HOLDS(seen == LR_SEEN_RAN);
    WRONG(LR_INVALID_INPUT, "question", lr_how_seen(s, (lr_question)99, &seen));
    HOLDS(strcmp(lr_question_name(LR_QUESTION_CALLS), "function calls") == 0);
    HOLDS(lr_question_name((lr_question)-1) == NULL && *lr_message(NULL));
    rows = lr_confirmed_rows(&count);
    HOLDS(rows != NULL && count > 1 && rows == lr_confirmed_rows(&count));
    for (i = 0; i < count; ++i) known += strcmp(rows[i].target, text) == 0 && rows[i].compiler == LR_COMPILER_GCC && rows[i].first <= 13 && rows[i].last >= 13 && rows[i].ran_count && rows[i].standard_count;
    HOLDS(known > 0);
    HOLDS(lr_confirmed_rows(NULL) == NULL && strstr(lr_message(NULL), "no place") != NULL);

    WRONG(LR_INVALID_INPUT, "no request", lr_write_wrappers(s, NULL, &wrappers));
    memset(&wrap, 0, sizeof wrap);
    WRONG(LR_INVALID_INPUT, "no unit", lr_write_wrappers(s, &wrap, &wrappers));
    wrap.unit = "not a word";
    WRONG(LR_INVALID_INPUT, "identifier", lr_write_wrappers(s, &wrap, &wrappers));
    wrap.unit = "own";
    wrap.include_count = 1;
    WRONG(LR_INVALID_INPUT, "no list", lr_write_wrappers(s, &wrap, &wrappers));
    wrap.include_count = 0;
    memset(&item, 0, sizeof item);
    wrap.items = &item;
    wrap.item_count = 1;
    for (int way = 0; way < 2; ++way) { /* nothing, to call and to implement */
        item.way = way ? LR_WAY_DEFINES : LR_WAY_CALLS;
        FINE(lr_write_wrappers(s, &wrap, &wrappers)); /* one that cannot be written stops no other */
        HOLDS(wrappers->item_count == 1 && wrappers->items[0].status == LR_INVALID_INPUT && *wrappers->items[0].message && !wrappers->items[0].function);
    }
}

/* Traits, memory, type info and pointers to members. */
static void more_with_headers(lr_session* s, const lr_headers* h) {
    const lr_record_id* shape = find(h, "shop::Shape")->record;
    const lr_record_id* point = find(h, "shop::Point")->record;
    const lr_record_id* under = find(h, "shop::Under")->record;
    const lr_function_id* plain = find(h, "shop::Shape::plain")->function;
    lr_special_symbol special = LR_SPECIAL_SYMBOL_INIT;
    lr_record_traits traits;
    lr_array_cookie cookie;
    lr_qual_type held, number, to_field, to_function, to_under;
    const lr_allocation* memory = NULL;
    const lr_type_info* info = NULL;
    const lr_member_pointer_layout* pointer = NULL;
    const lr_member_pointer_use* use = NULL;
    const lr_member_pointer_value* value = NULL;
    const lr_member_pointer_conversion* conversion = NULL;
    const char* text = NULL;

    FINE(lr_record_traits_of(s, shape, &traits));
    HOLDS(traits.abstract && traits.polymorphic && !traits.trivial_for_calls && traits.dtor.state == LR_MEMBER_USABLE && !traits.dtor.trivial);
    FINE(lr_record_traits_of(s, point, &traits));
    HOLDS(!traits.abstract && traits.trivial_for_calls && traits.standard_layout && traits.copy_ctor.trivial);

    special.record = shape;
    FINE(lr_special_symbol_name(s, &special, &text));
    HOLDS(strcmp(text, "_ZTVN4shop5ShapeE") == 0);
    special.kind = LR_SPECIAL_THUNK;
    special.function = find(h, "shop::Under::area")->function;
    special.offset = -16;
    FINE(lr_special_symbol_name(s, &special, &text));
    HOLDS(strcmp(text, "_ZThn16_NK4shop5Under4areaEi") == 0);

    held.type = lr_record_type(s, find(h, "shop::Held")->record);
    held.quals = 0;
    FINE(lr_array_cookie_of(s, held, &cookie));
    HOLDS(cookie.size == 8 && cookie.count_offset == 0 && cookie.element_size_offset == -1);
    FINE(lr_allocation_of(s, held, LR_OP_NEW, &memory));
    HOLDS(memory->function == find(h, "shop::Held::operator new")->function && memory->fixed_size + memory->size_per_element == 4);

    held.type = lr_record_type(s, under);
    FINE(lr_type_info_of(s, held, &info));
    HOLDS(strcmp(info->objects[0].fields[0].symbol.record ? lr_record(s, info->objects[0].fields[0].symbol.record)->name : "", "__si_class_type_info") == 0);
    HOLDS(strcmp(info->objects[1].text, "N4shop5UnderE") == 0 && info->objects[1].text_length == 13);

    number.type = lr_scalar_type(s, LR_TYPE_INT);
    number.quals = 0;
    to_field = to_function = to_under = number;
    to_field.type = lr_member_pointer_type(s, shape, number);
    to_under.type = lr_member_pointer_type(s, under, number);
    FINE(lr_member_pointer_layout_of(s, to_field, &pointer));
    HOLDS(pointer->field_count == 1 && pointer->fields[0].kind == LR_MEMBER_POINTER_OFFSET && pointer->fields[0].size == 8 && pointer->fields[0].null == -1);
    FINE(lr_member_pointer_to_field(s, to_field, shape, 8, &value));
    HOLDS(value->number_count == 1 && value->numbers[0] == 8 && value->function == NULL);
    WRONG(LR_INVALID_INPUT, "", lr_member_pointer_symbol(s, value->id, &text)); /* a number, no address */
    FINE(lr_member_pointer_conversion_of(s, to_field, to_under, &conversion));
    HOLDS(conversion->case_count == 1 && conversion->cases[0].add == 0);
    held.type = lr_function_type_of(s, &lr_function(s, plain)->type);
    to_function.type = lr_member_pointer_type(s, shape, held);
    FINE(lr_member_pointer_use_of(s, to_function, &use));
    HOLDS(use->virtual_field == 0 && use->skip_unless == -1 && use->way_count == 1 && use->way[0].field == 1);
    FINE(lr_member_pointer_to_function(s, to_function, plain, &value));
    HOLDS(value->number_count == 2 && value->function == plain);
    FINE(lr_member_pointer_symbol(s, value->id, &text));
    HOLDS(strcmp(text, "_ZN4shop5Shape5plainEv") == 0);
}

static void with_headers(lr_session* s, const lr_headers* h) {
    const lr_record_id* shape = find(h, "shop::Shape")->record;
    const lr_record_id* point = find(h, "shop::Point")->record;
    const lr_function_id* area = find(h, "shop::Shape::area")->function;
    const lr_function_id* last = find(h, "shop::Shape::last")->function;
    const lr_function_id* plain = find(h, "shop::Shape::plain")->function;
    const lr_function_id* printed = find(h, "shop::printed")->function;
    const lr_declaration* color = find(h, "shop::Color");
    const lr_function_id* asked[2];
    const lr_record_layout* layout = NULL;
    const lr_call_plan* plan = NULL;
    const lr_virtual_call* call = NULL;
    const lr_virtual_tables* tables = NULL;
    const lr_derived_class* derived = NULL;
    const lr_function_id* function = NULL;
    const lr_record_view* box;
    lr_structor_call structor;
    lr_qual_type number, takes_int, takes_const;
    const char* text = NULL;
    size_t i, own = 0;
    bool same = false;

    FINE(lr_record_layout_of(s, point, &layout));
    HOLDS(layout->size == 16 && layout->field_count == 2 && layout->field_bit_offsets[1] == 64);
    HOLDS(lr_record(s, point)->field_count == 2 && strcmp(lr_record(s, point)->fields[1].name, "y") == 0);
    HOLDS(lr_scope(s, lr_record(s, point)->scope)->kind == LR_SCOPE_NAMESPACE && strcmp(lr_scope(s, lr_record(s, point)->scope)->name, "shop") == 0);
    HOLDS(color->constant_count == 2 && color->constants[1].value == 7 && strcmp(lr_enumeration(s, color->enumeration)->name, "Color") == 0);
    HOLDS(lr_record(s, point)->access == LR_ACCESS_PUBLIC && lr_record(s, find(h, "shop::Safe::Key")->record)->access == LR_ACCESS_PRIVATE);
    HOLDS(lr_enumeration(s, find(h, "shop::Safe::Kind")->enumeration)->access == LR_ACCESS_PROTECTED);
    FINE(lr_variable_symbol(s, find(h, "shop::counter")->variable, &text));
    HOLDS(strcmp(text, "_ZN4shop7counterE") == 0);
    box = lr_record(s, lr_type(s, find(h, "shop::Boxed")->type.type)->record);
    HOLDS(box->is_template && box->template_arg_count == 1 && lr_type(s, box->template_args[0].type.type)->kind == LR_TYPE_POINTER);

    takes_int = lr_type(s, find(h, "shop::TakesInt")->type.type)->element;
    takes_const = lr_type(s, find(h, "shop::TakesConst")->type.type)->element;
    HOLDS(takes_int.type != takes_const.type);
    FINE(lr_same_type(s, takes_int, takes_const, &same));
    HOLDS(same);
    same = false;
    FINE(lr_same_parameters(s, lr_type(s, takes_int.type)->function->id, lr_type(s, takes_const.type)->function->id, &same));
    HOLDS(same);

    FINE(lr_function_symbol(s, area, LR_COMPLETE, &text));
    HOLDS(strcmp(text, "_ZNK4shop5Shape4areaEi") == 0);
    WRONG(LR_INVALID_INPUT, "variant", lr_function_symbol(s, area, (lr_structor_variant)9, &text));
    FINE(lr_function_call_plan(s, area, LR_COMPLETE, NULL, 0, &plan));
    HOLDS(plan->hidden_count == 1 && plan->hidden[0].what == LR_HIDDEN_THIS && plan->hidden[0].part.reg == 7);
    number.type = lr_scalar_type(s, LR_TYPE_DOUBLE);
    number.quals = 0;
    FINE(lr_function_call_plan(s, printed, LR_COMPLETE, &number, 1, &plan));
    HOLDS(plan->arg_count == 2 && plan->set_vector_count);
    FINE(lr_virtual_call_of(s, shape, area, LR_COMPLETE, &call));
    HOLDS(call->slot == 16);
    WRONG(LR_INVALID_INPUT, "", lr_virtual_call_of(s, shape, plain, LR_COMPLETE, &call));

    FINE(lr_structor_call_of(s, shape, LR_FUNCTION_DESTRUCTOR, LR_ROLE_BASE, &structor));
    HOLDS(structor.variant == LR_BASE);
    WRONG(LR_INVALID_INPUT, "abstract", lr_structor_call_of(s, shape, LR_FUNCTION_DESTRUCTOR, LR_ROLE_COMPLETE, &structor));
    WRONG(LR_INVALID_INPUT, "kind", lr_structor_call_of(s, shape, (lr_function_kind)99, LR_ROLE_BASE, &structor));
    FINE(lr_unwritten_structor(s, point, LR_FUNCTION_CONSTRUCTOR, &function));
    HOLDS(lr_scope(s, lr_function(s, function)->scope)->record == point);
    WRONG(LR_INVALID_INPUT, "is written", lr_unwritten_structor(s, shape, LR_FUNCTION_DESTRUCTOR, &function));
    WRONG(LR_INVALID_INPUT, "there is no", lr_unwritten_structor(s, find(h, "shop::Made")->record, LR_FUNCTION_CONSTRUCTOR, &function));
    WRONG(LR_INVALID_INPUT, "only", lr_unwritten_structor(s, point, LR_FUNCTION_METHOD, &function));

    asked[0] = asked[1] = area;
    WRONG(LR_INVALID_INPUT, "twice", lr_derived_class_of(s, "Own", shape, asked, 2, &derived));
    asked[1] = last;
    WRONG(LR_INVALID_INPUT, "final", lr_derived_class_of(s, "Own", shape, asked, 2, &derived));
    asked[1] = plain;
    WRONG(LR_INVALID_INPUT, "not virtual", lr_derived_class_of(s, "Own", shape, asked, 2, &derived));
    asked[1] = NULL;
    WRONG(LR_INVALID_INPUT, "a function is missing", lr_derived_class_of(s, "Own", shape, asked, 2, &derived));
    WRONG(LR_INVALID_INPUT, "no function of", lr_derived_class_of(s, "Own", point, asked, 1, &derived));
    WRONG(LR_INVALID_INPUT, "name", lr_derived_class_of(s, "", shape, asked, 1, &derived));
    WRONG(LR_INVALID_INPUT, "no list", lr_derived_class_of(s, "Own", shape, NULL, 1, &derived));
    FINE(lr_derived_class_of(s, "Own", shape, asked, 1, &derived));
    HOLDS(derived->function_count == 1 && lr_function(s, derived->functions[0])->is_virtual && !lr_function(s, derived->functions[0])->is_pure);
    WRONG(LR_INVALID_INPUT, "already", lr_derived_class_of(s, "Own", shape, asked, 1, &derived));
    FINE(lr_virtual_tables_of(s, derived->record, &tables));
    HOLDS(tables->vtable_count == 1);
    for (i = 0; i < tables->vtables[0].entry_count; ++i) own += tables->vtables[0].entries[i].function == derived->functions[0];
    HOLDS(own == 1);
    FINE(lr_vtable_entry_symbol(s, tables->vtables[0].entries[tables->vtables[0].entry_count - 1].id, &text));
    HOLDS(strcmp(text, "_ZN4shop5Shape4lastEv") == 0);
    WRONG(LR_INVALID_INPUT, "", lr_vtable_entry_symbol(s, tables->vtables[0].entries[0].id, &text)); /* a number */

    lr_forget(s); /* ids stay, and are looked at again */
    HOLDS(strcmp(lr_function(s, area)->name, "area") == 0 && lr_record(s, shape)->field_count == 1 && strcmp(h->declarations[0].name, "") != 0);
}

/* What was read goes into bytes, and another session, which reads no headers, answers the same about them. */
static void through_a_model(lr_session* from, const lr_headers* read) {
    lr_session* s = from;
    lr_session* wrong = NULL;
    lr_target target;
    const lr_headers *headers = NULL, unknown = {0};
    const void* bytes = NULL;
    size_t size = 0;
    WRONG(LR_INVALID_INPUT, "not from this session", lr_save_model(s, &unknown, &bytes, &size));
    WRONG(LR_INVALID_INPUT, "no place", lr_save_model(s, read, NULL, &size));
    WRONG(LR_INVALID_INPUT, "no place", lr_save_model(s, read, &bytes, NULL));
    FINE(lr_save_model(s, read, &bytes, &size));
    if (!bytes) return;

    s = NULL;
    FINE(lr_model_target(bytes, size, &target));
    HOLDS(target.version == LR_VERSION && target.compiler == LR_COMPILER_GCC && target.compiler_major == 13 && !target.accept_unverified);
    target.compiler_major = 12;
    FINE(lr_open(&target, &wrong));
    target.compiler_major = 13;
    FINE(lr_open(&target, &s));
    if (!s || !wrong) return;
    HOLDS(lr_open_model(wrong, bytes, size, &headers) == LR_INVALID_INPUT && strstr(lr_message(wrong), "the model is for GCC 13"));
    lr_close(wrong);
    WRONG(LR_INVALID_INPUT, "cut", lr_open_model(s, bytes, size - 1, &headers));
    FINE(lr_open_model(s, bytes, size, &headers));
    lr_forget(from); /* the bytes are gone */
    if (headers) {
        with_headers(s, headers);
        more_with_headers(s, headers);
    }
    lr_close(s);
}

int main(void) {
    lr_session* s = NULL;
    lr_session* other = NULL;
    lr_target target = LR_TARGET_INIT;
    lr_header_request request = LR_HEADER_REQUEST_INIT;
    const lr_headers *headers = NULL, *again = NULL;
    const char* text = NULL;
    lr_status read;

    WRONG(LR_INVALID_INPUT, "no name", lr_parse_target(NULL, &target));
    WRONG(LR_INVALID_INPUT, "no place", lr_parse_target("x86_64-linux-gnu", NULL));
    HOLDS(lr_parse_target("vax-vms", &target) != LR_OK && *lr_message(s));
    WRONG(LR_INVALID_INPUT, "no target", lr_open(NULL, &other));
    WRONG(LR_INVALID_INPUT, "no place", lr_open(&target, NULL));
    target.version = LR_VERSION + 1;
    WRONG(LR_INVALID_INPUT, "version", lr_open(&target, &other));
    target.version = LR_VERSION;
    target.os = (lr_os)77;
    WRONG(LR_INVALID_INPUT, "system", lr_open(&target, &other));
    HOLDS(other == NULL);
    FINE(lr_parse_target("x86_64-linux-gnu", &target));
    HOLDS(target.version == LR_VERSION && target.os == LR_OS_LINUX && target.cxx_std == 17);
    {
        const lr_qual_type none = {NULL, 0};
        NO_ANSWER("no session", lr_type(NULL, NULL));
        WRONG(LR_INVALID_INPUT, "no session", lr_type_name(NULL, none, &text));
    }
    lr_forget(NULL);
    lr_close(NULL);

    target.compiler = LR_COMPILER_GCC;
    target.compiler_major = 1;
    HOLDS(lr_open(&target, &s) == LR_OK);
    if (s) {
        lr_size_align size;
        lr_qual_type number = {NULL, 0};
        number.type = lr_scalar_type(s, LR_TYPE_INT);
        WRONG(LR_UNVERIFIED, "", lr_layout_of(s, number, &size)); /* nobody has asked a GCC 1 */
        lr_close(s);
        s = NULL;
    }
    target.compiler_major = 13;
    FINE(lr_open(&target, &s));
    if (!s) return 1;
    without_headers(s);

    WRONG(LR_INVALID_INPUT, "no request", lr_read_headers(s, NULL, NULL, &headers));
    request.code = code;
    read = lr_read_headers(s, &request, NULL, &headers);
    if (read == LR_UNSUPPORTED) {
        HOLDS(strstr(lr_message(s), "without the headers module") != NULL);
        printf("the library cannot read headers: what needs declarations is left out\n");
    } else {
        HOLDS(read == LR_OK);
        if (read == LR_OK) {
            HOLDS(!headers->has_errors);
            with_headers(s, headers);
            more_with_headers(s, headers);
            FINE(lr_read_headers(s, &request, NULL, &again)); /* everything anew */
            HOLDS(find(again, "shop::Point")->record != find(headers, "shop::Point")->record);
            through_a_model(s, headers);
        }
        request.header_count = 1;
        WRONG(LR_INVALID_INPUT, "no list", lr_read_headers(s, &request, NULL, &headers));
    }
    {
        const void* bytes = NULL;
        size_t size = 0;
        WRONG(LR_INVALID_INPUT, "no headers", lr_save_model(s, NULL, &bytes, &size));
        WRONG(LR_INVALID_INPUT, "no model", lr_open_model(s, "linkrule", 8, &headers));
        WRONG(LR_INVALID_INPUT, "no model", lr_open_model(s, NULL, 0, &headers));
        WRONG(LR_INVALID_INPUT, "no bytes", lr_open_model(s, NULL, 8, &headers));
        WRONG(LR_INVALID_INPUT, "no place", lr_open_model(s, "linkrule", 8, NULL));
    }
    lr_close(s);
    s = NULL;
    WRONG(LR_INVALID_INPUT, "no model", lr_model_target("linkrule", 8, &target));
    WRONG(LR_INVALID_INPUT, "no place", lr_model_target("linkrule", 8, NULL));
    if (failed) printf("%d failed\n", failed);
    else printf("all as it should be\n");
    return failed != 0;
}

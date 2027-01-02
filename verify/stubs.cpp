// The two assembly stubs that make calls happen by hand. They know registers and nothing about types or call plans:
//   lr_capture   called through any function type. Stores every argument register and the stack pointer in an LrFrame,
//                lets lr_on_capture look at it and fill in the results, then loads the result registers from it.
//   lr_invoke    loads the argument registers from an LrFrame and copies an argument area to the stack, calls a
//                function, then stores the result registers, the area as the function left it, and what it popped.
// Written once per processor, in the part of Intel syntax that GCC, Clang and MASM all read.
#include <algorithm>
#include <set>

#include "verify/check.hpp"

using namespace linkrule;

namespace verify {

namespace {
// Offsets in LrFrame, below.
enum { kVec = 256, kX87 = 768, kX87Count = 800, kSp = 808 };

const char* const kFrame = R"(
struct LrFrame {                   // registers by their hardware number
    unsigned long long gpr[32];
    unsigned char vec[32][16];
    unsigned char x87[2][16];      // st(0), st(1)
    unsigned long long x87_count;  // how many x87 results there are
    unsigned long long sp;         // capture: the stack pointer at the call. invoke: the bytes the callee popped
};
#if defined(__x86_64__) && !defined(_WIN32)
#define LR_STUB __attribute__((ms_abi)) // so that one x86-64 stub serves both conventions
#else
#define LR_STUB
#endif
extern "C" void lr_capture();
extern "C" void* const lr_symbols[];
#if defined(__aarch64__)
enum { LR_WHICH = 17 };
#else
enum { LR_WHICH = 11 };
#endif
extern "C" LR_STUB void lr_invoke(LrFrame* frame, void* function, void* area, size_t area_size);
extern "C" LR_STUB void lr_on_capture(LrFrame* frame);
)";

struct Asm {
    std::string text;
    Asm& operator()(const std::string& line) {
        text += "    " + line + "\n";
        return *this;
    }
    void label(const std::string& name) { text += name + ":\n"; }
};

std::string at(const std::string& base, int offset) { return "[" + base + "+" + std::to_string(offset) + "]"; }
std::string xmm_at(const std::string& base, int offset) { return "xmmword ptr " + at(base, offset); }
std::string xmm(int i) { return "xmm" + std::to_string(i); }

const char* const kGpr[16] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi",
                              "r8",  "r9",  "r10", "r11", "r12", "r13", "r14", "r15"};

std::string x64_capture(const std::string& on_capture) {
    Asm a;
    a("push rbp")("mov rbp, rsp")("sub rsp, 896")("and rsp, -64"); // shadow space, then the frame at rsp+64
    for (int i = 0; i < 16; ++i) a("mov " + at("rsp", 64 + 8 * i) + ", " + kGpr[i]);
    for (int i = 0; i < 16; ++i) a("movups " + xmm_at("rsp", 64 + kVec + 16 * i) + ", " + xmm(i));
    a("lea rcx, [rbp+16]")("mov " + at("rsp", 64 + kSp) + ", rcx"); // above the return address and rbp
    a("lea rcx, [rsp+64]")("call " + on_capture);
    for (int i = 0; i < 4; ++i) a("movups " + xmm(i) + ", " + xmm_at("rsp", 64 + kVec + 16 * i));
    a("cmp qword ptr " + at("rsp", 64 + kX87Count) + ", 1")("jb Lcapture_no_x87")("je Lcapture_one_x87");
    a("fld tbyte ptr " + at("rsp", 64 + kX87 + 16));
    a.label("Lcapture_one_x87");
    a("fld tbyte ptr " + at("rsp", 64 + kX87));
    a.label("Lcapture_no_x87");
    a("mov rax, [rsp+64]")("mov rdx, [rsp+80]")("mov rsp, rbp")("pop rbp")("ret");
    return a.text;
}

std::string x64_invoke() {
    Asm a;
    a("push rbp")("mov rbp, rsp");
    for (const char* r : {"rbx", "rsi", "rdi", "r12", "r13", "r14", "r15"}) a(std::string("push ") + r);
    a("sub rsp, 168"); // now rbp-224
    for (int i = 6; i < 16; ++i) a("movups " + xmm_at("rsp", 16 * (i - 6)) + ", " + xmm(i));
    a("mov rbx, rcx")("mov r11, rdx")("mov r13, r8")("mov r14, r9"); // frame, function, area, area size
    a("and rsp, -256")("sub rsp, r14")("mov r15, rsp");
    a("cld")("mov rsi, r13")("mov rdi, rsp")("mov rcx, r14")("rep movsb");
    for (int i = 0; i < 16; ++i) a("movups " + xmm(i) + ", " + xmm_at("rbx", kVec + 16 * i));
    for (int i : {0, 1, 2, 6, 7, 8, 9, 10}) a(std::string("mov ") + kGpr[i] + ", " + at("rbx", 8 * i));
    a("call r11");
    a("mov [rbx+0], rax")("mov [rbx+16], rdx");
    for (int i = 0; i < 4; ++i) a("movups " + xmm_at("rbx", kVec + 16 * i) + ", " + xmm(i));
    a("mov rax, rsp")("sub rax, r15")("mov " + at("rbx", kSp) + ", rax");
    a("cmp qword ptr " + at("rbx", kX87Count) + ", 1")("jb Linvoke_no_x87")("fstp tbyte ptr " + at("rbx", kX87));
    a("cmp qword ptr " + at("rbx", kX87Count) + ", 1")("je Linvoke_no_x87")("fstp tbyte ptr " + at("rbx", kX87 + 16));
    a.label("Linvoke_no_x87");
    a("mov rsp, r15")("cld")("mov rsi, rsp")("mov rdi, r13")("mov rcx, r14")("rep movsb");
    a("lea rsp, [rbp-224]");
    for (int i = 6; i < 16; ++i) a("movups " + xmm(i) + ", " + xmm_at("rsp", 16 * (i - 6)));
    a("add rsp, 168");
    for (const char* r : {"r15", "r14", "r13", "r12", "rdi", "rsi", "rbx", "rbp"}) a(std::string("pop ") + r);
    a("ret");
    return a.text;
}

std::string x(int i) { return "x" + std::to_string(i); }
std::string q(int i) { return "q" + std::to_string(i); }

std::string arm64_capture(const std::string& on_capture) {
    Asm a;
    a("stp x29, x30, [sp, #-16]!")("mov x29, sp")("sub sp, sp, #832");
    // x18 belongs to the platform: never touched, not even to read it.
    for (int i = 0; i <= 28; ++i)
        if (i != 18) a("str " + x(i) + ", [sp, #" + std::to_string(8 * i) + "]");
    for (int i = 0; i < 32; ++i) a("str " + q(i) + ", [sp, #" + std::to_string(kVec + 16 * i) + "]");
    a("add x9, x29, #16")("str x9, [sp, #" + std::to_string(kSp) + "]");
    a("mov x0, sp")("bl " + on_capture)("ldp x0, x1, [sp]");
    for (int i = 0; i < 4; ++i) a("ldr " + q(i) + ", [sp, #" + std::to_string(kVec + 16 * i) + "]");
    a("mov sp, x29")("ldp x29, x30, [sp], #16")("ret");
    return a.text;
}

std::string arm64_invoke() {
    Asm a;
    a("stp x29, x30, [sp, #-48]!")("mov x29, sp")("stp x19, x20, [sp, #16]")("stp x21, x22, [sp, #32]");
    a("mov x19, x0")("mov x16, x1")("mov x20, x2")("mov x21, x3"); // frame, function, area, area size
    a("mov x9, sp")("and x9, x9, #-256")("sub x9, x9, x21")("mov sp, x9")("mov x22, x9");
    const auto copy = [&](const char* label, const char* from, const char* to) {
        const std::string loop = std::string("Linvoke_") + label, done = loop + "_done";
        a("mov x10, #0");
        a.label(loop);
        a("cmp x10, x21")("b.hs " + done)(std::string("ldr x11, [") + from + ", x10]");
        a(std::string("str x11, [") + to + ", x10]")("add x10, x10, #8")("b " + loop);
        a.label(done);
    };
    copy("in", "x20", "x22");
    for (int i = 0; i < 8; ++i) a("ldr " + q(i) + ", [x19, #" + std::to_string(kVec + 16 * i) + "]");
    for (int i = 0; i <= 8; ++i) a("ldr " + x(i) + ", [x19, #" + std::to_string(8 * i) + "]");
    a("blr x16")("stp x0, x1, [x19]");
    for (int i = 0; i < 4; ++i) a("str " + q(i) + ", [x19, #" + std::to_string(kVec + 16 * i) + "]");
    a("mov x9, sp")("sub x9, x9, x22")("str x9, [x19, #" + std::to_string(kSp) + "]");
    copy("out", "x22", "x20");
    a("mov sp, x29")("ldp x21, x22, [sp, #32]")("ldp x19, x20, [sp, #16]")("ldp x29, x30, [sp], #48")("ret");
    return a.text;
}
} // namespace

// A name for the assembler. Microsoft's need quotes, and the assembler of GCC 5 and 6 does not know those.
static std::string quoted(const std::string& name) {
    return name.find_first_of("?@") == std::string::npos ? name : "\"" + name + "\"";
}

void add_stubs(const Abi& abi, Program& program, const std::vector<std::string>& symbols, const std::vector<std::string>& ours) {
    program.source += kFrame;
    const bool arm64 = abi.target.arch == Arch::AArch64;
    const bool mach_o = is_apple(abi.target);
    const std::string prefix = mach_o ? "_" : "";
    const std::string on_capture = prefix + "lr_on_capture";
    const std::string capture = arm64 ? arm64_capture(on_capture) : x64_capture(on_capture);
    const std::string invoke = arm64 ? arm64_invoke() : x64_invoke();
    if (abi.target.compiler == Compiler::Msvc) { // no inline assembly on x64: a file of its own for ml64
        std::string& a = program.assembly;
        a = "EXTERN lr_on_capture:PROC\n";
        for (const std::string& s : std::set<std::string>(symbols.begin(), symbols.end()))
            if (std::find(ours.begin(), ours.end(), s) == ours.end()) a += "EXTERN " + s + ":PROC\n";
        a += ".code\nlr_capture PROC\n" + capture + "lr_capture ENDP\nlr_invoke PROC\n" + invoke + "lr_invoke ENDP\n";
        for (size_t i = 0; i < ours.size(); ++i)
            a += ours[i] + " PROC\n    mov r11d, " + std::to_string(i) + "\n    jmp lr_capture\n" + ours[i] + " ENDP\n";
        a += ".data\nPUBLIC lr_symbols\nlr_symbols DQ 0\n";
        for (size_t i = 0; i < symbols.size(); ++i) a += "    DQ " + symbols[i] + "\n";
        a += "END\n";
        return;
    }
    const auto function = [&](const std::string& name, const std::string& body) {
        return ".globl " + prefix + name + "\n.p2align 4\n" + prefix + name + ":\n" + body;
    };
    program.source += "__asm__(R\"(\n.text\n";
    if (!arm64) program.source += ".intel_syntax noprefix\n";
    program.source += function("lr_capture", capture) + function("lr_invoke", invoke);
    for (size_t i = 0; i < ours.size(); ++i) {
        const std::string name = quoted(ours[i]), to = i ? std::to_string(i) : "0";
        program.source += ".globl " + name + "\n.p2align 4\n" + name + ":\n" +
                          (arm64 ? "    mov w17, #" + to + "\n    b " : "    mov r11d, " + to + "\n    jmp ") + prefix + "lr_capture\n";
    }
    program.source += ".data\n.globl " + prefix + "lr_symbols\n.p2align 3\n" + prefix + "lr_symbols:\n    .quad 0\n";
    for (const std::string& s : symbols) program.source += "    .quad " + quoted(s) + "\n";
    program.source += ".text\n";
    if (!arm64) program.source += ".att_syntax prefix\n";
    // Without this note a Linux linker would make the stack executable.
    if (abi.target.os == OS::Linux) program.source += ".section .note.GNU-stack,\"\",%progbits\n.text\n";
    program.source += ")\");\n";
}

} // namespace verify

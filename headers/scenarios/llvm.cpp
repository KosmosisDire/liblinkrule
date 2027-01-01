// The same as llvm.steps, by hand: a function with a branch is made, checked, printed and simplified, and a stream of our own gets what LLVM says.
#include <cstdio>
#include <string>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Pass.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Transforms/Scalar.h>

static void print(long long n) { std::printf("%lld\n", n); }
static void text(llvm::StringRef s) { std::printf("%.*s\n", static_cast<int>(s.size()), s.data()); }

struct Out : llvm::raw_ostream {
    uint64_t written = 0;
    Out() : raw_ostream(true) {}
    void write_impl(const char* at, size_t size) override {
        text(llvm::StringRef(at, size));
        written += size;
    }
    uint64_t current_pos() const override { return written; }
};

static void show(const llvm::Module& module) {
    std::string all;
    llvm::raw_string_ostream to(all);
    module.print(to, nullptr);
    text(to.str());
}

int main() {
    llvm::LLVMContext context;
    llvm::Module module("made by a client", context);
    llvm::Type* const number = llvm::Type::getInt64Ty(context);
    llvm::Type* const two[] = {number, number};
    llvm::FunctionType* const type = llvm::FunctionType::get(number, llvm::ArrayRef<llvm::Type*>(two, 2), false);
    print(type->getNumParams());
    llvm::Function* const pick = llvm::Function::Create(type, llvm::GlobalValue::ExternalLinkage, "pick", module);
    llvm::Argument *const a = pick->getArg(0), *const b = pick->getArg(1);
    a->setName("a");
    b->setName("b");
    llvm::BasicBlock* const entry = llvm::BasicBlock::Create(context, "entry", pick);
    llvm::BasicBlock* const big = llvm::BasicBlock::Create(context, "big", pick);
    llvm::BasicBlock* const small = llvm::BasicBlock::Create(context, "small", pick);
    llvm::BasicBlock* const done = llvm::BasicBlock::Create(context, "done", pick);

    llvm::IRBuilder<> builder(context);
    builder.SetInsertPoint(entry);
    llvm::Value* const slot = builder.CreateAlloca(number, nullptr, "slot");
    llvm::Value* const sum = builder.CreateAdd(a, b, "sum", false, true);
    builder.CreateCondBr(builder.CreateICmpSGT(sum, llvm::ConstantInt::get(number, 10), "large"), big, small);
    builder.SetInsertPoint(big);
    builder.CreateStore(sum, slot);
    builder.CreateBr(done);
    builder.SetInsertPoint(small);
    builder.CreateStore(llvm::ConstantInt::get(number, static_cast<uint64_t>(-7), true), slot);
    builder.CreateBr(done);
    builder.SetInsertPoint(done);
    builder.CreateRet(builder.CreateLoad(number, slot, llvm::Twine("result")));

    Out out;
    print(llvm::verifyModule(module, &out));
    show(module);

    llvm::legacy::FunctionPassManager passes(&module);
    passes.add(llvm::createSROAPass());
    passes.doInitialization();
    print(passes.run(*pick));
    passes.doFinalization();
    show(module);
    print(pick->getInstructionCount());
    text(pick->getName());

    builder.SetInsertPoint(llvm::BasicBlock::Create(context, "lost", pick)); // a block without an end
    print(llvm::verifyModule(module, &out));
    print(static_cast<long long>(out.tell()));
}

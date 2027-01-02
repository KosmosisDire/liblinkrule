// Internal: the computer's files as Clang sees them, and what it saw. All that Clang looks for goes through here, also what it does not find.
#pragma once
#include <memory>

#include <llvm/ADT/SmallString.h>
#include <llvm/Support/VirtualFileSystem.h>

#include "headers/clang_version.hpp"
#include "headers/saved.hpp"

namespace linkrule {

class WatchedFiles : public RealFiles {
public:
    explicit WatchedFiles(Inputs& inputs) : inputs_(inputs) {}

    llvm::ErrorOr<llvm::vfs::Status> status(const llvm::Twine& path) override {
        const auto found = ProxyFileSystem::status(path);
        if (!found) note(path, Inputs::kMissing);
        else if (!found->isDirectory()) note(path, Inputs::kUnread);
        return found;
    }
    llvm::ErrorOr<std::unique_ptr<llvm::vfs::File>> openFileForRead(const llvm::Twine& path) override {
        auto found = ProxyFileSystem::openFileForRead(path);
        if (!found) {
            if (!llvm::sys::fs::exists(path)) note(path, Inputs::kMissing);
            return found;
        }
        note(path, Inputs::kUnread);
        return std::unique_ptr<llvm::vfs::File>(new Watched(std::move(*found), *this, path.str()));
    }

private:
    class Watched : public llvm::vfs::File {
    public:
        Watched(std::unique_ptr<File> file, WatchedFiles& all, std::string path) : file_(std::move(file)), all_(all), path_(std::move(path)) {}
        llvm::ErrorOr<llvm::vfs::Status> status() override { return file_->status(); }
        llvm::ErrorOr<std::string> getName() override { return file_->getName(); }
        std::error_code close() override { return file_->close(); }
        llvm::ErrorOr<std::unique_ptr<llvm::MemoryBuffer>> getBuffer(const llvm::Twine& name, int64_t size, bool zero_behind, bool is_volatile) override {
            auto buffer = file_->getBuffer(name, size, zero_behind, is_volatile);
            if (buffer) all_.note(path_, hash_of((*buffer)->getBufferStart(), (*buffer)->getBufferSize()));
            return buffer;
        }

    private:
        std::unique_ptr<File> file_;
        WatchedFiles& all_;
        const std::string path_;
    };
    Inputs& inputs_;

    void note(const llvm::Twine& path, const std::string& what) {
        llvm::SmallString<256> whole;
        path.toVector(whole);
        if (makeAbsolute(whole)) return void(inputs_.changed = true); // nothing that could be looked at later
        const auto known = inputs_.found.emplace(whole.str().str(), what);
        std::string& was = known.first->second;
        if (known.second || was == what || (what == Inputs::kUnread && was != Inputs::kMissing)) return;
        if (was != Inputs::kUnread) inputs_.changed = true;
        was = what;
    }
};

} // namespace linkrule

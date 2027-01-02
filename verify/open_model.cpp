// A program that has only the core opens a model that the headers module wrote. headers/check.py runs it, for every row and in the self-test:
//   linkrule-open-model MODEL              prints everything that the library answers about it
//   linkrule-open-model MODEL ANSWERS      compares that with a file, which whoever read the headers has written
//   linkrule-open-model MODEL --damage     cuts it at every length and changes every byte. Nothing may crash, and no answer may take for ever
// Behind it a mistake, for the self-test: lost_field, or unchecked.
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>

#include "src/saved_model.hpp"
#include "verify/answers.hpp"

using namespace linkrule;

namespace {

bool read(const std::string& file, std::string& to) {
    std::ifstream from(file, std::ios::binary);
    to.assign(std::istreambuf_iterator<char>(from), std::istreambuf_iterator<char>());
    return static_cast<bool>(from);
}

std::vector<std::string> ask(const Target& target, Context& context, const Headers& headers) {
    const Session session(*make_abi(target));
    return verify::answers_about(session, context, headers);
}

unsigned wrong = 0;
void expect(bool right, const std::string& what) {
    if (!right && ++wrong <= 10) std::cout << what << "\n";
}

int damage(const std::string& whole, const Target& target, bool checked) {
    const std::string body = whole.substr(kHead);
    const auto refused = [&](const std::string& bytes, Errc code, const std::string& what) {
        Context context;
        const Result<Headers> opened = open_model(context, target, bytes);
        expect(!opened && opened.error().code == code && !opened.error().message.empty() && (!model_target(bytes) || what == "another target"), "opened, or another reason: " + what);
    };
    for (size_t i = 0; i < whole.size(); ++i) {
        refused(whole.substr(0, i), Errc::InvalidInput, "it ends at byte " + std::to_string(i));
        if (i >= 15 && i < 19) continue; // the format, below
        for (const int bits : {1, 128, 255}) {
            std::string other = whole;
            other[i] = static_cast<char>(other[i] ^ bits);
            if (!checked && i >= kHead) other = head_of(other.substr(kHead), kFormat) + other.substr(kHead);
            refused(other, Errc::InvalidInput, "byte " + std::to_string(i) + " is another");
        }
    }
    refused(whole + '\0', Errc::InvalidInput, "one byte more");
    refused(head_of(body, kFormat + 1) + body, Errc::Unsupported, "another format");
    Target others[4] = {target, target, target, target};
    others[0].cxx_std = target.cxx_std == 20 ? 17 : 20;
    ++others[1].compiler_major;
    others[2].arch = target.arch == Arch::X86_64 ? Arch::AArch64 : Arch::X86_64;
    others[3].flags.permissive = target.flags.permissive == Flag::On ? Flag::Off : Flag::On;
    for (const Target& other : others) {
        Context context;
        const Result<Headers> opened = open_model(context, other, whole);
        expect(!opened && opened.error().code == Errc::InvalidInput && opened.error().message.find("the model is for ") == 0, "opened for another target");
    }

    // A pointer to a pointer to... So deep nobody writes it, and following it would take more stack than there is.
    for (const unsigned depth : {900u, 3000u}) {
        Context context, other;
        QualType deep(context.scalar(TypeKind::Int));
        for (unsigned i = 0; i < depth; ++i) deep = QualType(context.pointer(deep));
        Headers headers;
        headers.declarations.push_back(Declaration{Declaration::Typedef, "deep", "", 1, false, true, false, Declaration::InNobody, {}, Value(), {}, Declaration::Model()});
        headers.declarations.back().model->type = deep;
        const Result<Headers> opened = open_model(other, target, save_model(headers, target));
        expect(static_cast<bool>(opened) == (depth == 900), "a type " + std::to_string(depth) + " deep");
        if (opened) ask(target, other, *opened);
    }

    // Somebody who means it makes the head right. Then it can open, and every question has to come to an end.
    std::mt19937 random(1);
    size_t tried = 0, opened = 0;
    const auto forged = [&](const std::string& other) {
        ++tried;
        Context context;
        const Result<Headers> headers = open_model(context, target, head_of(other, kFormat) + other);
        if (!headers) return;
        ++opened;
        ask(target, context, *headers);
    };
    for (size_t i = 0; i < body.size(); ++i) {
        if (i % 1000 == 0) std::cerr << "{\"done\":" << i << ",\"total\":" << body.size() << "}" << std::endl;
        forged(body.substr(0, i));
        for (const unsigned bits : {1u, 2u, 128u, 255u, static_cast<unsigned>(random() % 255 + 1)}) {
            std::string other = body;
            other[i] = static_cast<char>(other[i] ^ bits);
            forged(other);
            other[random() % other.size()] = static_cast<char>(random());
            forged(other);
        }
    }
    std::cout << wrong << " wrong; " << whole.size() << " lengths, each byte changed; with the head made right " << opened << " of " << tried << " still open, and were asked everything\n";
    return wrong || !opened || opened == tried;
}

} // namespace

int main(int argc, char** argv) {
    const std::string mistake = argc > 3 ? argv[3] : "";
    std::string bytes;
    if (argc < 2 || !read(argv[1], bytes)) return std::cerr << "no model given\n", 2;
    const Result<Target> target = model_target(bytes);
    if (!target) return std::cerr << target.error().message << "\n", 1;
    Context context;
    const Result<Headers> headers = open_model(context, *target, bytes);
    if (!headers) return std::cerr << headers.error().message << "\n", 1;
    if (argc > 2 && std::string(argv[2]) == "--damage") return damage(bytes, *target, mistake != "unchecked");

    expect(save_model(*headers, *target) == bytes, "opened and saved again it is another model");
    if (mistake == "lost_field")
        for (const Declaration& d : headers->declarations)
            if (d.model && d.model->record && d.model->record->fields.size() > 1) const_cast<Record*>(d.model->record)->fields.pop_back();
    const std::vector<std::string> ours = ask(*target, context, *headers);
    if (argc < 3) {
        for (const std::string& line : ours) std::cout << line << "\n";
        return wrong != 0;
    }
    std::ifstream file(argv[2], std::ios::binary);
    size_t count = 0;
    for (std::string line; std::getline(file, line); ++count) expect(count < ours.size() && line == ours[count], "from the headers: " + line.substr(0, 400) + "\n  from the model: " + (count < ours.size() ? ours[count].substr(0, 400) : "nothing"));
    expect(count == ours.size() && count, std::to_string(count) + " answers from the headers, and " + std::to_string(ours.size()) + " from the model");
    return wrong != 0;
}

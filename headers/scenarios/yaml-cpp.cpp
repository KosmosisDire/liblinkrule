// The same as yaml-cpp.steps, by hand: a document changed and written again, and a handler of our own for the parser's events.
#include <cstdio>
#include <cstring>
#include <sstream>
#include <yaml-cpp/eventhandler.h>
#include <yaml-cpp/yaml.h>

static void print(long long n) { std::printf("%lld\n", n); }
static void print(double x) {
    unsigned long long bits;
    std::memcpy(&bits, &x, sizeof bits);
    std::printf("%016llx\n", bits);
}
static long long depth;

struct Events : YAML::EventHandler {
    void OnDocumentStart(const YAML::Mark& mark) override { print(static_cast<long long>(mark.line)); }
    void OnDocumentEnd() override { print(depth); }
    void OnNull(const YAML::Mark& mark, YAML::anchor_t) override { print(static_cast<long long>(mark.column)); }
    void OnAlias(const YAML::Mark&, YAML::anchor_t anchor) override { print(static_cast<long long>(anchor)); }
    void OnScalar(const YAML::Mark& mark, const std::string&, YAML::anchor_t, const std::string& value) override {
        print(static_cast<long long>(mark.column));
        std::printf("%s\n", value.c_str());
    }
    void OnSequenceStart(const YAML::Mark&, const std::string&, YAML::anchor_t, YAML::EmitterStyle::value style) override {
        print(static_cast<long long>(style));
        ++depth;
    }
    void OnSequenceEnd() override {}
    void OnMapStart(const YAML::Mark&, const std::string&, YAML::anchor_t anchor, YAML::EmitterStyle::value) override {
        print(static_cast<long long>(anchor));
        ++depth;
    }
    void OnMapEnd() override {}
};

template <class F> void fails(F f) {
    try {
        f();
    } catch (const std::exception& e) {
        std::printf("%s\n", e.what());
    }
}

int main() {
    YAML::Node root = YAML::Load("{name: a small file, sizes: [3, 4, 5], half: 0.5}");
    print(static_cast<long long>(root.Type()));
    print(static_cast<long long>(root.size()));
    std::printf("%s\n", root[std::string("name")].as<std::string>().c_str());
    fails([&] { root[std::string("name")].as<int>(); });
    print(root[std::string("half")].as<double>());
    YAML::Node sizes = root[std::string("sizes")];
    print(static_cast<long long>(sizes.IsSequence()));
    YAML::Node last = sizes[2];
    print(static_cast<long long>(last.as<int>()));
    last = 2;
    print(static_cast<long long>(last.as<int>()));
    sizes.push_back(YAML::Node(std::string("sizes")));
    print(static_cast<long long>(sizes.size()));

    YAML::Emitter out;
    out.SetIndent(4);
    out << root;
    std::printf("%s\n", out.c_str());
    print(static_cast<long long>(out.good()));
    fails([] { YAML::Load("[1, 2"); });

    Events events;
    std::istringstream input("a: &x [1, two]\nb: *x\nc:\n");
    YAML::Parser parser(input);
    print(static_cast<long long>(parser.HandleNextDocument(events)));
    print(static_cast<long long>(parser.HandleNextDocument(events)));
}

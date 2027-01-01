// The same as json.steps, by hand: read, change, write, and three things that go wrong.
#include <nlohmann/json.hpp>
#include <cstdio>
#include <cstring>
using nlohmann::json;

static void print(long long n) { std::printf("%lld\n", n); }
static void text(const std::string& s) { std::printf("%s\n", s.c_str()); }
static void bits(double d) {
    unsigned long long n;
    std::memcpy(&n, &d, sizeof n);
    std::printf("%016llx\n", n);
}
template <class F> static void fails(F f) {
    try {
        f();
        print(-1);
    } catch (const std::exception& e) {
        text(e.what());
    }
}

int main() {
    json part = json::parse(R"({"name": "bolt", "sizes": [3, 4.5, -7], "in": {"stock": true, "note": null}})");
    print(static_cast<long long>(part.size()));
    print(static_cast<long long>(part.type()));
    json& sizes = part["sizes"];
    print(sizes[0].get<int>());
    bits(sizes[1].get<double>());
    text(part["name"].get<std::string>());

    sizes.push_back(11);
    part["price"] = 11;
    print(part.contains("in"));
    print(static_cast<long long>(part.erase("in")));
    print(part.contains("in"));
    text(part.dump());
    print(static_cast<long long>(part.dump(2).size()));

    print(static_cast<long long>(part.size()));
    for (auto at = part.begin(); at != part.end(); ++at) {
        text(at.key());
        text(at->type_name());
    }
    fails([] { (void)json::parse(std::string("{\"name\": bolt}")); });
    fails([&] { (void)part["name"].get<int>(); });
    fails([&] { (void)part.at("colour"); });
}

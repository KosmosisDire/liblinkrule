// The same as re2.steps, by hand.
#include <cstdio>
#include <re2/re2.h>
#include <re2/set.h>

static void print(long long n) { std::printf("%lld\n", n); }
static void text(const char* s, size_t n) { std::printf("%.*s\n", static_cast<int>(n), s); }

int main() {
    absl::string_view input("on 2026-12-31 and on 2027-01-02");
    const RE2 date("(\\d+)-(\\d+)-(\\d+)");
    print(date.ok());
    print(date.NumberOfCapturingGroups());
    std::printf("%s\n", date.pattern().c_str());

    int year = 0, month = 0;
    const RE2::Arg first(&year), second(&month);
    const RE2::Arg* const list[] = {&first, &second};
    print(RE2::PartialMatchN(input, date, list, 2));
    print(year);
    print(month);
    print(RE2::FullMatchN(input, date, list, 2));
    for (int i = 0; i < 3; ++i) {
        print(RE2::FindAndConsumeN(&input, date, list, 2));
        print(year);
    }

    absl::string_view found[4];
    print(date.Match("on 2026-12-31 and on 2027-01-02", 5, 31, RE2::UNANCHORED, found, 4));
    text(found[0].data(), found[0].size());
    text(found[3].data(), found[3].size());

    std::string words = "on 2026-12-31 and on 2027-01-02, two dates that need the heap";
    print(RE2::GlobalReplace(&words, date, "\\3.\\2.\\1"));
    std::printf("%s\n", words.c_str());
    std::printf("%s\n", RE2::QuoteMeta("1.5-2?").c_str());

    RE2::Options options;
    options.set_log_errors(false);
    options.set_case_sensitive(false);
    const RE2 broken("a(b", options);
    print(broken.ok());
    print(broken.error_code());
    std::printf("%s\n", broken.error().c_str());

    RE2::Set set(options, RE2::UNANCHORED);
    std::string problem;
    print(set.Add("DATES", &problem));
    print(set.Add("times", &problem));
    print(set.Add("times", &problem));
    print(set.Compile());
    print(set.Match("two dates", nullptr));
    print(set.Match("no", nullptr));
    std::vector<int> which;
    which.push_back(7);
    print(static_cast<long long>(which.size()));
    print(set.Match("two dates, three times", &which));
    print(static_cast<long long>(which.size()));
    print(which[0]);
    print(which[1]);
    const RE2 named("(?P<day>\\d+)\\.(?P<month>\\d+)");
    print(named.NamedCapturingGroups().at("month"));
}

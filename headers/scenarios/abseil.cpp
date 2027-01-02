// The same as abseil.steps, by hand: texts, a status, a time and a map.
#include <cstdio>
#include <string>
#include <absl/container/flat_hash_map.h>
#include <absl/status/status.h>
#include <absl/status/statusor.h>
#include <absl/strings/ascii.h>
#include <absl/strings/escaping.h>
#include <absl/strings/str_cat.h>
#include <absl/strings/str_split.h>
#include <absl/time/time.h>

static void print(long long n) { std::printf("%lld\n", n); }
static void text(absl::string_view s) { std::printf("%.*s\n", static_cast<int>(s.size()), s.data()); }

int main() {
    std::string line = absl::StrCat("bolt,", 42, ",,", 2.5);
    text(line);
    absl::StrAppend(&line, ",", -7LL);
    for (absl::string_view piece : absl::StrSplit(line.c_str(), ',')) {
        print(static_cast<long long>(piece.size()));
        text(piece);
    }
    text(absl::CEscape("a\nb\"c"));

    const absl::Status fine;
    print(fine.ok());
    absl::Status wrong = absl::InvalidArgumentError("no bolt of that size");
    print(wrong.ok());
    print(static_cast<long long>(wrong.code()));
    text(wrong.message());
    text(wrong.ToString());
    print(absl::IsNotFound(wrong));
    wrong.Update(absl::NotFoundError("too late: the first one stays"));
    const absl::Status same = wrong;
    print(same == wrong);
    print(absl::IsInvalidArgument(same));
    absl::StatusOr<int> perhaps(same);
    print(perhaps.ok());
    text(perhaps.status().message());
    absl::StatusOr<int> surely(11);
    print(surely.ok());
    print(*surely);

    absl::Time start;
    std::string problem;
    print(absl::ParseTime(absl::RFC3339_full, "2026-12-31T22:30:00+00:00", &start, &problem));
    print(absl::ToUnixSeconds(start));
    absl::Duration shift;
    print(absl::ParseDuration("1h45m0.5s", &shift));
    const absl::Time stop = start + shift;
    text(absl::FormatTime("%Y-%m-%d %H:%M:%E1S", stop, absl::UTCTimeZone()));
    text(absl::FormatTime("%H:%M %z", stop, absl::FixedTimeZone(-8 * 60 * 60)));
    text(absl::FormatDuration(stop - start));
    print(absl::ParseTime(absl::RFC3339_full, "yesterday", &start, &problem));
    text(problem);

    absl::flat_hash_map<std::string, int> stock;
    std::string key = "bolt";
    stock[key] = 42;
    key = "nut";
    stock[key] = 7;
    key = "a name so long that it is on the heap";
    stock[key] = 1;
    stock[key] += 1;
    print(static_cast<long long>(stock.size()));
    for (int i = 0; i < 100; ++i) stock[absl::StrCat("n", i)] = i;
    print(static_cast<long long>(stock.size()));
    const auto found = stock.find(key);
    print(found == stock.end());
    text(found->first);
    print(found->second);
    print(static_cast<long long>(stock.erase(key)));
    print(static_cast<long long>(stock.erase(key)));
    print(stock.find(key) == stock.end());
    long long sum = 0;
    for (const auto& each : stock) sum += each.second;
    print(sum);
}

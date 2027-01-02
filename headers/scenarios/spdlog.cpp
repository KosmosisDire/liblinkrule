// The same as spdlog.steps, by hand: a logger with a sink of our own.
#include <cstdio>
#include <memory>
#include <spdlog/pattern_formatter.h>
#include <spdlog/sinks/sink.h>
#include <spdlog/spdlog.h>

static void print(long long n) { std::printf("%lld\n", n); }
static long long flushed;

struct Sink : spdlog::sinks::sink {
    void log(const spdlog::details::log_msg& m) override {
        print(m.level);
        std::printf("%.*s\n", static_cast<int>(m.logger_name.size()), m.logger_name.data());
        std::printf("%.*s\n", static_cast<int>(m.payload.size()), m.payload.data());
    }
    void flush() override { ++flushed; }
    void set_pattern(const std::string& s) override { std::printf("%s\n", s.c_str()); }
    void set_formatter(std::unique_ptr<spdlog::formatter> f) override { print(bool(f)); }
};

int main() {
    Sink sink;
    print(sink.should_log(spdlog::level::trace));
    sink.set_level(spdlog::level::warn);
    print(sink.level());
    print(sink.should_log(spdlog::level::info));
    sink.set_level(spdlog::level::info);

    spdlog::logger logger("client", spdlog::sink_ptr(&sink, [](spdlog::sinks::sink*) {}));
    std::printf("%s\n", logger.name().c_str());
    logger.log(spdlog::level::warn, spdlog::string_view_t("careful", 7));
    logger.log(spdlog::level::debug, spdlog::string_view_t("not said", 8));
    logger.set_level(spdlog::level::err);
    logger.log(spdlog::level::warn, spdlog::string_view_t("no longer", 9));
    print(logger.should_log(spdlog::level::critical));
    logger.log(spdlog::level::critical, spdlog::string_view_t("the end", 7));
    logger.flush();
    print(flushed);
    sink.set_pattern("%v");
    spdlog::pattern_formatter form(spdlog::pattern_time_type::utc, "");
    spdlog::sinks::sink& base = sink;
    base.set_formatter(form.clone()); // the override ends it, and only once
    try {
        spdlog::throw_spdlog_ex("no such file", 2);
    } catch (const std::exception& e) {
        std::printf("%s\n", e.what());
    }
}

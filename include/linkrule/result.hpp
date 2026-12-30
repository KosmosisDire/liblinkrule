// Every query answers with a value or with a reason it cannot. The library never guesses.
#pragma once
#include <string>
#include <utility>

namespace linkrule {

enum class Errc {
    Unsupported,  // the rule is not implemented, or the target has no such thing
    Unverified,   // implemented, but no compiler has confirmed it for this target: see evidence.hpp
    InvalidInput, // the description itself is wrong (incomplete type, bad bit width...)
};

struct Error {
    Errc code;
    std::string message;
};

template <class T> class Result {
public:
    Result(T value) : ok_(true), value_(std::move(value)), error_() {}
    Result(Error error) : ok_(false), value_(), error_(std::move(error)) {}

    explicit operator bool() const { return ok_; }
    const T& operator*() const { return value_; }
    T& operator*() { return value_; }
    const T* operator->() const { return &value_; }
    T* operator->() { return &value_; }
    const Error& error() const { return error_; } // only meaningful when !*this

private:
    bool ok_;
    T value_;
    Error error_;
};

inline Error unsupported(std::string why) { return Error{Errc::Unsupported, std::move(why)}; }
inline Error invalid(std::string why) { return Error{Errc::InvalidInput, std::move(why)}; }

} // namespace linkrule

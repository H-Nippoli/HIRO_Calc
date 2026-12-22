#pragma once

#include "error_code.hpp"

#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

template <typename T> class Result {
  public:
    static Result success(T value) {
        return Result(std::move(value));
    }

    static Result failure(ErrorCode errorCode, std::string message) {
        return Result(errorCode, std::move(message));
    }

    bool hasValue() const noexcept {
        return value_.has_value();
    }

    explicit operator bool() const noexcept {
        return hasValue();
    }

    const T &value() const {
        if (!value_) {
            throw std::logic_error("Result has no value");
        }

        return *value_;
    }

    T &value() {
        if (!value_) {
            throw std::logic_error("Result has no value");
        }

        return *value_;
    }

    T takeValue() {
        if (!value_) {
            throw std::logic_error("Result has no value");
        }

        return std::move(*value_);
    }

    ErrorCode errorCode() const noexcept {
        return errorCode_;
    }

    const std::string &message() const noexcept {
        return message_;
    }

  private:
    explicit Result(T value) : value_(std::move(value)), errorCode_(ErrorCode::None) {}

    Result(ErrorCode errorCode, std::string message)
        : value_(std::nullopt), errorCode_(errorCode), message_(std::move(message)) {}

    std::optional<T> value_;
    ErrorCode errorCode_;
    std::string message_;
};

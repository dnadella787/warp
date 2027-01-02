#pragma once

#include <format>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "warp/logging/sink.hpp"

namespace warp::log {

enum class level {
	trace,
	debug,
	info,
	warn,
	error,
	critical,
	off
};

namespace detail {

void log_formatted(level log_level, std::string_view fmt, std::format_args args);

} // namespace detail

class logger {
public:
	template <std::input_iterator It>
	logger(std::string name, It begin, It end) : impl_(make_impl(std::move(name), std::vector<sink>(begin, end))) {
	}

	logger(std::string name, sink single_sink);
	logger(std::string name, std::initializer_list<sink> sinks);
	~logger();
	logger(const logger &);
	logger(logger &&) noexcept;
	logger &operator=(const logger &);
	logger &operator=(logger &&) noexcept;

	[[nodiscard]] static logger default_logger();
	[[nodiscard]] static logger stderr_color(std::string name);
	[[nodiscard]] static logger stdout_color(std::string name);

	[[nodiscard]] std::string_view name() const noexcept;
	[[nodiscard]] explicit operator bool() const noexcept;

	void set_level(level new_level) const;
	[[nodiscard]] level current_level() const noexcept;
	void flush_on(level flush_level) const;
	void set_pattern(std::string_view pattern) const;
	void set_as_default() const;

	void trace(std::string_view message) const;
	void debug(std::string_view message) const;
	void info(std::string_view message) const;
	void warn(std::string_view message) const;
	void error(std::string_view message) const;
	void critical(std::string_view message) const;

	template <typename... Args>
	void trace(std::format_string<Args...> fmt, Args &&...args) const {
		log_formatted(level::trace, fmt.get(), std::make_format_args(args...));
	}

	template <typename... Args>
	void debug(std::format_string<Args...> fmt, Args &&...args) const {
		log_formatted(level::debug, fmt.get(), std::make_format_args(args...));
	}

	template <typename... Args>
	void info(std::format_string<Args...> fmt, Args &&...args) const {
		log_formatted(level::info, fmt.get(), std::make_format_args(args...));
	}

	template <typename... Args>
	void warn(std::format_string<Args...> fmt, Args &&...args) const {
		log_formatted(level::warn, fmt.get(), std::make_format_args(args...));
	}

	template <typename... Args>
	void error(std::format_string<Args...> fmt, Args &&...args) const {
		log_formatted(level::error, fmt.get(), std::make_format_args(args...));
	}

	template <typename... Args>
	void critical(std::format_string<Args...> fmt, Args &&...args) const {
		log_formatted(level::critical, fmt.get(), std::make_format_args(args...));
	}

private:
	struct impl;
	explicit logger(std::shared_ptr<impl> impl) noexcept;
	[[nodiscard]] static std::shared_ptr<impl> make_impl(std::string name, std::span<const sink> sinks);
	void log_message(level log_level, std::string_view message) const;
	void log_formatted(level log_level, std::string_view fmt, std::format_args args) const;

	std::shared_ptr<impl> impl_;
};

[[nodiscard]] logger default_logger();
void set_default_logger(const logger &new_default);
void set_level(level new_level);
void flush_on(level flush_level);
void set_pattern(std::string_view pattern);

void trace(std::string_view message);
void debug(std::string_view message);
void info(std::string_view message);
void warn(std::string_view message);
void error(std::string_view message);
void critical(std::string_view message);

template <typename... Args>
void trace(std::format_string<Args...> fmt, Args &&...args) {
	detail::log_formatted(level::trace, fmt.get(), std::make_format_args(args...));
}

template <typename... Args>
void debug(std::format_string<Args...> fmt, Args &&...args) {
	detail::log_formatted(level::debug, fmt.get(), std::make_format_args(args...));
}

template <typename... Args>
void info(std::format_string<Args...> fmt, Args &&...args) {
	detail::log_formatted(level::info, fmt.get(), std::make_format_args(args...));
}

template <typename... Args>
void warn(std::format_string<Args...> fmt, Args &&...args) {
	detail::log_formatted(level::warn, fmt.get(), std::make_format_args(args...));
}

template <typename... Args>
void error(std::format_string<Args...> fmt, Args &&...args) {
	detail::log_formatted(level::error, fmt.get(), std::make_format_args(args...));
}

template <typename... Args>
void critical(std::format_string<Args...> fmt, Args &&...args) {
	detail::log_formatted(level::critical, fmt.get(), std::make_format_args(args...));
}

} // namespace warp::log

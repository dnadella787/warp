#include "warp/logging/logger.hpp"

#include <gtest/gtest.h>

#include <cstdio>
#include <cstdlib>
#include <format>
#include <fstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

struct format_probe {
	int &calls;
};

} // namespace

template <>
struct std::formatter<format_probe> : std::formatter<int> {
	auto format(format_probe probe, std::format_context &context) const {
		return std::formatter<int>::format(++probe.calls, context);
	}
};

namespace {

TEST(LoggerTest, FormatsOnlyEnabledMessagesForExplicitAndDefaultLoggers) {
	const auto original = warp::log::default_logger();
	char path[] = "/tmp/warp_logger_format_XXXXXX";
	const int fd = ::mkstemp(path);
	ASSERT_NE(fd, -1);
	ASSERT_EQ(::close(fd), 0);
	auto file = warp::log::sink::basic_file(path, true);
	std::ifstream log(path);
	ASSERT_EQ(std::remove(path), 0);
	ASSERT_TRUE(log);
	auto logger = warp::log::logger("warp.logger.test.format", file);
	EXPECT_TRUE(file);
	logger.set_pattern("%v");
	logger.set_level(warp::log::level::info);
	logger.flush_on(warp::log::level::info);
	logger.set_as_default();

	int calls = 0;
	logger.trace("{}", format_probe {calls});
	warp::log::debug("{}", format_probe {calls});
	EXPECT_EQ(calls, 0);
	logger.info("first {:02}", format_probe {calls});
	warp::log::warn("second {}", format_probe {calls});
	warp::log::info("literal {");
	original.set_as_default();
	EXPECT_EQ(calls, 2);

	std::string line;
	ASSERT_TRUE(std::getline(log, line));
	EXPECT_EQ(line, "first 01");
	ASSERT_TRUE(std::getline(log, line));
	EXPECT_EQ(line, "second 2");
	ASSERT_TRUE(std::getline(log, line));
	EXPECT_EQ(line, "literal {");
}

TEST(LoggerTest, SupportsExplicitSinkConstructionApis) {
	auto stderr_logger = warp::log::logger::stderr_color("warp.logger.test.stderr");
	auto stdout_logger = warp::log::logger::stdout_color("warp.logger.test.stdout");
	auto file_logger =
	    warp::log::logger("warp.logger.test.file", warp::log::sink::basic_file("/tmp/warp_logger_test.log", true));
	auto single_sink_logger = warp::log::logger("warp.logger.test.single", warp::log::sink::stderr_color());
	auto init_list_logger =
	    warp::log::logger("warp.logger.test.list", {warp::log::sink::basic_file("/tmp/warp_logger_list_test.log", true),
	                                                warp::log::sink::stdout_color(), warp::log::sink::stderr_color()});
	std::vector<warp::log::sink> sinks {warp::log::sink::stdout_color(), warp::log::sink::stderr_color()};
	auto range_logger = warp::log::logger("warp.logger.test.range", sinks.begin(), sinks.end());

	EXPECT_TRUE(stderr_logger);
	EXPECT_TRUE(stdout_logger);
	EXPECT_TRUE(file_logger);
	EXPECT_TRUE(single_sink_logger);
	EXPECT_TRUE(init_list_logger);
	EXPECT_TRUE(range_logger);
	EXPECT_EQ(stderr_logger.name(), "warp.logger.test.stderr");
	EXPECT_EQ(stdout_logger.name(), "warp.logger.test.stdout");
	EXPECT_EQ(file_logger.name(), "warp.logger.test.file");
	EXPECT_EQ(single_sink_logger.name(), "warp.logger.test.single");
	EXPECT_EQ(init_list_logger.name(), "warp.logger.test.list");
	EXPECT_EQ(range_logger.name(), "warp.logger.test.range");
}

TEST(LoggerTest, DefaultLoggerCanBeReplacedAndConfiguredThroughWrapper) {
	auto original = warp::log::default_logger();
	auto test_logger = warp::log::logger::stderr_color("warp.logger.test.default");

	warp::log::set_default_logger(test_logger);
	warp::log::set_level(warp::log::level::warn);
	warp::log::flush_on(warp::log::level::error);

	EXPECT_EQ(warp::log::default_logger().name(), "warp.logger.test.default");
	EXPECT_EQ(warp::log::default_logger().current_level(), warp::log::level::warn);

	warp::log::set_default_logger(original);
}

TEST(LoggerTest, ExplicitSinkLoggerCanInstallItselfAsDefault) {
	auto original = warp::log::default_logger();
	auto test_logger = warp::log::logger::stdout_color("warp.logger.test.set_as_default");

	test_logger.set_as_default();

	EXPECT_EQ(warp::log::default_logger().name(), "warp.logger.test.set_as_default");

	warp::log::set_default_logger(original);
}

} // namespace

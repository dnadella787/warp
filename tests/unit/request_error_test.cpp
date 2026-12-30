#include "server/session/policy/request_header.hpp"

#include <boost/asio/ssl/error.hpp>
#include <boost/beast/core/buffers_to_string.hpp>
#include <gtest/gtest.h>

namespace warp::tests {
namespace {
using boost::beast::http::error;
using boost::beast::http::status;

TEST(RequestHeaderTest, OnlyConsumesBufferedBytesBelongingToThisRequest) {
	namespace http = boost::beast::http;
	using server::header_action;
	const std::string header = "POST / HTTP/1.1\r\nExpect: 100-continue\r\n";
	const std::string next = "GET /next HTTP/1.1\r\n\r\n";
	const auto check = [&](const std::string &wire, header_action action, std::string_view body,
	                       std::string_view rest) {
		SCOPED_TRACE(wire);
		http::request_parser<http::string_body> parser;
		boost::beast::flat_buffer buffer;
		buffer.commit(boost::asio::buffer_copy(buffer.prepare(wire.size()), boost::asio::buffer(wire)));
		boost::beast::error_code ec;
		buffer.consume(parser.put(buffer.data(), ec));
		ASSERT_FALSE(ec) << ec.message();
		ASSERT_TRUE(parser.is_header_done());
		EXPECT_EQ(server::inspect_header(parser, buffer, ec), action);
		EXPECT_FALSE(ec) << ec.message();
		EXPECT_EQ(parser.is_done(), action == header_action::finish_read);
		EXPECT_EQ(parser.get().body(), body);
		EXPECT_EQ(boost::beast::buffers_to_string(buffer.data()), rest);
	};
	const auto fixed = header + "Content-Length: 3\r\n\r\n";
	check(fixed + "abc" + next, header_action::finish_read, "abc", next);
	check(fixed + "a", header_action::send_continue, "a", "");
	const auto chunked = header + "Transfer-Encoding: chunked\r\n\r\n";
	check(chunked + "3\r\nabc\r\n0\r\n\r\n" + next, header_action::finish_read, "abc", next);
	check(chunked + "3\r", header_action::send_continue, "", "3\r");
	check(header + "\r\n" + next, header_action::finish_read, "", next);
	check("POST / HTTP/1.0\r\nExpect: 100-continue\r\nContent-Length: 3\r\n\r\n", header_action::read_body, "", "");
	check("POST / HTTP/1.1\r\nContent-Length: 3\r\n\r\na", header_action::read_body, "a", "");
}

TEST(RequestErrorTest, CreatesFinalEmptyResponseForRequestParserFailures) {
	for (const auto &[ec, expected] :
	     {std::pair {error::bad_line_ending, status::bad_request},
	      std::pair {error::bad_chunk_extension, status::bad_request},
	      std::pair {error::header_limit, status::request_header_fields_too_large},
	      std::pair {error::header_field_value_too_large, status::request_header_fields_too_large},
	      std::pair {error::body_limit, status::payload_too_large}}) {
		const auto write = server::request_error_response(ec, 10);
		if (!write)
			FAIL() << "Missing response for " << make_error_code(ec).message();
		EXPECT_TRUE(write->close_after_write);
		EXPECT_EQ(write->response.version(), 10);
		EXPECT_FALSE(write->response.keep_alive());
		EXPECT_EQ(write->response.result(), expected);
		EXPECT_EQ(write->response[boost::beast::http::field::content_length], "0");
	}
}

TEST(RequestErrorTest, NoHttpResponseForDisconnectCancellationTimeoutTlsOrInternalErrors) {
	const boost::beast::error_code errors[] = {error::end_of_stream,
	                                           error::partial_message,
	                                           error::bad_alloc,
	                                           error::stale_parser,
	                                           boost::asio::error::connection_reset,
	                                           boost::asio::error::operation_aborted,
	                                           boost::beast::error::timeout,
	                                           boost::asio::ssl::error::stream_truncated};
	for (auto ec : errors)
		EXPECT_FALSE(server::request_error_response(ec, 11)) << ec.message();
}
} // namespace
} // namespace warp::tests

#include "server/session/policy/request_error.hpp"

#include <boost/asio/ssl/error.hpp>
#include <gtest/gtest.h>

namespace warp::tests {
namespace {
using boost::beast::http::error;
using boost::beast::http::status;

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

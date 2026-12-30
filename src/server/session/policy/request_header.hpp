#pragma once

#include <cstdint>

#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/http.hpp>

#include "request_error.hpp"

namespace warp::server {

enum class header_action : std::uint8_t {
	finish_read,
	read_body,
	send_continue,
	expectation_failed
};

inline header_action inspect_header(boost::beast::http::request_parser<boost::beast::http::string_body> &parser,
                                    boost::beast::flat_buffer &buffer, boost::beast::error_code &ec) {
	namespace http = boost::beast::http;
	// Beast can finish a request with a non-final or missing chunked coding as if it had no body.
	// RFC 9112 §6.3 requires rejecting it before trailing bytes can become the next request.
	const auto &req = parser.get();
	if (!parser.chunked() && req.find(http::field::transfer_encoding) != req.end()) {
		ec = http::error::bad_transfer_encoding;
		return header_action::finish_read;
	}

	bool expect_continue = false;
	auto [field, end] = req.equal_range(http::field::expect);
	for (; field != end; ++field) {
		const http::opt_token_list values {field->value()};
		auto token = values.begin();
		for (; token != values.end(); ++token) {
			if (!boost::beast::iequals(*token, "100-continue"))
				return header_action::expectation_failed;
			expect_continue = true;
		}
		if (token.error())
			return header_action::expectation_failed;
	}

	// A header read may also have received the body and part of the next request.
	// Let Beast determine the boundary before deciding whether a 100 is needed.
	if (!parser.is_done() && buffer.size() != 0) {
		parser.eager(true);
		buffer.consume(parser.put(buffer.data(), ec));
		if (ec == http::error::need_more)
			ec.clear();
	}
	if (ec || parser.is_done())
		return header_action::finish_read;
	if (expect_continue && req.version() == 11)
		return header_action::send_continue;
	return header_action::read_body;
}

inline pending_write continue_response() {
	return pending_write {.response = response {boost::beast::http::status::continue_, 11}, .interim = true};
}

} // namespace warp::server

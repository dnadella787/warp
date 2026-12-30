#pragma once

#include "connection_close_policy.h"

namespace warp::server {

inline pending_write request_error_response(boost::beast::http::status result, unsigned version) {
	response resp {result, version};
	resp.keep_alive(false);
	resp.prepare_payload();
	return pending_write {.response = std::move(resp), .close_after_write = true};
}

inline std::optional<pending_write> request_error_response(boost::beast::error_code ec, unsigned version) {
	using boost::beast::http::error;
	using boost::beast::http::status;

	status result;
	if (ec == error::body_limit)
		result = status::payload_too_large;
	else if (ec == error::header_limit || ec == error::header_field_name_too_large ||
	         ec == error::header_field_value_too_large || ec == error::bad_obs_fold)
		result = status::request_header_fields_too_large;
	else if (ec == error::bad_line_ending || ec == error::bad_method || ec == error::bad_target ||
	         ec == error::bad_version || ec == error::bad_field || ec == error::bad_value ||
	         ec == error::bad_content_length || ec == error::multiple_content_length ||
	         ec == error::bad_transfer_encoding || ec == error::bad_chunk || ec == error::bad_chunk_extension)
		result = status::bad_request;
	else
		return std::nullopt;

	return request_error_response(result, version);
}

} // namespace warp::server

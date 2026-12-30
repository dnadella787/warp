#pragma once

#include "warp/http/detail/type_traits.hpp"
#include "warp/http/http.hpp"
#include "warp/http/response_builder.hpp"
#include "warp/server/router/route_fixed_string.hpp"

#include <boost/json/value_from.hpp>
#include <boost/json/value_to.hpp>

#if defined(__APPLE__)
#include <fast_float/fast_float.h>
#endif

#include <cctype>
#include <charconv>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace warp::http {

inline std::string append_validation_path(std::string_view prefix, std::string_view field_name) {
	if (prefix.empty()) {
		return std::string(field_name);
	}

	std::string path;
	path.reserve(prefix.size() + 1 + field_name.size());
	path.append(prefix);
	path.push_back('.');
	path.append(field_name);
	return path;
}

namespace detail {

template <typename T>
inline constexpr bool always_false_type = false;

struct binding_error {
	boost::beast::http::status status {boost::beast::http::status::bad_request};
	std::string code;
	std::string message;
};

inline binding_error make_bad_request(std::string code, std::string message) {
	return binding_error {
	    .status = boost::beast::http::status::bad_request, .code = std::move(code), .message = std::move(message)};
}

inline binding_error make_unsupported_media_type(std::string code, std::string message) {
	return binding_error {.status = boost::beast::http::status::unsupported_media_type,
	                      .code = std::move(code),
	                      .message = std::move(message)};
}

inline binding_error make_validation_error(std::string_view location_name, std::string_view field_name,
                                           std::string message, std::string_view field_path_prefix = {}) {
	return make_bad_request("constraint_violation", "invalid " + std::string(location_name) + " '" +
	                                                    append_validation_path(field_path_prefix, field_name) +
	                                                    "': " + std::move(message));
}

template <typename T>
concept validated_numeric_type =
    (std::integral<std::remove_cvref_t<T>> || std::floating_point<std::remove_cvref_t<T>>) &&
    !std::same_as<std::remove_cvref_t<T>, bool>;

template <validated_numeric_type T>
std::string format_validation_number(T value) {
	return std::to_string(value);
}

} // namespace detail

using binding_error = detail::binding_error;

template <typename T>
class parse_result {
public:
	static parse_result success(T value) {
		return parse_result(std::move(value));
	}

	static parse_result failure(binding_error error) {
		return parse_result(std::move(error));
	}

	[[nodiscard]] bool has_value() const noexcept {
		return std::holds_alternative<T>(storage_);
	}

	[[nodiscard]] T &value() & {
		return std::get<T>(storage_);
	}

	[[nodiscard]] const T &value() const & {
		return std::get<T>(storage_);
	}

	[[nodiscard]] T &&value() && {
		return std::move(std::get<T>(storage_));
	}

	[[nodiscard]] const binding_error &error() const & {
		return std::get<binding_error>(storage_);
	}

	[[nodiscard]] binding_error &&error() && {
		return std::get<binding_error>(std::move(storage_));
	}

private:
	explicit parse_result(T value) : storage_(std::move(value)) {
	}

	explicit parse_result(binding_error error) : storage_(std::move(error)) {
	}

	std::variant<T, binding_error> storage_;
};

namespace detail {

inline response to_error_response(const binding_error &error, unsigned version = 11) {
	auto body = body_builder().set("error", error.message);
	if (!error.code.empty()) {
		body.set("code", error.code);
	}
	return response_builder().status(error.status).version(version).body(body.build()).build();
}

inline response to_bad_request_response(const binding_error &error, unsigned version = 11) {
	return to_error_response(error, version);
}

} // namespace detail

template <typename T>
struct response_contract_traits;

namespace detail {

template <typename T>
constexpr std::string_view scalar_type_name() {
	if constexpr (std::is_same_v<T, std::string>) {
		return "string";
	} else if constexpr (std::is_same_v<T, std::int64_t>) {
		return "int64";
	} else if constexpr (std::is_same_v<T, std::uint64_t>) {
		return "uint64";
	} else if constexpr (std::is_same_v<T, int>) {
		return "int";
	} else if constexpr (std::is_same_v<T, bool>) {
		return "bool";
	} else if constexpr (std::is_same_v<T, double>) {
		return "double";
	} else {
		return "value";
	}
}

template <typename T>
parse_result<T> parse_scalar_impl(std::string_view value, std::string_view field_name, std::string_view location_name) {
	if constexpr (std::is_same_v<T, std::string>) {
		return parse_result<T>::success(std::string(value));
	} else if constexpr (std::is_same_v<T, bool>) {
		if (value == "true" || value == "1") {
			return parse_result<T>::success(true);
		}
		if (value == "false" || value == "0") {
			return parse_result<T>::success(false);
		}
		return parse_result<T>::failure(make_bad_request("invalid_scalar", "invalid " + std::string(location_name) +
		                                                                       " '" + std::string(field_name) +
		                                                                       "': expected bool"));
	} else if constexpr (std::is_integral_v<T>) {
		T parsed {};
		const auto *begin = value.data();
		const auto *end = value.data() + value.size();
		const auto [ptr, ec] = std::from_chars(begin, end, parsed);
		if (ec == std::errc() && ptr == end) {
			return parse_result<T>::success(parsed);
		}
		return parse_result<T>::failure(make_bad_request(
		    "invalid_scalar", "invalid " + std::string(location_name) + " '" + std::string(field_name) +
		                          "': expected " + std::string(scalar_type_name<T>())));
	} else if constexpr (std::is_same_v<T, double>) {
		double parsed {};
		const auto *begin = value.data();
		const auto *end = value.data() + value.size();
#if defined(__APPLE__)
		const auto [ptr, ec] = fast_float::from_chars(begin, end, parsed);
#else
		const auto [ptr, ec] = std::from_chars(begin, end, parsed);
#endif
		if (ec == std::errc() && ptr == end && std::isfinite(parsed)) {
			return parse_result<T>::success(parsed);
		}
		return parse_result<T>::failure(make_bad_request("invalid_scalar", "invalid " + std::string(location_name) +
		                                                                       " '" + std::string(field_name) +
		                                                                       "': expected double"));
	} else {
		static_assert(detail::always_false_type<T>, "unsupported scalar type");
	}
}

} // namespace detail

template <typename Contract>
concept request_contract = requires(const request &req) {
	typename Contract::request_type;
	{ Contract::parse(req) } -> std::same_as<parse_result<typename Contract::request_type>>;
};

namespace detail {

inline std::optional<binding_error> request_target_binding_error(const request &req) {
	if (!req.target_error().has_value()) {
		return std::nullopt;
	}
	return make_bad_request(req.target_error()->code, req.target_error()->message);
}

inline bool is_json_content_type(std::string_view content_type) {
	auto trim_ows = [](std::string_view value) {
		while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) {
			value.remove_prefix(1);
		}
		while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) {
			value.remove_suffix(1);
		}
		return value;
	};

	auto lowercase = [](std::string_view value) {
		std::string lowered;
		lowered.reserve(value.size());
		for (char c : value) {
			lowered.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
		}
		return lowered;
	};

	auto value = trim_ows(content_type);
	if (const auto semicolon = value.find(';'); semicolon != std::string_view::npos) {
		value = value.substr(0, semicolon);
	}
	value = trim_ows(value);
	const auto slash = value.find('/');
	if (slash == std::string_view::npos) {
		return false;
	}
	const auto type = lowercase(trim_ows(value.substr(0, slash)));
	const auto subtype = lowercase(trim_ows(value.substr(slash + 1)));
	if (type.empty() || subtype.empty() || subtype.find('/') != std::string::npos) {
		return false;
	}
	if (type == "application" && subtype == "json") {
		return true;
	}
	if (subtype.size() <= 5) {
		return false;
	}
	return subtype.ends_with("+json");
}

inline bool status_forbids_body(boost::beast::http::status status) {
	const auto code = static_cast<unsigned>(status);
	return (code >= 100 && code < 200) || code == 204 || code == 205 || code == 304;
}

template <typename T>
parse_result<T> required_path_param_unchecked(const request &req, std::string_view name) {
	const auto value = req.path_param(name);
	if (!value.has_value()) {
		return parse_result<T>::failure(detail::make_bad_request(
		    "missing_path_parameter", "missing required path parameter '" + std::string(name) + "'"));
	}
	return detail::parse_scalar_impl<T>(*value, name, "path parameter");
}

} // namespace detail

template <typename T>
parse_result<T> required_path_param(const request &req, std::string_view name) {
	if (const auto target_error = detail::request_target_binding_error(req); target_error.has_value()) {
		return parse_result<T>::failure(*target_error);
	}
	return detail::required_path_param_unchecked<T>(req, name);
}

namespace detail {

template <typename T>
parse_result<T> required_query_param_unchecked(const request &req, std::string_view name) {
	const auto value = req.query_param(name);
	if (!value.has_value()) {
		return parse_result<T>::failure(detail::make_bad_request(
		    "missing_query_parameter", "missing required query parameter '" + std::string(name) + "'"));
	}
	return detail::parse_scalar_impl<T>(*value, name, "query parameter");
}

} // namespace detail

template <typename T>
parse_result<T> required_query_param(const request &req, std::string_view name) {
	if (const auto target_error = detail::request_target_binding_error(req); target_error.has_value()) {
		return parse_result<T>::failure(*target_error);
	}
	return detail::required_query_param_unchecked<T>(req, name);
}

namespace detail {

template <typename T>
parse_result<std::optional<T>> optional_query_param_unchecked(const request &req, std::string_view name) {
	const auto value = req.query_param(name);
	if (!value.has_value()) {
		return parse_result<std::optional<T>>::success(std::nullopt);
	}
	auto parsed = detail::parse_scalar_impl<T>(*value, name, "query parameter");
	if (!parsed.has_value()) {
		return parse_result<std::optional<T>>::failure(std::move(parsed).error());
	}
	return parse_result<std::optional<T>>::success(std::move(parsed).value());
}

} // namespace detail

template <typename T>
parse_result<std::optional<T>> optional_query_param(const request &req, std::string_view name) {
	if (const auto target_error = detail::request_target_binding_error(req); target_error.has_value()) {
		return parse_result<std::optional<T>>::failure(*target_error);
	}
	return detail::optional_query_param_unchecked<T>(req, name);
}

template <typename T>
parse_result<T> required_header_param(const request &req, std::string_view name) {
	const auto value = req.header_param(name);
	if (!value.has_value()) {
		return parse_result<T>::failure(
		    detail::make_bad_request("missing_header", "missing required header '" + std::string(name) + "'"));
	}
	return detail::parse_scalar_impl<T>(*value, name, "header");
}

template <typename T>
parse_result<std::optional<T>> optional_header_param(const request &req, std::string_view name) {
	const auto value = req.header_param(name);
	if (!value.has_value()) {
		return parse_result<std::optional<T>>::success(std::nullopt);
	}
	auto parsed = detail::parse_scalar_impl<T>(*value, name, "header");
	if (!parsed.has_value()) {
		return parse_result<std::optional<T>>::failure(std::move(parsed).error());
	}
	return parse_result<std::optional<T>>::success(std::move(parsed).value());
}

template <typename T>
parse_result<T> json_body(const request &req) {
	const auto content_type = req.header_param("Content-Type");
	if (!content_type.has_value() || !detail::is_json_content_type(*content_type)) {
		return parse_result<T>::failure(
		    detail::make_unsupported_media_type("unsupported_media_type", "expected Content-Type application/json"));
	}
	if (req.body().empty()) {
		return parse_result<T>::failure(detail::make_bad_request("missing_body", "missing JSON request body"));
	}
	auto parsed_json = req.try_json_body();
	if (!parsed_json.has_value()) {
		return parse_result<T>::failure(detail::make_bad_request("invalid_json", "invalid JSON request body"));
	}
	try {
		return parse_result<T>::success(boost::json::value_to<T>(*parsed_json));
	} catch (const std::exception &ex) {
		return parse_result<T>::failure(
		    detail::make_bad_request("json_schema_mismatch", "JSON body schema mismatch: " + std::string(ex.what())));
	}
}

inline std::string append_validation_index(std::string_view prefix, std::size_t index) {
	std::string path;
	path.reserve(prefix.size() + 2 + 20);
	path.append(prefix);
	path.push_back('[');
	path.append(std::to_string(index));
	path.push_back(']');
	return path;
}

inline std::optional<binding_error> validate_min_length(std::string_view location_name, std::string_view field_name,
                                                        std::string_view value, std::size_t min_length,
                                                        std::string_view field_path_prefix = {}) {
	if (value.size() >= min_length) {
		return std::nullopt;
	}
	return detail::make_validation_error(location_name, field_name, "length must be >= " + std::to_string(min_length),
	                                     field_path_prefix);
}

inline std::optional<binding_error> validate_max_length(std::string_view location_name, std::string_view field_name,
                                                        std::string_view value, std::size_t max_length,
                                                        std::string_view field_path_prefix = {}) {
	if (value.size() <= max_length) {
		return std::nullopt;
	}
	return detail::make_validation_error(location_name, field_name, "length must be <= " + std::to_string(max_length),
	                                     field_path_prefix);
}

template <detail::validated_numeric_type Value, detail::validated_numeric_type Limit>
std::optional<binding_error> validate_min_value(std::string_view location_name, std::string_view field_name,
                                                Value value, Limit min_value, std::string_view field_path_prefix = {}) {
	using common_type = std::common_type_t<Value, Limit>;
	if (static_cast<common_type>(value) >= static_cast<common_type>(min_value)) {
		return std::nullopt;
	}
	return detail::make_validation_error(
	    location_name, field_name, "must be >= " + detail::format_validation_number(min_value), field_path_prefix);
}

template <detail::validated_numeric_type Value, detail::validated_numeric_type Limit>
std::optional<binding_error> validate_max_value(std::string_view location_name, std::string_view field_name,
                                                Value value, Limit max_value, std::string_view field_path_prefix = {}) {
	using common_type = std::common_type_t<Value, Limit>;
	if (static_cast<common_type>(value) <= static_cast<common_type>(max_value)) {
		return std::nullopt;
	}
	return detail::make_validation_error(
	    location_name, field_name, "must be <= " + detail::format_validation_number(max_value), field_path_prefix);
}

namespace detail {

template <typename MemberPtr>
struct binding_member_object_pointer_traits;

template <typename Class, typename Value>
struct binding_member_object_pointer_traits<Value Class::*> {
	using class_type = Class;
	using value_type = std::remove_cv_t<Value>;
};

template <typename Class, typename Value, auto Setter>
struct member_setter {
	using class_type = Class;
	using value_type = Value;

	static_assert(std::is_invocable_v<decltype(Setter), class_type &, value_type>,
	              "member_setter requires an invocable setter with signature compatible with (Class&, Value)");

	static void set(class_type &out, value_type value) noexcept(noexcept(std::invoke(Setter, out, std::move(value)))) {
		static_cast<void>(std::invoke(Setter, out, std::move(value)));
	}
};

template <auto Setter>
using deduced_member_setter = member_setter<typename member_function_traits<decltype(Setter)>::class_type,
                                            typename member_function_traits<decltype(Setter)>::argument_type, Setter>;

template <auto Member>
struct deduced_member_accessor {
	using traits = binding_member_object_pointer_traits<decltype(Member)>;
	using class_type = typename traits::class_type;
	using value_type = typename traits::value_type;

	static void set(class_type &out, value_type value) noexcept(noexcept(out.*Member = std::move(value))) {
		out.*Member = std::move(value);
	}
};

} // namespace detail

// request_fields checks target errors once, then uses parse_unchecked for each
// path/query field. Handwritten routes can still omit a required field.
template <typename Accessor, fixed_string Name>
struct path_binding {
	using request_type = Accessor::class_type;
	using value_type = Accessor::value_type;

	static_assert(!detail::optional_value_traits<value_type>::is_optional,
	              "path bindings must target a non-optional member");

	static parse_result<value_type> parse(const request &req) {
		return required_path_param<value_type>(req, Name.view());
	}

	static parse_result<value_type> parse_unchecked(const request &req) {
		return detail::required_path_param_unchecked<value_type>(req, Name.view());
	}

	static void set(request_type &out, value_type value) {
		Accessor::set(out, std::move(value));
	}
};

template <typename Accessor, fixed_string Name>
struct query_binding {
	using request_type = typename Accessor::class_type;
	using value_type = typename Accessor::value_type;
	using scalar_type = typename detail::optional_value_traits<value_type>::value_type;

	static parse_result<value_type> parse(const request &req) {
		if constexpr (detail::optional_value_traits<value_type>::is_optional) {
			return optional_query_param<scalar_type>(req, Name.view());
		} else {
			return required_query_param<value_type>(req, Name.view());
		}
	}

	static parse_result<value_type> parse_unchecked(const request &req) {
		if constexpr (detail::optional_value_traits<value_type>::is_optional) {
			return detail::optional_query_param_unchecked<scalar_type>(req, Name.view());
		} else {
			return detail::required_query_param_unchecked<value_type>(req, Name.view());
		}
	}

	static void set(request_type &out, value_type value) {
		Accessor::set(out, std::move(value));
	}
};

template <typename Accessor, fixed_string Name>
struct header_binding {
	using request_type = typename Accessor::class_type;
	using value_type = typename Accessor::value_type;
	using scalar_type = typename detail::optional_value_traits<value_type>::value_type;

	static parse_result<value_type> parse(const request &req) {
		if constexpr (detail::optional_value_traits<value_type>::is_optional) {
			return optional_header_param<scalar_type>(req, Name.view());
		} else {
			return required_header_param<value_type>(req, Name.view());
		}
	}

	static void set(request_type &out, value_type value) {
		Accessor::set(out, std::move(value));
	}
};

template <typename Accessor>
struct json_body_binding {
	using request_type = typename Accessor::class_type;
	using value_type = typename Accessor::value_type;

	static_assert(!detail::optional_value_traits<value_type>::is_optional,
	              "JSON body bindings must target a non-optional member");

	static parse_result<value_type> parse(const request &req) {
		return json_body<value_type>(req);
	}

	static void set(request_type &out, value_type value) {
		Accessor::set(out, std::move(value));
	}
};

template <typename Request, typename Value, auto Setter, fixed_string Name>
using path_member_binding = path_binding<detail::member_setter<Request, Value, Setter>, Name>;

template <typename Request, typename Value, auto Setter, fixed_string Name>
using query_member_binding = query_binding<detail::member_setter<Request, Value, Setter>, Name>;

template <typename Request, typename Value, auto Setter, fixed_string Name>
using header_member_binding = header_binding<detail::member_setter<Request, Value, Setter>, Name>;

template <typename Request, typename Value, auto Setter>
using json_body_member_binding = json_body_binding<detail::member_setter<Request, Value, Setter>>;

template <auto Member, fixed_string Name>
using path_field_binding = path_binding<detail::deduced_member_accessor<Member>, Name>;

template <auto Member, fixed_string Name>
using query_field_binding = query_binding<detail::deduced_member_accessor<Member>, Name>;

template <auto Member, fixed_string Name>
using header_field_binding = header_binding<detail::deduced_member_accessor<Member>, Name>;

template <auto Member>
using json_body_field_binding = json_body_binding<detail::deduced_member_accessor<Member>>;

template <auto Setter, fixed_string Name>
using path_setter_binding = path_binding<detail::deduced_member_setter<Setter>, Name>;

template <auto Setter, fixed_string Name>
using query_setter_binding = query_binding<detail::deduced_member_setter<Setter>, Name>;

template <auto Setter, fixed_string Name>
using header_setter_binding = header_binding<detail::deduced_member_setter<Setter>, Name>;

template <auto Setter>
using json_body_setter_binding = json_body_binding<detail::deduced_member_setter<Setter>>;

template <typename Request, typename... Bindings>
struct request_fields {
	using request_type = Request;

	static_assert((std::is_same_v<Request, typename Bindings::request_type> && ...),
	              "all bindings in a request contract must target the same request type");

	static parse_result<Request> parse(const request &req) {
		if (auto error = detail::request_target_binding_error(req)) {
			return parse_result<Request>::failure(std::move(*error));
		}

		Request out {};
		binding_error error;
		if (!(apply_binding<Bindings>(out, req, error) && ...)) {
			return parse_result<Request>::failure(std::move(error));
		}

		return parse_result<Request>::success(std::move(out));
	}

private:
	template <typename Binding>
	static bool apply_binding(Request &out, const request &req, binding_error &error) {
		auto parsed = parse_binding<Binding>(req);
		if (!parsed.has_value()) {
			error = std::move(parsed).error();
			return false;
		}
		Binding::set(out, std::move(parsed.value()));
		return true;
	}

	template <typename Binding>
	static auto parse_binding(const request &req) {
		if constexpr (requires { Binding::parse_unchecked(req); }) {
			return Binding::parse_unchecked(req);
		} else {
			return Binding::parse(req);
		}
	}
};

template <typename Validator>
concept request_validator = requires(const typename Validator::request_type &value) {
	typename Validator::request_type;
	{ Validator::validate(value) } -> std::same_as<std::optional<binding_error>>;
};

// a type that takes in both the request contract, which is used to bind
// the beast request into the actual typed request object and a request
// validator which runs after the passing logic to validate based on things
// like min or max. If either fails, we returned 400. This logic gets called
// in bind_generated_endpoint when it calls request_contract::parse
template <request_contract BaseContract, request_validator Validator>
    requires std::same_as<typename BaseContract::request_type, typename Validator::request_type>
struct validated_request_contract {
	using request_type = typename BaseContract::request_type;

	static parse_result<request_type> parse(const request &req) {
		auto parsed = BaseContract::parse(req);
		if (!parsed.has_value()) {
			return parsed;
		}

		if (auto error = Validator::validate(parsed.value()); error.has_value()) {
			return parse_result<request_type>::failure(std::move(*error));
		}

		return parsed;
	}
};

template <typename Response>
struct empty_response_contract {
	using response_type = Response;
	static constexpr unsigned status_code = Response::status_code;
	static constexpr bool has_body = false;
};

template <typename ResponseType>
class handler_result {
public:
	handler_result(ResponseType value) : storage_(std::in_place_index<0>, std::move(value)) {
	}

	handler_result(response value) : storage_(std::in_place_index<1>, std::move(value)) {
	}

	[[nodiscard]] bool has_typed_response() const noexcept {
		return std::holds_alternative<ResponseType>(storage_);
	}

	[[nodiscard]] bool has_raw_response() const noexcept {
		return std::holds_alternative<response>(storage_);
	}

	[[nodiscard]] ResponseType &typed_response() & {
		return std::get<ResponseType>(storage_);
	}

	[[nodiscard]] const ResponseType &typed_response() const & {
		return std::get<ResponseType>(storage_);
	}

	[[nodiscard]] ResponseType &&typed_response() && {
		return std::move(std::get<ResponseType>(storage_));
	}

	[[nodiscard]] response &raw_response() & {
		return std::get<response>(storage_);
	}

	[[nodiscard]] const response &raw_response() const & {
		return std::get<response>(storage_);
	}

	[[nodiscard]] response &&raw_response() && {
		return std::move(std::get<response>(storage_));
	}

private:
	std::variant<ResponseType, response> storage_;
};

template <typename ResponseTraits, typename Response>
response serialize_contract_response(Response &&typed, unsigned version) {
	if constexpr (ResponseTraits::has_body) {
		if (detail::status_forbids_body(static_cast<boost::beast::http::status>(ResponseTraits::status_code))) {
			throw std::invalid_argument("response status must not include a body");
		}
		return response_builder()
		    .status(ResponseTraits::status_code)
		    .version(version)
		    .body(boost::json::value_from(ResponseTraits::body(std::forward<Response>(typed))))
		    .build();
	} else {
		return response(static_cast<boost::beast::http::status>(ResponseTraits::status_code), version);
	}
}

inline response normalize_handler_response(response resp, unsigned version, bool keep_alive) {
	resp.version(version);
	resp.keep_alive(keep_alive);
	return resp;
}

} // namespace warp::http

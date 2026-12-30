#pragma once

#include "warp/validation.hpp"

#include <boost/json/object.hpp>
#include <boost/json/value.hpp>
#include <boost/json/value_from.hpp>
#include <boost/json/value_to.hpp>

#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

namespace warp::codegen {

namespace detail {

template <typename Model, typename Descriptor>
void parse_json_field(Model &out, const boost::json::object &obj, const Descriptor &descriptor,
                      std::string_view type_name) {
	const auto *raw = obj.if_contains(descriptor.wire_name);
	if (raw == nullptr) {
		if constexpr (Descriptor::required) {
			throw std::invalid_argument("missing required field '" + std::string(descriptor.wire_name) + "' for " +
			                            std::string(type_name));
		}
		return;
	}

	try {
		out.*descriptor.member = boost::json::value_to<typename Descriptor::value_type>(*raw);
	} catch (const std::exception &ex) {
		throw std::invalid_argument("invalid field '" + std::string(descriptor.wire_name) + "' for " +
		                            std::string(type_name) + ": " + ex.what());
	}
}

} // namespace detail

template <json_contract_type T>
T parse_json_object(const boost::json::value &value) {
	using contract = json_object_contract<T>;
	const auto *obj = value.if_object();
	if (obj == nullptr) {
		throw std::invalid_argument("expected JSON object for " + std::string(contract::type_name));
	}

	T out {};
	std::apply([&](const auto &...fields) { (detail::parse_json_field(out, *obj, fields, contract::type_name), ...); },
	           contract::fields);
	return out;
}

template <json_contract_type T>
void serialize_json_object(boost::json::value &value, T &&input) {
	using contract = json_object_contract<std::remove_cvref_t<T>>;
	boost::json::object obj;
	obj.reserve(std::tuple_size_v<decltype(contract::fields)>);
	// Forward each member separately so rvalue models can donate their fields.
	auto serialize = [&]<typename Descriptor>(const Descriptor &descriptor) {
		auto &&field = std::forward<T>(input).*descriptor.member;
		if constexpr (Descriptor::required) {
			obj[descriptor.wire_name] = boost::json::value_from(std::forward<decltype(field)>(field));
		} else if (field) {
			obj[descriptor.wire_name] = boost::json::value_from(*std::forward<decltype(field)>(field));
		}
	};
	std::apply([&](const auto &...fields) { (serialize(fields), ...); }, contract::fields);
	value = std::move(obj);
}

} // namespace warp::codegen

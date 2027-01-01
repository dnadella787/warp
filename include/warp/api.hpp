#pragma once

#include "warp/codegen/contract.hpp"
#include "warp/model.hpp"
#include "warp/server/router/route_fixed_string.hpp"

namespace warp {
namespace detail {

enum class model_role {
	object,
	request,
	response
};

// GCC does not propagate annotations from the primary template.
template <template <model_role, std::size_t> class Model, model_role Role, std::size_t Index>
inline constexpr bool generated_model<Model<Role, Index>> = true;

consteval void define_models(std::meta::info aggregate_template, const codegen::api_contract &contract) {
	using namespace std::meta;
	auto model_type = [&](model_role role, std::size_t index) {
		return substitute(aggregate_template, {reflect_constant(role), reflect_constant(index)});
	};
	std::vector<info> objects;
	std::vector<info> members;
	auto add = [&](std::string_view name, std::string_view wire, const codegen::contract_type &type, bool required,
	               std::optional<codegen::parameter_location> location = {}) {
		auto leaf = &type;
		std::size_t depth = 0;
		while (leaf->element) {
			leaf = leaf->element;
			++depth;
		}
		auto storage = [&] {
			using enum codegen::value_kind;
			switch (leaf->kind) {
			case string_value:
				return ^^std::string;
			case int64_value:
				using integer = std::int64_t;
				return ^^integer;
			case double_value:
				return ^^double;
			case bool_value:
				return ^^bool;
			case object_value:
				for (std::size_t i = 0; i < objects.size(); ++i)
					if (contract.schemas[i].name == std::string_view(leaf->object_name))
						return objects[i];
				break;
			case enum_value:
			case array_value:
				break;
			}
			throw "Missing Warp schema dependency";
		}();
		for (std::size_t i = 0; i < depth; ++i)
			storage = substitute((^^std::vector), {storage});
		if (!required)
			storage = substitute((^^std::optional), {storage});

		data_member_options options {.name = name};
		auto &annotations = options.annotations;
		annotations.push_back(reflect_constant(wire_name(wire)));
		if (location)
			annotations.push_back(reflect_constant(*location));
		if (leaf->length.min)
			annotations.push_back(reflect_constant(min_length {*leaf->length.min}));
		if (leaf->length.max)
			annotations.push_back(reflect_constant(max_length {*leaf->length.max}));
		auto bounds = [&](auto limits) {
			if (limits.min)
				annotations.push_back(reflect_constant(minimum {*limits.min}));
			if (limits.max)
				annotations.push_back(reflect_constant(maximum {*limits.max}));
		};
		bounds(leaf->integer);
		bounds(leaf->number);
		members.push_back(data_member_spec(storage, options));
	};
	// Normalization emits child schemas before any object containing them.
	for (const auto &schema : contract.schemas) {
		members.clear();
		for (const auto &field : schema.fields)
			add(field.member_name, field.wire_name, field.type, field.required);
		objects.push_back(define_aggregate(model_type(model_role::object, objects.size()), members));
	}
	for (std::size_t i = 0; i < contract.operations.size(); ++i) {
		const auto &op = contract.operations[i];
		members.clear();
		for (const auto &p : op.parameters)
			add(p.member_name, p.wire_name, p.type, p.required, p.location);
		if (op.request_body)
			add("body", "body", *op.request_body, true);
		define_aggregate(model_type(model_role::request, i), members);
		members.clear();
		if (op.response_body)
			add("body", "body", *op.response_body, true);
		define_aggregate(model_type(model_role::response, i), members);
	}
}
} // namespace detail

template <auto &Bytes, std::size_t Size = sizeof(Bytes)>
struct api {
	static_assert(Size <= sizeof(Bytes));
	static constexpr auto contract = codegen::normalize_embedded_yaml({Bytes, Size});

private:
	template <detail::model_role Role, std::size_t Index>
	struct aggregate;
	consteval {
		detail::define_models(^^aggregate, contract);
	}

public:
	template <http::fixed_string... Name>
	using request = aggregate<detail::model_role::request, &contract.operation(Name...) - contract.operations.data>;
	template <http::fixed_string... Name>
	using response = aggregate<detail::model_role::response, &contract.operation(Name...) - contract.operations.data>;
};
} // namespace warp

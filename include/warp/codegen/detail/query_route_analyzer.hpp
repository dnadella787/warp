#pragma once

#include "warp/codegen/detail/model.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "warp/codegen/detail/model_diagnostics.hpp"
#include "warp/server/router/detail/query_ambiguity.hpp"

namespace warp::codegen::detail {

// Descriptors borrow the group and endpoint only during normalization.
constexpr std::vector<http::query_constraint_descriptor>
effective_query_route_constraints(const query_route_model &route, const route_group_model &group) {
	std::vector<http::query_constraint_descriptor> result;
	for (const auto &name : group.routing_query_parameters) {
		const auto it = std::ranges::find(route.constraints, name, &http::compiled_query_constraint::name);
		if (it == route.constraints.end()) {
			result.push_back({name, http::query_constraint_presence::forbidden, {}});
		} else {
			result.push_back({it->name, it->presence, it->value});
		}
	}
	return result;
}

constexpr void validate_route_group(resource_model &resource, route_group_model &group) {
	group.query_route_endpoint_indices.clear();
	group.fallback_endpoint_index.reset();
	group.routing_query_parameters.clear();

	for (const auto endpoint_index : group.endpoint_indices) {
		const auto &endpoint = resource.endpoints.at(endpoint_index);
		if (endpoint.query_route.has_value()) {
			group.query_route_endpoint_indices.push_back(endpoint_index);
			for (const auto &constraint : endpoint.query_route->constraints) {
				if (!std::ranges::contains(group.routing_query_parameters, constraint.name)) {
					group.routing_query_parameters.push_back(constraint.name);
				}
			}
			continue;
		}

		if (group.fallback_endpoint_index.has_value()) {
			fail(endpoint.span, "model.duplicate_route",
			     "duplicate route '" + group.path + "' for method " + std::string(to_string(group.method)) +
			         " requires deterministic query constraints or a single fallback endpoint");
		}
		group.fallback_endpoint_index = endpoint_index;
	}

	for (std::size_t i = 0; i < group.query_route_endpoint_indices.size(); ++i) {
		const auto left_index = group.query_route_endpoint_indices[i];
		const auto &left_endpoint = resource.endpoints.at(left_index);
		const auto left_constraints = effective_query_route_constraints(*left_endpoint.query_route, group);
		for (std::size_t j = i + 1; j < group.query_route_endpoint_indices.size(); ++j) {
			const auto right_index = group.query_route_endpoint_indices[j];
			const auto &right_endpoint = resource.endpoints.at(right_index);
			const auto right_constraints = effective_query_route_constraints(*right_endpoint.query_route, group);
			if (http::detail::query_routes_are_ambiguous(left_constraints, right_constraints)) {
				fail(right_endpoint.span, "model.ambiguous_query_route",
				     "query-aware routes '" + left_endpoint.endpoint_name + "' and '" + right_endpoint.endpoint_name +
				         "' for " + std::string(to_string(group.method)) + " " + group.path +
				         " accept overlapping query parameter sets");
			}
		}
	}
}

constexpr std::optional<query_route_model> build_query_route(const request_model &request, const std::string &spec_name,
                                                             source_span span) {
	query_route_model query_route;
	query_route.span = span;
	query_route.spec_name = spec_name;
	bool has_required_constraint = false;

	for (const auto &parameter : request.parameters) {
		if (parameter.location != parameter_location::query) {
			continue;
		}
		query_route.constraints.push_back(warp::http::compiled_query_constraint {
		    .name = parameter.source_name,
		    .presence = parameter.required ? warp::http::query_constraint_presence::required
		                                   : warp::http::query_constraint_presence::optional,
		});
		has_required_constraint = has_required_constraint || parameter.required;
	}

	if (!has_required_constraint) {
		return std::nullopt;
	}
	warp::http::detail::sort_compiled_query_constraints(query_route.constraints);
	return query_route;
}

} // namespace warp::codegen::detail

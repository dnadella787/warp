#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "warp/http/http.hpp"
#include "warp/server/router/query_constraints.hpp"
#include "warp/http/string_map.hpp"
#include "compiled_route.hpp"
#include "warp/server/router/detail/query_ambiguity.hpp"

namespace warp::server {

class registry {
public:
	struct route_id {
		std::size_t value {};

		[[nodiscard]] std::size_t index() const noexcept {
			return value;
		}

		friend bool operator==(const route_id &, const route_id &) = default;
	};

	struct route_match {
		route_id id;
	};

	registry() = default;
	registry(const registry &other);
	registry &operator=(const registry &other);
	registry(registry &&) noexcept = default;
	registry &operator=(registry &&) noexcept = default;
	[[nodiscard]] std::optional<route_match> find(http::request &req) const;
	[[nodiscard]] route_id add(http::method verb, std::string_view path,
	                           const std::vector<http::query_constraint_descriptor> &query_constraints);

private:
	// how the {userId} style path params are represented internally
	struct route_parameter {
		std::size_t index {}; // index in the route path i.e. /users/{userId} would make userId have index of 1
		std::string name;     // name of the param, i.e. userId here
	};

	struct route_entry {
		route_id id {};
		std::vector<route_parameter> parameters;                        // child parameter based nodes
		std::vector<http::compiled_query_constraint> query_constraints; // query params
	};

	struct node {
		http::transparent_string_map<std::unique_ptr<node>> literal_children;
		std::unique_ptr<node> parameter_child;
		std::vector<route_entry> routes;
	};

	struct method_hash {
		[[nodiscard]] std::size_t operator()(http::method verb) const noexcept;
	};

	[[nodiscard]] route_id add_compiled(http::compiled_route route);
	static node clone_node(const node &source);
	[[nodiscard]] static http::compiled_route parse_registered_route(http::method verb, std::string_view route);
	[[nodiscard]] static const route_entry *match_route(const node &root, const http::request &req,
	                                                    const std::vector<std::string_view> &segments,
	                                                    std::size_t segment_index = 0);
	[[nodiscard]] static const route_entry *match_leaf_routes(const node &current, const http::request &req);
	[[nodiscard]] static std::optional<http::detail::query_constraint_match_score>
	match_query_constraints(const route_entry &route, const http::request &req);
	[[nodiscard]] static bool is_better_match(const route_entry &candidate,
	                                          http::detail::query_constraint_match_score candidate_score,
	                                          const route_entry &current_best,
	                                          http::detail::query_constraint_match_score current_best_score);
	static void apply_path_params(http::request &req, const std::vector<std::string_view> &segments,
	                              const route_entry &route);

	std::unordered_map<http::method, node, method_hash> method_roots_;
	std::size_t next_route_id_ {};
};

} // namespace warp::server

#include "registry.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace warp::server {

namespace {

void normalize_compiled_query_constraints(std::vector<http::compiled_query_constraint> &constraints) {
	http::detail::sort_compiled_query_constraints(constraints);
	for (std::size_t i = 1; i < constraints.size(); ++i) {
		if (constraints[i - 1].name == constraints[i].name) {
			throw std::invalid_argument("route query constraint names must be unique");
		}
	}
}

http::compiled_route compile_typed_route(http::method verb, std::string_view path,
                                         const std::vector<http::query_constraint_descriptor> &query_constraints) {
	http::compiled_route route {
	    .verb = verb,
	    .pattern = http::parse_route_pattern(path),
	};
	route.query_constraints.reserve(query_constraints.size());
	for (const auto &descriptor : query_constraints) {
		http::compiled_query_constraint constraint {
		    .name = std::string(descriptor.name),
		    .presence = descriptor.presence,
		};
		if (descriptor.exact_value.has_value()) {
			constraint.value = std::string(descriptor.exact_value.value());
		}
		route.query_constraints.push_back(std::move(constraint));
	}
	normalize_compiled_query_constraints(route.query_constraints);
	return route;
}

} // namespace

registry::registry(const registry &other) : next_route_id_(other.next_route_id_) {
	method_roots_.reserve(other.method_roots_.size());
	for (const auto &[verb, root] : other.method_roots_) {
		method_roots_.emplace(verb, clone_node(root));
	}
}

registry &registry::operator=(const registry &other) {
	if (this == &other) {
		return *this;
	}

	method_roots_.clear();
	method_roots_.reserve(other.method_roots_.size());
	for (const auto &[verb, root] : other.method_roots_) {
		method_roots_.emplace(verb, clone_node(root));
	}
	next_route_id_ = other.next_route_id_;
	return *this;
}

registry::route_id registry::add(http::method verb, std::string_view path,
                                 const std::vector<http::query_constraint_descriptor> &query_constraints) {
	return add_compiled(compile_typed_route(verb, path, query_constraints));
}

registry::route_id registry::add_compiled(http::compiled_route route) {
	auto &root = method_roots_[route.verb]; // method separated bucket
	auto *current = &root;
	const route_id id {next_route_id_++};

	std::vector<route_parameter> parameters;
	parameters.reserve(route.pattern.segments.size());

	for (std::size_t i = 0; i < route.pattern.segments.size(); ++i) {
		const auto &segment = route.pattern.segments[i];
		// if it's a literal (like /users) just try adding it to the map, either way
		// get an iterator to the corresponding node for the literal and move
		// current to it before going to the next
		if (segment.kind == http::route_segment_kind::literal) {
			auto [it, _] = current->literal_children.try_emplace(segment.text, std::make_unique<node>());
			current = it->second.get();
			continue;
		}

		// if this current node does not have a child parameter node (i.e. /users/{userId})
		// then we create a new parameter node for the one that needs to be created (since
		// we know it's not a literal, it's a param)
		if (!current->parameter_child)
			current->parameter_child = std::make_unique<node>();
		// move to the parameter child node of the previous node (each node can have both a param and literal child)
		current = current->parameter_child.get();
		// append the path param to the list since you can have /users/{userId} or /users/{friendId}/remove
		parameters.push_back(route_parameter {.index = i, .name = segment.text});
	}

	// if any two requests have the same method verb, path, and query parameters (including required
	// or optional ones) then we have a duplicate, throw err
	for (const auto &existing : current->routes) {
		if (existing.query_constraints == route.query_constraints)
			throw std::invalid_argument("duplicate route pattern for method, normalized path shape, and query shape");
	}

	// if there is no preexisting route with the same constraints,
	// add it as one of the entries on this node
	current->routes.push_back(route_entry {
	    .id = id,
	    .parameters = std::move(parameters),
	    .query_constraints = std::move(route.query_constraints),
	});
	return id;
}

std::optional<registry::route_match> registry::find(http::request &req) const {
	req.set_path_params({});

	// search by http method first (i.e. GET, PUT, etc.)
	const auto it = method_roots_.find(req.method());
	if (it == method_roots_.end()) {
		return std::nullopt;
	}

	std::vector<std::string_view> segments;
	try {
		// split the path by '/' i.e. /users/bob into ['users', 'bob']
		segments = http::split_route_path_views(req.path());
	} catch (const std::invalid_argument &) {
		return std::nullopt;
	}

	// now try to match the path list using the method root trie node. If we find a
	// match, return the ID that is expected in the executor table. if there is an
	// error just return it and let the session dump it back to client as 400
	if (const auto *route = match_route(it->second, req, segments)) {
		apply_path_params(req, segments, *route);
		return route_match {.id = route->id};
	}

	return std::nullopt;
}

std::size_t registry::method_hash::operator()(http::method verb) const noexcept {
	return std::hash<unsigned> {}(static_cast<unsigned>(verb));
}

registry::node registry::clone_node(const node &source) {
	node copy;
	for (const auto &[literal, child] : source.literal_children) {
		copy.literal_children.emplace(literal, std::make_unique<node>(clone_node(*child)));
	}
	if (source.parameter_child) {
		copy.parameter_child = std::make_unique<node>(clone_node(*source.parameter_child));
	}
	copy.routes = source.routes;
	return copy;
}

http::compiled_route registry::parse_registered_route(http::method verb, std::string_view route) {
	http::compiled_route parsed {
	    .verb = verb,
	    .pattern = http::parse_route_pattern(http::strip_query_string(route)),
	};
	const auto query_pos = route.find('?');
	if (query_pos == std::string_view::npos)
		return parsed;

	const auto raw_query = route.substr(query_pos + 1);
	std::size_t start = 0;
	while (start < raw_query.size()) {
		const auto end = raw_query.find('&', start);
		const auto token =
		    raw_query.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
		if (!token.empty()) {
			const auto eq = token.find('=');
			auto key = http::try_decode_query_component(token.substr(0, eq));
			if (!key.has_value() || key->empty())
				throw std::invalid_argument("route query constraint names must be non-empty and valid");

			auto presence = http::query_constraint_presence::required;
			if (key->front() == '!') {
				presence = http::query_constraint_presence::forbidden;
				key->erase(key->begin());
			} else if (key->front() == '~') {
				presence = http::query_constraint_presence::optional;
				key->erase(key->begin());
			}
			if (key->empty()) {
				throw std::invalid_argument("route query constraint names must be non-empty and valid");
			}

			const auto raw_value = eq == std::string_view::npos
			                           ? std::optional<std::string> {}
			                           : http::try_decode_query_component(token.substr(eq + 1));
			if (eq != std::string_view::npos && !raw_value.has_value())
				throw std::invalid_argument("route query constraint values must use valid percent-encoding");

			parsed.query_constraints.push_back(http::compiled_query_constraint {
			    .name = std::move(*key),
			    .presence = presence,
			    .value = std::move(raw_value),
			});
		}

		if (end == std::string_view::npos) {
			break;
		}
		start = end + 1;
	}

	normalize_compiled_query_constraints(parsed.query_constraints);

	return parsed;
}

const registry::route_entry *registry::match_route(const node &root, const http::request &req,
                                                   const std::vector<std::string_view> &segments,
                                                   std::size_t segment_index) {
	// if we traversed the trie till the last segment of the match string, then
	// we treat the current node as a leaf and try to match the request to a route there
	if (segment_index == segments.size()) {
		return match_leaf_routes(root, req);
	}

	// check if the current segment is a literal segment at the current node
	// if it is, then recursively check that next node using the next segment so on and so forth
	const auto &token = segments[segment_index];
	if (auto it = root.literal_children.find(token); it != root.literal_children.end()) {
		if (const auto *literal_match = match_route(*it->second, req, segments, segment_index + 1)) {
			return literal_match;
		}
	}

	// otherwise, check if this node has parameter children, i.e. /users/{userId}
	// if it does, then try to match the next segment against that param child's
	// literal children (or again across the param child's param children).
	if (root.parameter_child) {
		return match_route(*root.parameter_child, req, segments, segment_index + 1);
	}

	// no corresponding param or literal child for the current segment, meaning
	// 404 error
	return nullptr;
}

/**
 * This is the final matching logic, once you reach the end of the split segment
 * you search based on here to see if there is a match
 */
const registry::route_entry *registry::match_leaf_routes(const node &current, const http::request &req) {
	const route_entry *best = nullptr;
	http::detail::query_constraint_match_score best_score {};
	// iterate through all the routes at this node and try to match the query constraints to the
	// request path. The one with the most matches 'wins'
	for (const auto &route : current.routes) {
		const auto score = match_query_constraints(route, req);
		// no score returned indicates not a match to the route at all, we use no score instead of 0 score
		// otherwise, the best will get set on the first run even or even worse, for a 0 score which is possible
		// when you match on a route with no query params GET /users/{userId} will match with score 0
		if (!score.has_value())
			continue;
		// if its the first possible match or the current match is a better match from the previous one,
		// we update the best match thus far
		if (best == nullptr || is_better_match(route, *score, *best, best_score)) {
			best = &route;
			best_score = *score;
		}
	}
	// return the best match
	return best;
}

// assign a matching score for the specific route based on the client request and query params
// the route has; no response indicates no match at all for this route
std::optional<http::detail::query_constraint_match_score> registry::match_query_constraints(const route_entry &route,
                                                                                            const http::request &req) {
	http::detail::query_constraint_match_score score;
	// iterate through each query constraint and try to match it
	for (const auto &constraint : route.query_constraints) {
		// get the actual query param
		const auto actual = req.query_param(constraint.name);
		if (constraint.presence == http::query_constraint_presence::forbidden) {
			// if this query param is forbidden but is passed by client, then we return no score
			if (actual.has_value())
				return std::nullopt;
			// otherwise its considered a match because it was not sent, as required
			++score.matched_constraints;
			continue;
		}

		if (!actual.has_value()) {
			// if the param was not passed but its required, then we return no score
			if (constraint.presence == http::query_constraint_presence::required)
				return std::nullopt;
			// otherwise this param was not passed but its not required so it does not
			// affect the 'matchness' of the request
			continue;
		}

		// if the constraint requires a value
		if (constraint.value.has_value()) {
			// we check that the client passed exact value otherwise it's not a match
			if (*actual != *constraint.value)
				return std::nullopt;
			// otherwise it's an exact constraint match
			++score.matched_exact_constraints;
		}

		// standard match otherwise
		++score.matched_constraints;
	}
	return score;
}

bool registry::is_better_match(const route_entry &candidate, http::detail::query_constraint_match_score candidate_score,
                               const route_entry &current_best,
                               http::detail::query_constraint_match_score current_best_score) {
	// if the matched constraints are not the same, return the one with the higher one
	if (candidate_score.matched_constraints != current_best_score.matched_constraints)
		return candidate_score.matched_constraints > current_best_score.matched_constraints;

	// otherwise, we use the number of matched exact constraints as a tiebreaker
	// think if two paths have required_query name but one has name=Bob, then we can distinguish
	// between the two. Of course exact matched can be outmatched if there are simply more
	// raw query param matches
	if (candidate_score.matched_exact_constraints != current_best_score.matched_exact_constraints)
		return candidate_score.matched_exact_constraints > current_best_score.matched_exact_constraints;

	// if both are an exact same match in, just return the one that was registered first server side
	return candidate.id.index() < current_best.id.index();
}

void registry::apply_path_params(http::request &req, const std::vector<std::string_view> &segments,
                                 const route_entry &route) {
	http::request::parameter_map params;
	params.reserve(route.parameters.size());
	for (const auto &[index, name] : route.parameters) {
		// now we actually decode the path param, the search originally just looks by splitting
		// the string, now we search for invalid strings like /users/%xz for /users/{userId}
		// note that we do the path parsing after matching bc the path param location cannot be known without
		// matching. Query params, you can do easily at request obj construction time and is required
		// for the matching itself.
		auto decoded = warp::http::try_decode_url_component(segments[index]);
		if (!decoded.has_value()) {
			// this error
			req.set_target_error(warp::http::target_parse_error {
			    .code = "malformed_path_parameter",
			    .message = "malformed percent-encoding in path parameter '" + name + "'",
			});
			// we set it to an empty path param and exit
			req.set_path_params({});
			return;
		}
		// add this path param to the request now since its properly parsed.
		params.emplace(name, std::move(*decoded));
	}
	req.set_path_params(std::move(params));
}

} // namespace warp::server

#pragma once

#include "warp/server/router/query_constraints.hpp"
#include <span>

namespace warp::http::detail {

struct query_constraint_match_score {
	std::size_t matched_constraints {};
	std::size_t matched_exact_constraints {};
};

enum class query_value_state {
	absent,
	lhs_exact,
	rhs_exact,
	other_present,
};

[[nodiscard]] constexpr query_constraint_presence constraint_presence(query_constraint_descriptor constraint) noexcept {
	return constraint.presence;
}

[[nodiscard]] constexpr bool constraint_has_exact_value(query_constraint_descriptor constraint) noexcept {
	return constraint.exact_value.has_value();
}

[[nodiscard]] constexpr std::string_view constraint_exact_value(query_constraint_descriptor constraint) noexcept {
	return constraint.exact_value.value_or(std::string_view {});
}

[[nodiscard]] constexpr bool query_constraints_can_overlap(query_constraint_descriptor lhs,
                                                           query_constraint_descriptor rhs) noexcept {
	if (constraint_presence(lhs) == query_constraint_presence::forbidden &&
	    constraint_presence(rhs) == query_constraint_presence::forbidden) {
		return true;
	}
	if (constraint_presence(lhs) == query_constraint_presence::forbidden) {
		return constraint_presence(rhs) != query_constraint_presence::required;
	}
	if (constraint_presence(rhs) == query_constraint_presence::forbidden) {
		return constraint_presence(lhs) != query_constraint_presence::required;
	}
	if (constraint_presence(lhs) != query_constraint_presence::required &&
	    constraint_presence(rhs) != query_constraint_presence::required) {
		return true;
	}
	if (!constraint_has_exact_value(lhs) || !constraint_has_exact_value(rhs)) {
		return true;
	}
	return constraint_exact_value(lhs) == constraint_exact_value(rhs);
}

[[nodiscard]] constexpr bool query_match_scores_equal(query_constraint_match_score lhs,
                                                      query_constraint_match_score rhs) noexcept {
	return lhs.matched_constraints == rhs.matched_constraints &&
	       lhs.matched_exact_constraints == rhs.matched_exact_constraints;
}

[[nodiscard]] constexpr bool exact_value_matches_state(std::string_view exact_value, std::string_view lhs_exact_value,
                                                       std::string_view rhs_exact_value,
                                                       query_value_state state) noexcept {
	switch (state) {
	case query_value_state::absent:
	case query_value_state::other_present:
		return false;
	case query_value_state::lhs_exact:
		return !lhs_exact_value.empty() && exact_value == lhs_exact_value;
	case query_value_state::rhs_exact:
		return !rhs_exact_value.empty() && exact_value == rhs_exact_value;
	}
	return false;
}

[[nodiscard]] constexpr bool
query_constraint_accepts_state(const std::optional<query_constraint_descriptor> &constraint,
                               std::string_view lhs_exact_value, std::string_view rhs_exact_value,
                               query_value_state state) noexcept {
	if (!constraint.has_value()) {
		return true;
	}
	if (constraint_presence(*constraint) == query_constraint_presence::forbidden) {
		return state == query_value_state::absent;
	}
	if (state == query_value_state::absent) {
		return constraint_presence(*constraint) == query_constraint_presence::optional;
	}
	if (!constraint_has_exact_value(*constraint)) {
		return true;
	}
	return exact_value_matches_state(constraint_exact_value(*constraint), lhs_exact_value, rhs_exact_value, state);
}

[[nodiscard]] constexpr query_constraint_match_score
query_constraint_score(const std::optional<query_constraint_descriptor> &constraint, query_value_state state) noexcept {
	if (!constraint.has_value()) {
		return {};
	}
	if (constraint_presence(*constraint) == query_constraint_presence::forbidden) {
		return {.matched_constraints = 1};
	}
	if (state == query_value_state::absent) {
		return {};
	}
	return {
	    .matched_constraints = 1,
	    .matched_exact_constraints = constraint_has_exact_value(*constraint) ? 1U : 0U,
	};
}

[[nodiscard]] constexpr query_constraint_match_score add_query_match_scores(query_constraint_match_score lhs,
                                                                            query_constraint_match_score rhs) noexcept {
	return {
	    .matched_constraints = lhs.matched_constraints + rhs.matched_constraints,
	    .matched_exact_constraints = lhs.matched_exact_constraints + rhs.matched_exact_constraints,
	};
}

using query_descriptors = std::span<const query_constraint_descriptor>;

constexpr std::optional<query_constraint_descriptor> find_query_constraint_descriptor(query_descriptors constraints,
                                                                                      std::string_view name) {
	for (const auto &item : constraints) {
		if (item.name == name)
			return item;
	}
	return std::nullopt;
}

// Visit each name once, including constraints present on only one side.
constexpr bool query_routes_can_tie(query_descriptors lhs, query_descriptors rhs, std::size_t index = 0,
                                    query_constraint_match_score lhs_score = {},
                                    query_constraint_match_score rhs_score = {}) {
	while (index >= lhs.size() && index < lhs.size() + rhs.size() &&
	       find_query_constraint_descriptor(lhs, rhs[index - lhs.size()].name))
		++index;
	if (index == lhs.size() + rhs.size())
		return query_match_scores_equal(lhs_score, rhs_score);
	const auto name = index < lhs.size() ? lhs[index].name : rhs[index - lhs.size()].name;
	const auto lhs_descriptor = find_query_constraint_descriptor(lhs, name);
	const auto rhs_descriptor = find_query_constraint_descriptor(rhs, name);
	const auto lhs_exact_value =
	    lhs_descriptor.has_value() ? lhs_descriptor->exact_value.value_or(std::string_view {}) : std::string_view {};
	const auto rhs_exact_value =
	    rhs_descriptor.has_value() ? rhs_descriptor->exact_value.value_or(std::string_view {}) : std::string_view {};

	constexpr std::array<query_value_state, 4> states {
	    query_value_state::absent,
	    query_value_state::lhs_exact,
	    query_value_state::rhs_exact,
	    query_value_state::other_present,
	};
	for (const auto state : states) {
		if (!query_constraint_accepts_state(lhs_descriptor, lhs_exact_value, rhs_exact_value, state) ||
		    !query_constraint_accepts_state(rhs_descriptor, lhs_exact_value, rhs_exact_value, state)) {
			continue;
		}
		if (query_routes_can_tie(lhs, rhs, index + 1,
		                         add_query_match_scores(lhs_score, query_constraint_score(lhs_descriptor, state)),
		                         add_query_match_scores(rhs_score, query_constraint_score(rhs_descriptor, state)))) {
			return true;
		}
	}
	return false;
}

constexpr bool query_routes_are_ambiguous(query_descriptors lhs, query_descriptors rhs) {
	for (const auto &left : lhs) {
		for (const auto &right : rhs) {
			if (left.name == right.name && !query_constraints_can_overlap(left, right))
				return false;
		}
	}
	return query_routes_can_tie(lhs, rhs);
}
} // namespace warp::http::detail

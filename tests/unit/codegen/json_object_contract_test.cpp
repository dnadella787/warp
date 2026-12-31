#include "warp/json.hpp"

#include <gtest/gtest.h>

#include <boost/json/parse.hpp>
#include <boost/json/serialize.hpp>

#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace json_contract_test_model {

struct[[= warp::model {}]] address {
	std::string city {};
};

struct[[= warp::model {}]] profile {
	std::string display_name {};
};

struct[[= warp::model {}]] user {
	std::string name {};
	std::optional<std::string> nickname {};
	[[= warp::wire_name {"profile"}]] profile profile_data {};
	std::vector<address> addresses {};
};

struct[[= warp::model {}]] validated_request {
	[[ = warp::min_length {3}, = warp::max_length {8} ]] std::string name {};
	[[= warp::max_length {5}]] std::optional<std::string> nickname {};
	[[ = warp::minimum {18}, = warp::maximum {65} ]] std::int64_t age {};
};

} // namespace json_contract_test_model

namespace {

using json_contract_test_model::user;
using json_contract_test_model::validated_request;

struct unrelated {
	int id;
};

struct[[= warp::model {}]] custom {
	[[= warp::minimum {1}]] int id;
};

custom tag_invoke(boost::json::value_to_tag<custom>, const boost::json::value &input) {
	return {boost::json::value_to<int>(input)};
}

void tag_invoke(boost::json::value_from_tag, boost::json::value &out, const custom &input) {
	out = input.id;
}

static_assert(!warp::codegen::json_contract_type<unrelated>);
static_assert(!boost::json::has_value_from<unrelated>::value);
static_assert(!boost::json::has_value_to<unrelated>::value);

TEST(JsonObjectContractTest, ExplicitConversionsWinAndValidationRemainsAvailable) {
	auto value = boost::json::value_to<custom>(boost::json::value(0));
	EXPECT_EQ(boost::json::value_from(value), 0);
	EXPECT_EQ(boost::json::value_from(custom {42}), 42);
	ASSERT_TRUE(warp::validate(value));
}

struct[[= warp::model {}]] nonthrowing {
	int id;
};

boost::system::result<nonthrowing> tag_invoke(boost::json::try_value_to_tag<nonthrowing>, const boost::json::value &v) {
	return nonthrowing {v.is_null() ? 0 : 1};
}

TEST(JsonObjectContractTest, PreservesExplicitNonthrowingConversionForBothEntryPoints) {
	const boost::json::value input = nullptr;
	EXPECT_EQ(boost::json::value_to<nonthrowing>(input).id, 0);
	EXPECT_EQ(boost::json::try_value_to<nonthrowing>(input).value().id, 0);
}

struct[[= warp::model {}]] named_profile {
	[[ = warp::wire_name {"display-name"}, = warp::min_length {3} ]] std::string display_name;
};

struct[[= warp::model {}]] item {
	std::optional<named_profile> profile;
};

struct[[= warp::model {}]] batch {
	std::optional<std::vector<item>> items;
	[[ = warp::minimum {0.1}, = warp::maximum {0.3} ]] double score;
};

TEST(ValidationTest, ReportsFirstRenamedFieldInOptionalArrayBeforeLaterScalar) {
	const auto json = boost::json::parse(
	    R"({"items":[{},{"profile":{"display-name":"Ada"}},{"profile":{"display-name":"Al"}}],"score":0.4})");
	auto value = boost::json::value_to<batch>(json);
	EXPECT_EQ(boost::json::value_from(value), json);
	const auto error = warp::validate(value);
	ASSERT_TRUE(error);
	EXPECT_EQ(error->field_path, "items[2].profile.display-name");
	const auto nested = warp::validate(std::vector<std::vector<batch>> {{}, {value}});
	ASSERT_TRUE(nested);
	EXPECT_EQ(nested->field_path, "[1][0].items[2].profile.display-name");
	value.items.reset();
	const auto next = warp::validate(value);
	ASSERT_TRUE(next);
	EXPECT_EQ(next->field_path, "score");
}

TEST(ValidationTest, PreservesExactDoubleBounds) {
	for (double score : {0.1, 0.3}) {
		EXPECT_FALSE(warp::validate(batch {.score = score}));
	}
	for (double score : {std::nextafter(0.1, 0.0), std::nextafter(0.3, 1.0)}) {
		const auto value = boost::json::value_to<batch>(boost::json::value {{"score", score}});
		EXPECT_EQ(value.score, score);
		EXPECT_TRUE(warp::validate(value));
	}
}

TEST(JsonObjectContractTest, RejectsWrongOptionalAndNestedTypesAndMissingRenamedFields) {
	for (auto input : {R"({"items":{},"score":0.2})", R"({"items":[{"profile":3}],"score":0.2})",
	                   R"({"items":[{"profile":{"display_name":"Ada"}}],"score":0.2})",
	                   R"({"items":[{"profile":{"display-name":false}}],"score":0.2})"}) {
		const auto json = boost::json::parse(input);
		EXPECT_THROW((void)boost::json::value_to<batch>(json), std::invalid_argument);
	}
}

TEST(JsonObjectContractTest, ParsesAndSerializesNestedPublicMemberObjects) {
	const auto parsed = boost::json::parse(
	    R"({"name":"Alice","nickname":"ally","profile":{"display_name":"Alice A."},"addresses":[{"city":"Austin"},{"city":"Dallas"}]})");
	const auto typed = boost::json::value_to<user>(parsed);

	EXPECT_EQ(typed.name, "Alice");
	ASSERT_TRUE(typed.nickname.has_value());
	EXPECT_EQ(*typed.nickname, "ally");
	EXPECT_EQ(typed.profile_data.display_name, "Alice A.");
	ASSERT_EQ(typed.addresses.size(), 2U);
	EXPECT_EQ(typed.addresses[0].city, "Austin");
	EXPECT_EQ(typed.addresses[1].city, "Dallas");

	const auto serialized = boost::json::value_from(user(typed));
	const auto &obj = serialized.as_object();
	EXPECT_EQ(std::string(obj.at("name").as_string()), "Alice");
	EXPECT_EQ(std::string(obj.at("nickname").as_string()), "ally");
	EXPECT_EQ(std::string(obj.at("profile").as_object().at("display_name").as_string()), "Alice A.");
	ASSERT_EQ(obj.at("addresses").as_array().size(), 2U);
	EXPECT_EQ(std::string(obj.at("addresses").as_array()[0].as_object().at("city").as_string()), "Austin");
}

TEST(JsonObjectContractTest, OmitsAbsentOptionalFieldsDuringSerialization) {
	auto typed = boost::json::value_to<user>(
	    boost::json::parse(R"({"name":"Alice","profile":{"display_name":"Alice A."},"addresses":[]})"));
	const auto serialized = boost::json::value_from(std::move(typed));
	const auto &obj = serialized.as_object();

	EXPECT_FALSE(obj.if_contains("nickname"));
	EXPECT_TRUE(obj.if_contains("profile"));
	EXPECT_TRUE(obj.if_contains("addresses"));
}

TEST(JsonObjectContractTest, ReportsMissingRequiredFieldsWithTypeName) {
	EXPECT_THROW(
	    {
		    try {
			    static_cast<void>(boost::json::value_to<user>(
			        boost::json::parse(R"({"profile":{"display_name":"Alice A."},"addresses":[]})")));
		    } catch (const std::invalid_argument &ex) {
			    EXPECT_STREQ(ex.what(), "missing required field 'name' for user");
			    throw;
		    }
	    },
	    std::invalid_argument);
}

TEST(JsonObjectContractTest, WrapsNestedTypeMismatchesWithFieldContext) {
	EXPECT_THROW(
	    {
		    try {
			    static_cast<void>(boost::json::value_to<user>(
			        boost::json::parse(R"({"name":"Alice","profile":{"display_name":42},"addresses":[]})")));
		    } catch (const std::invalid_argument &ex) {
			    const std::string message = ex.what();
			    EXPECT_NE(message.find("invalid field 'profile' for user"), std::string::npos);
			    EXPECT_NE(message.find("display_name"), std::string::npos);
			    throw;
		    }
	    },
	    std::invalid_argument);
}

TEST(JsonObjectContractTest, RejectsNonObjectsBeforeFieldParsing) {
	EXPECT_THROW(
	    {
		    try {
			    static_cast<void>(boost::json::value_to<user>(boost::json::parse(R"(["not","an","object"])")));
		    } catch (const std::invalid_argument &ex) {
			    EXPECT_STREQ(ex.what(), "expected JSON object for user");
			    throw;
		    }
	    },
	    std::invalid_argument);
}

template <typename T>
concept validatable = requires(const T &value) { warp::validate(value); };

static_assert(!validatable<int>);
static_assert(!validatable<std::vector<std::string>>);
static_assert(validatable<std::vector<std::vector<validated_request>>>);

TEST(JsonObjectContractTest, ParsesInvalidValuesBeforeIndependentValidation) {
	const auto parsed =
	    boost::json::value_to<validated_request>(boost::json::parse(R"({"name":"Al","nickname":"toolong","age":12})"));
	EXPECT_EQ(parsed.name, "Al");
	EXPECT_EQ(parsed.nickname, "toolong");
	EXPECT_EQ(parsed.age, 12);
	const auto error = warp::validate(parsed);
	ASSERT_TRUE(error);
	EXPECT_EQ(error->field_path, "name");
	EXPECT_EQ(error->message, "length must be >= 3");
}

TEST(ValidationTest, ChecksManualModelsInDeclarationOrderAndSkipsAbsentFields) {
	validated_request request {.name = "Alice", .nickname = "toolong", .age = 12};
	auto error = warp::validate(request);
	ASSERT_TRUE(error);
	EXPECT_EQ(error->field_path, "nickname");
	EXPECT_EQ(error->message, "length must be <= 5");
	request.nickname.reset();
	error = warp::validate(request);
	ASSERT_TRUE(error);
	EXPECT_EQ(error->field_path, "age");
	EXPECT_EQ(error->message, "must be >= 18");
	request.age = 18;
	EXPECT_FALSE(warp::validate(request));
	request.age = 65;
	EXPECT_FALSE(warp::validate(request));
	request.age = 66;
	error = warp::validate(std::vector {validated_request {.name = "Ada", .age = 21}, request});
	ASSERT_TRUE(error);
	EXPECT_EQ(error->field_path, "[1].age");
	EXPECT_EQ(error->message, "must be <= 65");
}

TEST(ValidationTest, AcceptsModelsWithoutConstraints) {
	EXPECT_FALSE(warp::validate(user {}));
	EXPECT_FALSE(warp::validate(std::vector<user>(3)));
}

TEST(JsonObjectContractTest, SerializationDoesNotApplyRequestValidation) {
	const auto serialized = boost::json::value_from(validated_request {.name = "Al", .nickname = "toolong", .age = 12});
	const auto &obj = serialized.as_object();

	EXPECT_EQ(std::string(obj.at("name").as_string()), "Al");
	EXPECT_EQ(std::string(obj.at("nickname").as_string()), "toolong");
	EXPECT_EQ(obj.at("age").as_int64(), 12);
}

} // namespace

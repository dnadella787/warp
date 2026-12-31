#include <meta>

constexpr unsigned char bytes[] = {
#embed "warp_probe.txt"
};

struct source {
	[[= 42]] int value;
};

struct generated;
consteval {
	std::meta::data_member_options options {.name = "value", .annotations = std::meta::annotations_of(^^source::value)};
	std::meta::info fields[] = {std::meta::data_member_spec(^^int, options)};
	std::meta::define_aggregate(^^generated, fields);
}

int main() {
	constexpr generated object {.value = bytes[0]};
	static constexpr auto members = std::define_static_array(
	    std::meta::nonstatic_data_members_of(^^generated, std::meta::access_context::current()));
	static_assert(members.size() == 1);
	template for (constexpr auto member : members) {
		static_assert(object.[:member:] == bytes[0]);
		static_assert(std::meta::extract<int>(std::meta::annotations_of(member).at(0)) == 42);
	}
}

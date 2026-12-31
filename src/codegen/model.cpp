#include "warp/codegen/detail/model.hpp"

namespace warp::codegen {

bool validation_rules::empty() const noexcept {
	return !min.has_value() && !max.has_value() && !min_length.has_value() && !max_length.has_value();
}

const object_schema_model *api_model::find_schema(std::string_view name) const {
	for (const auto &schema : schemas) {
		if (schema.name == name) {
			return &schema;
		}
	}
	return nullptr;
}

schema_type::schema_type(const schema_type &other)
    : type(other.type), object_name(other.object_name), validation(other.validation) {
	if (other.element_type) {
		element_type = std::make_unique<schema_type>(*other.element_type);
	}
}

schema_type &schema_type::operator=(const schema_type &other) {
	if (this == &other) {
		return *this;
	}
	type = other.type;
	object_name = other.object_name;
	validation = other.validation;
	element_type.reset();
	if (other.element_type) {
		element_type = std::make_unique<schema_type>(*other.element_type);
	}
	return *this;
}

} // namespace warp::codegen

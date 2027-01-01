#include "warp/codegen/detail/model.hpp"

namespace warp::codegen {

const object_schema_model *api_model::find_schema(std::string_view name) const {
	for (const auto &schema : schemas) {
		if (schema.name == name) {
			return &schema;
		}
	}
	return nullptr;
}

schema_type &schema_type::operator=(const schema_type &other) {
	return *this = schema_type(other);
}

} // namespace warp::codegen

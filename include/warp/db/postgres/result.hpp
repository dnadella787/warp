#pragma once

#include <memory>
#include <string_view>

namespace warp::db::postgres {

class result {
public:
	result();
	result(const result &);
	result(result &&) noexcept;
	result &operator=(const result &);
	result &operator=(result &&) noexcept;
	~result();

	[[nodiscard]] int rows() const;
	[[nodiscard]] int columns() const;
	// Views remain valid while any copy of this result owns the data.
	[[nodiscard]] std::string_view column_name(int index) const;
	[[nodiscard]] std::string_view value(int row, int column) const;
	[[nodiscard]] bool value_is_null(int row, int column) const;

private:
	friend class connection_pool;
	struct storage;
	explicit result(std::shared_ptr<const storage> data);
	std::shared_ptr<const storage> data_;
};

} // namespace warp::db::postgres

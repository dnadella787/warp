#include "warp/http/embedded.hpp"
#include "warp/server/server_builder.hpp"

#include <memory>

constexpr unsigned char yaml[] = {
#embed "../fixtures/codegen/overloaded_handler_api.yaml"
};
using api = warp::api<yaml>;
using input = api::request<"users", "health">;
using output = api::response<"users", "health">;

struct missing {};
struct ambiguous {
	output health(input) &;
	output health(const input &) const & noexcept;
};
struct incompatible {
	consteval output health(input) const & {
		return {};
	}
	output health(input) &&;
	output health(input) volatile &;
	output health(input &);
	output health(const input &&) = delete;
	output health(input, int = 0);
	output health(input, ...);
	warp::response health(const input &);
	static output health(input &&);
	template <typename T>
	output health(T);
};

struct admin {
	api::response<"admin", "health"> health(api::request<"admin", "health">);
};

void invalid_registrations(warp::server::server_builder &builder) {
	builder.register_resource<api, "users">(std::make_shared<missing>());
	builder.register_resource<api, "users">(std::make_shared<ambiguous>());
	builder.register_resource<api, "users">(std::make_shared<incompatible>());
	builder.register_resource<api, "admin">(std::make_shared<volatile admin>());
	builder.register_resource<api>(std::make_shared<missing>());
	builder.register_resource<api, "missing">(std::make_shared<missing>());
}

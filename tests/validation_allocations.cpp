#include "codegen/embedded_users.hpp"
#include "warp/model.hpp"
#include "codegen/generated_api_types.hpp"

#include <cstdio>
#include <cstdlib>
#include <new>
#include <stdexcept>

namespace {

std::size_t allocations = 0;

struct[[= warp::model {}]] user {
	[[= warp::min_length {3}]] std::string name;
	[[= warp::max_length {5}]] std::optional<std::string> nickname;
};

template <typename T>
std::size_t count_validation_allocations() {
	const std::vector<T> users(1000, T {.name = "Alice", .nickname = "Al"});
	const auto before = allocations;
	if (warp::validate(users)) {
		throw std::runtime_error("Valid users failed validation");
	}
	return allocations - before;
}

} // namespace

void *operator new(std::size_t size) {
	if (auto *ptr = std::malloc(size == 0 ? 1 : size)) {
		++allocations;
		return ptr;
	}
	throw std::bad_alloc {};
}

void operator delete(void *ptr) noexcept {
	std::free(ptr);
}

void operator delete(void *ptr, std::size_t) noexcept {
	std::free(ptr);
}

int main() {
	const auto reflected = count_validation_allocations<user>();
	const auto generated = count_validation_allocations<generated_api::users_create_user_request_body>();
	const auto embedded = count_validation_allocations<decltype(embedded_users::api::request<"create_user">::body)>();
	std::printf("Validation allocations for 1000 users: reflected=%zu generated=%zu embedded=%zu\n", reflected,
	            generated, embedded);
	return reflected == 0 && generated == 0 && embedded == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
